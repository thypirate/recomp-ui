/* launcher_update.c -- the notice that a newer release is out. See launcher_update.h. */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "launcher_update.h"
#include "launcher_cover.h" /* launcher_cover_final_url_curl: the system's curl */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#endif

#define UPDATE_PARTS 4
#define UPDATE_PATH_CAP 1024
#define UPDATE_URL_CAP 448
#define UPDATE_HOST "https://github.com/"

/* ---- versions ---- */

/* The numbers of a version, missing ones 0. Returns how many were written. */
static int update_numbers(const char* text, long out[UPDATE_PARTS]) {
    int parts = 0;

    memset(out, 0, UPDATE_PARTS * sizeof(out[0]));
    if (!text) return 0;
    if (*text == 'v') ++text;
    for (;;) {
        int digits = 0;
        if (parts == UPDATE_PARTS) return 0;
        for (; *text >= '0' && *text <= '9'; ++text) {
            if (++digits > 6) return 0;
            out[parts] = out[parts] * 10 + (*text - '0');
        }
        if (!digits) return 0;
        ++parts;
        if (!*text) break;
        if (*text++ != '.') return 0;
    }
    return parts >= 2 ? parts : 0;
}

int launcher_update_version(const char* text, char* out, size_t cap) {
    long n[UPDATE_PARTS];

    if (!update_numbers(text, n)) return 0;
    if (*text == 'v') ++text;
    if (out) {
        if (strlen(text) >= cap) return 0;
        memcpy(out, text, strlen(text) + 1);
    }
    return 1;
}

int launcher_update_newer(const char* a, const char* b) {
    long x[UPDATE_PARTS], y[UPDATE_PARTS];
    int i;

    if (!update_numbers(a, x) || !update_numbers(b, y)) return 0;
    for (i = 0; i < UPDATE_PARTS; ++i)
        if (x[i] != y[i]) return x[i] > y[i];
    return 0;
}

/* ---- addresses ---- */

/* The length of one owner or project name at `s`, 0 when there is none. */
static size_t update_name_len(const char* s) {
    size_t n = 0;

    if (*s == '.' || *s == '-') return 0;
    while ((s[n] >= 'A' && s[n] <= 'Z') || (s[n] >= 'a' && s[n] <= 'z') ||
           (s[n] >= '0' && s[n] <= '9') || s[n] == '.' || s[n] == '-' || s[n] == '_')
        ++n;
    return n <= 100 ? n : 0;
}

/* The length of "owner/name" at `s`, 0 when it is not there. */
static size_t update_repo_len(const char* s) {
    const size_t owner = update_name_len(s);
    size_t name;

    if (!owner || s[owner] != '/') return 0;
    name = update_name_len(s + owner + 1);
    return name ? owner + 1 + name : 0;
}

int launcher_update_repo_ok(const char* repo) {
    const size_t n = repo ? update_repo_len(repo) : 0;
    return n > 0 && !repo[n];
}

static int update_url(const char* repo, const char* tail, char* out, size_t cap) {
    int n;

    if (!out || !cap) return 0;
    out[0] = '\0';
    if (!launcher_update_repo_ok(repo)) return 0;
    n = snprintf(out, cap, UPDATE_HOST "%s%s", repo, tail);
    if (n > 0 && (size_t)n < cap) return 1;
    out[0] = '\0';
    return 0;
}

int launcher_update_ask_url(const char* repo, char* out, size_t cap) {
    return update_url(repo, "/releases/latest", out, cap);
}

int launcher_update_page_url(const char* repo, char* out, size_t cap) {
    return update_url(repo, "/releases/latest", out, cap);
}

int launcher_update_from_url(const char* url, char* out, size_t cap) {
    static const char tail[] = "/releases/tag/";
    size_t n;

    if (!url || strncmp(url, UPDATE_HOST, sizeof(UPDATE_HOST) - 1) != 0) return 0;
    url += sizeof(UPDATE_HOST) - 1;
    n = update_repo_len(url);
    if (!n || strncmp(url + n, tail, sizeof(tail) - 1) != 0) return 0;
    return launcher_update_version(url + n + sizeof(tail) - 1, out, cap);
}

/* ---- the file ---- */

