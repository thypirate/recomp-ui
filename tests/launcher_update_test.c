/* The notice of a newer release: version and address rules, the daily limit,
 * the saved file and the worker (src/common/launcher_update.c).
 *
 * No request leaves this test: every answer comes from a fake. What the checks
 * are for. The answer comes from the network, so nothing but digits and dots
 * may pass from it to the screen, and the address that opens must be our own.
 * The daily limit must hold after a failure too, or every start without a
 * network would ask again.
 *
 * The files go in the folder given as argv[1] (default: the current folder).
 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "launcher_update.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
static void sleep_ms(int ms) { Sleep((DWORD)ms); }
static void set_env(const char* value) { _putenv_s(LAUNCHER_UPDATE_ENV, value ? value : ""); }
#else
#include <time.h>
static void sleep_ms(int ms) {
    struct timespec nap = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&nap, NULL);
}
static void set_env(const char* value) {
    if (value) setenv(LAUNCHER_UPDATE_ENV, value, 1);
    else unsetenv(LAUNCHER_UPDATE_ENV);
}
#endif

#define REPO "someone/some-game"
#define DAY LAUNCHER_UPDATE_INTERVAL
#define T0 1800000000LL

static int fails, checks;

static void expect(int cond, const char* what) {
    ++checks;
    if (cond) return;
    fprintf(stderr, "FAIL: %s\n", what);
    ++fails;
}

static int version_is(const char* in, const char* want) {
    char out[LAUNCHER_UPDATE_VERSION_CAP] = "untouched";
    if (!want) return !launcher_update_version(in, out, sizeof(out)) && !strcmp(out, "untouched");
    return launcher_update_version(in, out, sizeof(out)) && !strcmp(out, want);
}

static int url_is(const char* in, const char* want) {
    char out[LAUNCHER_UPDATE_VERSION_CAP] = "untouched";
    if (!want) return !launcher_update_from_url(in, out, sizeof(out)) && !strcmp(out, "untouched");
    return launcher_update_from_url(in, out, sizeof(out)) && !strcmp(out, want);
}

/* ---- the fake network ---- */

typedef struct {
    const char* answer; /* NULL = failure */
    int delay_ms;
    volatile int asked;
    char url[256];
} Fake;

static int fake_ask(void* ctx, const char* url, const char* scratch, char* out, size_t cap) {
    Fake* f = (Fake*)ctx;
    (void)scratch;
    snprintf(f->url, sizeof(f->url), "%s", url);
    if (f->delay_ms) sleep_ms(f->delay_ms);
    f->asked++;
    if (!f->answer) return 0;
    snprintf(out, cap, "%s", f->answer);
    return 1;
}

static char g_dir[900], g_path[1000];

static void fresh(void) { remove(g_path); }

/* Ticks until the request has come back. */
static void settle(Fake* f, int before, long long now) {
    int i;
    for (i = 0; i < 400 && f->asked == before; ++i) { launcher_update_tick(now); sleep_ms(5); }
    for (i = 0; i < 20; ++i) { launcher_update_tick(now); sleep_ms(5); }
}

static void versions(void) {
    static const char* const bad[] = {NULL, "", "v", "dev", "1", "v1", "1.", ".1", "1..2", "1.2.", "1.2.3.4.5", "1.2.0-rc1",
        "1.2 ", " 1.2", "V1.2", "vv1.2", "1.2\n", "1.-2", "+1.2", "1234567.0", "1.2%s", "1.2/3", "0x1.2"};
    size_t i;
    expect(version_is("0.1.0", "0.1.0"), "a plain version");
    expect(version_is("v0.1.0", "0.1.0"), "the v is dropped");
    expect(version_is("1.2", "1.2") && version_is("1.2.3.4", "1.2.3.4"), "2 and 4 numbers");
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) expect(version_is(bad[i], NULL), bad[i] ? bad[i] : "NULL");
    { char tiny[4] = "abc"; expect(!launcher_update_version("0.1.0", tiny, sizeof(tiny)) && !strcmp(tiny, "abc"), "no room"); }
    expect(launcher_update_newer("0.10.0", "0.9.0") && !launcher_update_newer("0.9.0", "0.10.0"), "0.10 is newer than 0.9");
    expect(launcher_update_newer("1.0.0", "0.99.99"), "the first number counts most");
    expect(launcher_update_newer("0.1.1", "v0.1.0"), "the last number counts");
    expect(!launcher_update_newer("0.1.0", "0.1.0") && !launcher_update_newer("1.2", "1.2.0") && !launcher_update_newer("1.2.0", "1.2"), "equal is not newer");
    expect(!launcher_update_newer("dev", "0.1.0") && !launcher_update_newer("0.2.0", "dev") && !launcher_update_newer("", ""), "no version is never newer");
}

