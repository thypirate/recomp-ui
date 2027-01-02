/* A prepare that the player can stop (RecompLauncherCGameInfo.prepare_cancel).
 *
 * The host's worker runs until it is asked to stop. Tested here:
 *   - Cancel is offered only while such a prepare runs, and only if the host can stop it;
 *   - the host is asked once, however often the button or the close box is pressed;
 *   - the job ends with the host's reason, the window can be used again, and the next run can be stopped too;
 *   - the chained rebuild has no Cancel.
 *
 * Includes the model translation unit to reach the prepare job.
 */
#if !defined(_WIN32) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE 1
#endif
#include "launcher_model.c"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <direct.h>
#include <windows.h>
#define chdir _chdir
static void nap(void) { Sleep(2); }
#else
#include <unistd.h>
static void nap(void) { usleep(2000); }
#endif

/* Pulled in by the model TU; unrelated to setup. */
void launcher_binds_set_zapper(int a, int b);
void launcher_binds_set_zapper(int a, int b) { (void)a; (void)b; }

static int fails;
static void expect(int cond, const char* what) {
    if (cond) { printf("ok: %s\n", what); return; }
    fprintf(stderr, "FAIL: %s\n", what);
    ++fails;
}

static volatile int stop, hold;
static int cancels;

static void host_cancel(void) { ++cancels; stop = 1; }

static int host_prepare(const char* source, char* out, size_t out_cap, char* err, size_t err_cap,
                        RecompLauncherCPrepareProgressFn on_progress, void* ctx) {
    on_progress(ctx, 0.5f, "half");
    for (int i = 0; hold && !stop && i < 2500; ++i) nap();
    if (stop) { snprintf(err, err_cap, "Stopped."); return 0; }
    snprintf(out, out_cap, "%s", source);
    return 1;
}

static int host_rebuild(const char* rom, char* out, size_t out_cap, char* err, size_t err_cap,
                        RecompLauncherCPrepareProgressFn on_progress, void* ctx) {
    (void)rom; (void)err; (void)err_cap; (void)on_progress; (void)ctx;
    for (int i = 0; hold && i < 2500; ++i) nap();
    snprintf(out, out_cap, "game.exe");
    return 1;
}

static void wait_end(LauncherModel* m) {
    for (int i = 0; m->setup_preparing && i < 2500; ++i) { launcher_model_poll_prepare_disc(m); nap(); }
}

/* argv[1]: an empty folder; the model writes the disc path beside itself. */
int main(int argc, char** argv) {
    static SystemProfile profile;
    LauncherModel* m = (LauncherModel*)calloc(1, sizeof(LauncherModel));
    if (!m || (argc > 1 && chdir(argv[1]) != 0)) return 1;
    m->profile = &profile;
    m->setup_wizard_supported = m->setup_wizard_open = true;
    m->system_media_title = "test";   /* keeps the disc path and settings files out of this test */
    m->prepare_with_progress_cb = host_prepare;

    hold = 1;
    launcher_model_start_prepare_disc(m, "disc.cue");
    expect(m->setup_preparing && !launcher_model_can_cancel_prepare(m), "no Cancel without the host's prepare_cancel");
    launcher_model_cancel_prepare(m);
    expect(cancels == 0, "and nothing is called");
    hold = 0;
    wait_end(m);

    m->prepare_cancel_cb = host_cancel;
    expect(!launcher_model_can_cancel_prepare(m), "no Cancel while nothing runs");
    for (int round = 1; round <= 2; ++round) {
        stop = 0;
        hold = 1;
        launcher_model_start_prepare_disc(m, "disc.cue");
        expect(launcher_model_can_cancel_prepare(m) && !m->setup_cancel_requested, "a running prepare can be stopped");
        launcher_model_cancel_prepare(m);
        launcher_model_cancel_prepare(m);
        expect(cancels == round && m->setup_cancel_requested, "the host is asked once");
        wait_end(m);
        expect(!m->setup_preparing && !strcmp(m->setup_error, "Stopped."), "the job ends with the host's reason");
        expect(m->action == LNG_ACTION_NONE, "the launcher stays open");
    }

    stop = 0;
    hold = 0;
    m->rebuild_with_progress_cb = host_rebuild;
    m->rebuild_after_prepare = m->relaunch_after_rebuild = true;
    launcher_model_start_prepare_disc(m, "disc.cue");
    while (!g_prep_job.done) nap();
    hold = 1;
    launcher_model_poll_prepare_disc(m);
    expect(m->setup_preparing && !launcher_model_can_cancel_prepare(m), "the chained rebuild has no Cancel");
    hold = 0;
    wait_end(m);
    expect(m->action == LNG_ACTION_RELAUNCH, "and the game starts after it");

    free(m);
    if (fails) { fprintf(stderr, "%d FAILED\n", fails); return 1; }
    printf("all passed\n");
    return 0;
}