static void update_defaults(LauncherUpdateState* state) {
    memset(state, 0, sizeof(*state));
    state->enabled = 1;
}

void launcher_update_load(const char* path, LauncherUpdateState* state) {
    char line[128];
    FILE* f;

    update_defaults(state);
    f = path && path[0] ? fopen(path, "rb") : NULL;
    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!strcmp(line, "enabled=0")) state->enabled = 0;
        else if (!strncmp(line, "last_try=", 9)) {
            char* end;
            const long long v = strtoll(line + 9, &end, 10);
            if (end != line + 9 && !*end && v > 0) state->last_try = v;
        } else if (!strncmp(line, "newest=", 7))
            (void)launcher_update_version(line + 7, state->newest, sizeof(state->newest));
        else if (!strncmp(line, "skip=", 5))
            (void)launcher_update_version(line + 5, state->skip, sizeof(state->skip));
    }
    fclose(f);
}

int launcher_update_save(const char* path, const LauncherUpdateState* state) {
    FILE* f = path && path[0] ? fopen(path, "wb") : NULL;
    int ok;

    if (!f) return 0;
    ok = fprintf(f, "# The launcher looks for a newer release at most once a day. enabled=0 turns that off.\n"
                    "enabled=%d\nlast_try=%lld\nnewest=%s\nskip=%s\n",
                 state->enabled ? 1 : 0, state->last_try, state->newest, state->skip) > 0;
    return fclose(f) == 0 && ok;
}

int launcher_update_due(const LauncherUpdateState* state, long long now) {
    if (!state->enabled || now <= 0) return 0;
    return state->last_try <= 0 || state->last_try > now ||
           now - state->last_try >= LAUNCHER_UPDATE_INTERVAL;
}

int launcher_update_offered(const LauncherUpdateState* state, const char* running) {
    if (!state->enabled || !launcher_update_newer(state->newest, running)) return 0;
    /* Skipped, or older than the skipped one (a release was taken back). */
    return !state->skip[0] || launcher_update_newer(state->newest, state->skip);
}

/* ---- the request on its worker thread ---- */

/* The worker owns this block. It writes `found`, then `done` under the lock.
 * The window may close while a request runs: the block then stays as it is. */
typedef struct {
    LauncherUpdateAskFn ask;
    void* ctx;
    char url[UPDATE_URL_CAP];
    char scratch[UPDATE_PATH_CAP + 32];
    char file[UPDATE_PATH_CAP + 32];
    char found[LAUNCHER_UPDATE_VERSION_CAP];
    int state; /* 0 idle, 1 runs, 2 ended */
    int left;  /* the window closed first: the worker saves the answer */
} UpdateJob;

static UpdateJob g_job;
static LauncherUpdateState g_state;
static int g_on;
static char g_repo[208];
static char g_running[LAUNCHER_UPDATE_VERSION_CAP];
static char g_file[UPDATE_PATH_CAP + 32];
static char g_scratch[UPDATE_PATH_CAP + 32];
static LauncherUpdateAskFn g_ask;
static void* g_ask_ctx;

#ifdef _WIN32
static SRWLOCK g_lock = SRWLOCK_INIT;
static void update_lock(void) { AcquireSRWLockExclusive(&g_lock); }
static void update_unlock(void) { ReleaseSRWLockExclusive(&g_lock); }
static DWORD WINAPI update_thread(LPVOID arg)
#else
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static void update_lock(void) { pthread_mutex_lock(&g_lock); }
static void update_unlock(void) { pthread_mutex_unlock(&g_lock); }
static void* update_thread(void* arg)
#endif
{
    UpdateJob* job = (UpdateJob*)arg;
    char url[UPDATE_URL_CAP];
    char found[LAUNCHER_UPDATE_VERSION_CAP];

    url[0] = found[0] = '\0';
    if (!job->ask(job->ctx, job->url, job->scratch, url, sizeof(url)) ||
        !launcher_update_from_url(url, found, sizeof(found)))
        found[0] = '\0';
    update_lock();
    if (job->left) {
        LauncherUpdateState saved;
        if (found[0]) {
            launcher_update_load(job->file, &saved);
            memcpy(saved.newest, found, sizeof(saved.newest));
            (void)launcher_update_save(job->file, &saved);
        }
        job->state = 0;
    } else {
        memcpy(job->found, found, sizeof(found));
        job->state = 2;
    }
    update_unlock();
    return 0;
}