static void addresses(void) {
    static const char* const bad_repo[] = {NULL, "", "a", "/", "a/", "/b", "a/b/c", "a//b", "a/b ", "a b/c", "../b", "a/..", "a/b?x=1",
        "a/b#c", "a/b\"", "a/b&c", "a\\b", "-a/b", "a/-b", "https://github.com/a/b", "a/b\n", "a/b%2e"};
    static const char* const bad_url[] = {NULL, "", "https://github.com/a/b/releases", "https://github.com/a/b/releases/tag/",
        "https://github.com/a/b/releases/tag/dev", "https://github.com/a/b/releases/tag/v1.2.0-rc1", "http://github.com/a/b/releases/tag/v1.2.0",
        "https://github.com.evil.example/a/b/releases/tag/v1.2.0", "https://evil.example/a/b/releases/tag/v1.2.0",
        "https://github.com/a/b/releases/tag/v1.2.0/x", "https://github.com/a/b/c/releases/tag/v1.2.0", "https://github.com/login"};
    char out[256];
    size_t i;
    expect(launcher_update_repo_ok(REPO) && launcher_update_repo_ok("A_1/b.c-d"), "usable projects");
    for (i = 0; i < sizeof(bad_repo) / sizeof(bad_repo[0]); ++i) {
        expect(!launcher_update_repo_ok(bad_repo[i]), bad_repo[i] ? bad_repo[i] : "NULL project");
        expect(!launcher_update_ask_url(bad_repo[i], out, sizeof(out)) && !out[0], "no address for it");
    }
    expect(launcher_update_ask_url(REPO, out, sizeof(out)) && !strcmp(out, "https://github.com/" REPO "/releases/latest"), "the address to ask");
    expect(launcher_update_page_url(REPO, out, sizeof(out)) && !strcmp(out, "https://github.com/" REPO "/releases/latest"), "the page to open");
    expect(!launcher_update_ask_url(REPO, out, 20) && !out[0], "no room for the address");
    expect(url_is("https://github.com/" REPO "/releases/tag/v0.8.0", "0.8.0"), "a release");
    expect(url_is("https://github.com/new-owner/new.name/releases/tag/0.8.0", "0.8.0"), "a renamed project, no v");
    for (i = 0; i < sizeof(bad_url) / sizeof(bad_url[0]); ++i) expect(url_is(bad_url[i], NULL), bad_url[i] ? bad_url[i] : "NULL address");
}

