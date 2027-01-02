#ifndef LAUNCHER_UPDATE_H
#define LAUNCHER_UPDATE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The notice that a newer release of this game is out.
 *
 * The HOST names the project (GameInfo.update_repo) and the running version
 * (GameInfo.update_version); without both there is no request, no line and no
 * setting. At most once a day one request asks GitHub for the newest full
 * release of that project. Only the version number of the answer is used.
 * Nothing is downloaded and nothing is installed. The button opens the
 * project's own release page, never an address that came from the answer.
 *
 * Every failure is silent: no network, no curl, a strange answer. */

/* In the title's writable folder: the switch, the time of the last try, the
 * newest version seen and the version the player does not want to hear of. */
#define LAUNCHER_UPDATE_FILE "launcher-update.ini"

/* The environment variable that turns requests and the line off for one start,
 * with the value "0". For programs that keep the game up to date themselves. */
#define LAUNCHER_UPDATE_ENV "RECOMP_UPDATE_CHECK"

#define LAUNCHER_UPDATE_VERSION_CAP 32
#define LAUNCHER_UPDATE_INTERVAL 86400L /* seconds between two tries */

typedef struct {
    int enabled;                              /* the player's switch, 1 at first */
    long long last_try;                       /* seconds since 1970, 0 = never */
    char newest[LAUNCHER_UPDATE_VERSION_CAP]; /* "" = none seen yet */
    char skip[LAUNCHER_UPDATE_VERSION_CAP];   /* "" = none */
} LauncherUpdateState;

/* A version is 2 to 4 numbers of 1 to 6 digits with dots between them, with or
 * without one "v" in front. Nothing else: "dev", "1.2.0-rc1" and "" are none.
 * 1 and the text without the "v" in `out` (may be NULL), else 0. */
int launcher_update_version(const char* text, char* out, size_t cap);

/* 1 when both are versions and `a` is newer than `b`. 0.10.0 is newer than
 * 0.9.0, and 1.2 equals 1.2.0. */
int launcher_update_newer(const char* a, const char* b);

/* "owner/name": one slash, and only letters, digits, '.', '-' and '_'. No part
 * may be empty, start with '.' or '-', or be longer than 100 characters. */
int launcher_update_repo_ok(const char* repo);

/* The address to ask, and the page the button opens. 0 for an unusable repo. */
int launcher_update_ask_url(const char* repo, char* out, size_t cap);
int launcher_update_page_url(const char* repo, char* out, size_t cap);

/* The version in "https://github.com/OWNER/NAME/releases/tag/vX.Y.Z". Owner and
 * name may differ from ours, because GitHub forwards a renamed project. 0 for
 * any other address, also for a project without a release. */
int launcher_update_from_url(const char* url, char* out, size_t cap);

/* A missing or damaged file gives the first-start values for what is missing. */
void launcher_update_load(const char* path, LauncherUpdateState* state);
/* 1 when the file was written. */
int launcher_update_save(const char* path, const LauncherUpdateState* state);

/* 1 when a request may go out now. A last try that lies in the future (the
 * clock was set back) counts as none. */
int launcher_update_due(const LauncherUpdateState* state, long long now);

/* 1 when the line is shown: switched on, newer than the running version, and
 * not the version the player skipped. */
int launcher_update_offered(const LauncherUpdateState* state, const char* running);

/* Finds where `url` leads. launcher_cover_final_url_curl has this form. */
typedef int (*LauncherUpdateAskFn)(void* ctx, const char* url, const char* scratch,
                                   char* out, size_t cap);

/* ---- what the window calls, all from the UI thread ---- */

/* Once per launcher window. Reads the file and asks nothing yet. Returns 1 when
 * the feature is on: a usable repo, a running version and a writable folder
 * (`user_dir`, ends with a separator), and not turned off by the environment.
 * ask == NULL means curl. `ctx` must stay valid until the request ends. */
int launcher_update_open(const char* repo, const char* running, const char* user_dir,
                         LauncherUpdateAskFn ask, void* ctx);

/* Every frame, after the first picture is on the screen. Starts the request
 * when one is due, on a worker thread, and takes in its result. */
void launcher_update_tick(long long now);

/* The window is closed. Never waits: a request that still runs saves its
 * answer by itself, so a player who starts the game at once sees the notice
 * the next time. */
void launcher_update_close(void);

int launcher_update_active(void);          /* what launcher_update_open returned */
int launcher_update_enabled(void);         /* the switch */
void launcher_update_set_enabled(int on);  /* and save it */
const char* launcher_update_shown(void);   /* the version to show, or "" */
void launcher_update_skip_shown(void);     /* never mention that one again */
int launcher_update_shown_page(char* out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* LAUNCHER_UPDATE_H */