static int update_spawn(void) {
#ifdef _WIN32
    HANDLE th = CreateThread(NULL, 0, update_thread, &g_job, 0, NULL);
    if (!th) return 0;
    CloseHandle(th);
#else
    pthread_t th;
    if (pthread_create(&th, NULL, update_thread, &g_job) != 0) return 0;
    pthread_detach(th);
#endif
    return 1;
}

static int update_job_state(void) {
    int state;
    update_lock();
    state = g_job.state;
    update_unlock();
    return state;
}

/* ---- what the window calls ---- */

int launcher_update_open(const char* repo, const char* running, const char* user_dir,
                         LauncherUpdateAskFn ask, void* ctx) {
    const char* off = getenv(LAUNCHER_UPDATE_ENV);

    g_on = 0;
    update_defaults(&g_state);
    /* Before the file is read: a worker of an earlier window may be saving. */
    update_lock();
    g_job.left = 0;
    update_unlock();
    if (off && !strcmp(off, "0")) return 0;
    if (!launcher_update_repo_ok(repo) || strlen(repo) >= sizeof(g_repo) ||
        !launcher_update_version(running, g_running, sizeof(g_running)) ||
        !user_dir || !user_dir[0] || strlen(user_dir) >= UPDATE_PATH_CAP)
        return 0;
    memcpy(g_repo, repo, strlen(repo) + 1);
    snprintf(g_file, sizeof(g_file), "%s%s", user_dir, LAUNCHER_UPDATE_FILE);
    snprintf(g_scratch, sizeof(g_scratch), "%slauncher-update.tmp", user_dir);
    g_ask = ask ? ask : launcher_cover_final_url_curl;
    g_ask_ctx = ctx;
    launcher_update_load(g_file, &g_state);
    g_on = 1;
    return 1;
}

void launcher_update_tick(long long now) {
    int state;

    if (!g_on) return;
    state = update_job_state();
    if (state == 2) {
        /* No lock: the worker has ended and the next one has not started. */
        g_job.state = 0;
        if (g_job.found[0]) {
            memcpy(g_state.newest, g_job.found, sizeof(g_state.newest));
            (void)launcher_update_save(g_file, &g_state);
        }
        return;
    }
    if (state == 1 || !launcher_update_due(&g_state, now)) return;
    /* The time is saved before the request, so that a crash or a full day
     * without network does not turn into one request per start. When it cannot
     * be saved, nothing would hold the limit: then ask nothing. */
    g_state.last_try = now;
    if (!launcher_update_save(g_file, &g_state)) return;
    memset(&g_job, 0, sizeof(g_job));
    g_job.ask = g_ask;
    g_job.ctx = g_ask_ctx;
    memcpy(g_job.scratch, g_scratch, sizeof(g_job.scratch));
    memcpy(g_job.file, g_file, sizeof(g_job.file));
    if (!launcher_update_ask_url(g_repo, g_job.url, sizeof(g_job.url))) return;
    g_job.state = 1;
    if (!update_spawn()) g_job.state = 0;
}

void launcher_update_close(void) {
    g_on = 0;
    update_lock();
    if (g_job.state == 1) g_job.left = 1;
    update_unlock();
}

int launcher_update_active(void) { return g_on; }

int launcher_update_enabled(void) { return g_on && g_state.enabled; }

void launcher_update_set_enabled(int on) {
    if (!g_on || g_state.enabled == (on != 0)) return;
    g_state.enabled = on != 0;
    (void)launcher_update_save(g_file, &g_state);
}

const char* launcher_update_shown(void) {
    return g_on && launcher_update_offered(&g_state, g_running) ? g_state.newest : "";
}

void launcher_update_skip_shown(void) {
    if (!launcher_update_shown()[0]) return;
    memcpy(g_state.skip, g_state.newest, sizeof(g_state.skip));
    (void)launcher_update_save(g_file, &g_state);
}

int launcher_update_shown_page(char* out, size_t cap) {
    return g_on && launcher_update_page_url(g_repo, out, cap);
}