static void file_and_limit(void) {
    LauncherUpdateState s, r;
    FILE* f;
    fresh();
    launcher_update_load(g_path, &s);
    expect(s.enabled == 1 && s.last_try == 0 && !s.newest[0] && !s.skip[0], "first start");
    expect(launcher_update_due(&s, T0), "the first request is due");
    expect(!launcher_update_due(&s, 0) && !launcher_update_due(&s, -1), "no clock, no request");
    s.last_try = T0;
    expect(!launcher_update_due(&s, T0) && !launcher_update_due(&s, T0 + DAY - 1) && launcher_update_due(&s, T0 + DAY), "one day");
    expect(launcher_update_due(&s, T0 - 1), "a clock that was set back does not block for years");
    s.enabled = 0;
    expect(!launcher_update_due(&s, T0 + 9 * DAY), "switched off");
    strcpy(s.newest, "0.9.0"); strcpy(s.skip, "0.8.0");
    expect(launcher_update_save(g_path, &s), "saved");
    launcher_update_load(g_path, &r);
    expect(r.enabled == 0 && r.last_try == T0 && !strcmp(r.newest, "0.9.0") && !strcmp(r.skip, "0.8.0"), "read back");
    f = fopen(g_path, "wb");
    fputs("enabled=maybe\r\nlast_try=12x\r\nnewest=<b>9.9.9</b>\r\nskip=\r\nnewest=\x01\x02\r\nother=1\r\n", f);
    fclose(f);
    launcher_update_load(g_path, &r);
    expect(r.enabled == 1 && r.last_try == 0 && !r.newest[0] && !r.skip[0], "a damaged file is a first start");
    f = fopen(g_path, "wb");
    { int i; for (i = 0; i < 5000; ++i) fputc('9', f); }
    fclose(f);
    launcher_update_load(g_path, &r);
    expect(r.enabled == 1 && !r.newest[0], "a long line");
    memset(&s, 0, sizeof(s)); s.enabled = 1; strcpy(s.newest, "0.9.0");
    expect(launcher_update_offered(&s, "0.8.0") && !launcher_update_offered(&s, "0.9.0") && !launcher_update_offered(&s, "1.0.0"), "offered when newer");
    strcpy(s.skip, "0.9.0");
    expect(!launcher_update_offered(&s, "0.8.0"), "skipped");
    strcpy(s.newest, "0.9.1");
    expect(launcher_update_offered(&s, "0.8.0"), "the one after the skipped one");
    s.enabled = 0;
    expect(!launcher_update_offered(&s, "0.8.0"), "switched off: no line");
}

static void window(void) {
    Fake net = {"https://github.com/" REPO "/releases/tag/v0.9.0", 0, 0, ""};
    LauncherUpdateState s;
    char page[256];
    int n;

    fresh(); set_env(NULL);
    expect(!launcher_update_open(NULL, "0.8.0", g_dir, fake_ask, &net) && !launcher_update_open("", "0.8.0", g_dir, fake_ask, &net), "no project");
    expect(!launcher_update_open(REPO, "dev", g_dir, fake_ask, &net), "a developer build");
    expect(!launcher_update_open(REPO, "0.8.0", "", fake_ask, &net), "no folder");
    set_env("0");
    expect(!launcher_update_open(REPO, "0.8.0", g_dir, fake_ask, &net), "turned off by the program that starts it");
    launcher_update_tick(T0); sleep_ms(30); launcher_update_tick(T0);
    launcher_update_set_enabled(0); launcher_update_skip_shown();
    expect(!net.asked && !launcher_update_active() && !launcher_update_shown()[0] && !launcher_update_shown_page(page, sizeof(page)), "off means off");
    { FILE* f = fopen(g_path, "rb"); expect(!f, "off writes no file"); if (f) fclose(f); }
    set_env("1");
    expect(launcher_update_open(REPO, "0.8.0", g_dir, fake_ask, &net), "on");
    expect(!net.asked && !launcher_update_shown()[0], "nothing before the first tick");
    settle(&net, 0, T0);
    expect(net.asked == 1 && !strcmp(net.url, "https://github.com/" REPO "/releases/latest"), "one request, to our project");
    expect(!strcmp(launcher_update_shown(), "0.9.0"), "the line");
    expect(launcher_update_shown_page(page, sizeof(page)) && strstr(page, REPO), "opens our page");
    launcher_update_open(REPO, "0.8.0", g_dir, fake_ask, &net);
    expect(!strcmp(launcher_update_shown(), "0.9.0"), "the next start shows it without a request");
    settle(&net, 0, T0 + 60);
    expect(net.asked == 1, "no second request on that day");
    launcher_update_open(REPO, "0.9.0", g_dir, fake_ask, &net);
    expect(!launcher_update_shown()[0], "gone after the update");
    launcher_update_open(REPO, "0.8.0", g_dir, fake_ask, &net);
    launcher_update_skip_shown();
    expect(!launcher_update_shown()[0], "skipped");
    launcher_update_open(REPO, "0.8.0", g_dir, fake_ask, &net);
    expect(!launcher_update_shown()[0], "still skipped at the next start");
    net.answer = "https://github.com/" REPO "/releases/tag/v0.10.0";
    settle(&net, 1, T0 + DAY);
    expect(net.asked == 2 && !strcmp(launcher_update_shown(), "0.10.0"), "the next release is shown");
    launcher_update_set_enabled(0);
    expect(!launcher_update_shown()[0] && !launcher_update_enabled(), "switched off");
    launcher_update_open(REPO, "0.8.0", g_dir, fake_ask, &net);
    for (n = 0; n < 10; ++n) { launcher_update_tick(T0 + 9 * DAY); sleep_ms(3); }
    expect(net.asked == 2 && !launcher_update_enabled(), "off stays off and asks nothing");
    launcher_update_set_enabled(1);
    expect(!strcmp(launcher_update_shown(), "0.10.0"), "and on again");

    /* failures: silent, they use up the day, and they keep what is known */
    net.answer = NULL;
    settle(&net, 2, T0 + 20 * DAY);
    expect(net.asked == 3 && !strcmp(launcher_update_shown(), "0.10.0"), "a failure keeps the known version");
    settle(&net, 0, T0 + 20 * DAY + 3600);
    expect(net.asked == 3, "and is not repeated on that day");
    launcher_update_load(g_path, &s);
    expect(s.last_try == T0 + 20 * DAY, "the failed try is saved");
    net.answer = "https://evil.example/releases/tag/v99.0.0";
    settle(&net, 3, T0 + 30 * DAY);
    expect(net.asked == 4 && !strcmp(launcher_update_shown(), "0.10.0"), "a strange answer changes nothing");

    /* slow: the window goes on, and a window that closes meanwhile is fine */
    fresh();
    net.answer = "https://github.com/" REPO "/releases/tag/v0.9.0"; net.delay_ms = 300; net.asked = 0;
    launcher_update_open(REPO, "0.8.0", g_dir, fake_ask, &net);
    launcher_update_tick(T0); launcher_update_tick(T0);
    expect(!net.asked && !launcher_update_shown()[0], "the tick does not wait for the answer");
    launcher_update_open(REPO, "0.8.0", g_dir, fake_ask, &net);
    settle(&net, 0, T0 + 1);
    expect(net.asked == 1 && !strcmp(launcher_update_shown(), "0.9.0"), "one request across two windows");

    /* the player starts the game before the answer is there */
    fresh(); net.asked = 0;
    launcher_update_open(REPO, "0.8.0", g_dir, fake_ask, &net);
    launcher_update_tick(T0);
    launcher_update_set_enabled(0);
    launcher_update_close();
    expect(!net.asked && !launcher_update_active(), "closing does not wait");
    launcher_update_tick(T0 + 2 * DAY);
    for (n = 0; n < 200; ++n) { launcher_update_load(g_path, &s); if (s.newest[0]) break; sleep_ms(5); }
    expect(net.asked == 1 && !strcmp(s.newest, "0.9.0") && s.last_try == T0 && !s.enabled,
           "the answer is saved, and nothing else changes");
    launcher_update_open(REPO, "0.8.0", g_dir, fake_ask, &net);
    launcher_update_set_enabled(1);
    expect(!strcmp(launcher_update_shown(), "0.9.0"), "and shown at the next start");
    launcher_update_close();

    /* a folder that cannot be written: no limit could hold, so nothing is asked */
    { char gone[1000]; snprintf(gone, sizeof(gone), "%sno-such-folder/", g_dir); net.asked = 0; net.delay_ms = 0;
      launcher_update_open(REPO, "0.8.0", gone, fake_ask, &net);
      for (n = 0; n < 10; ++n) { launcher_update_tick(T0 + n); sleep_ms(3); }
      expect(!net.asked, "no writable folder, no request"); }
    fresh();
}

int main(int argc, char** argv) {
    snprintf(g_dir, sizeof(g_dir), "%s/", argc > 1 ? argv[1] : ".");
    snprintf(g_path, sizeof(g_path), "%s%s", g_dir, LAUNCHER_UPDATE_FILE);
    versions(); addresses(); file_and_limit(); window();
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
