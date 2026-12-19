// In-game update check: reads the project's GitHub releases once a day (on a thread of its own, never the main or
// render thread) and tells the F1 menu whether a newer stable release exists. State lives in
// <game folder>/update/state.json. Under RecompLauncher (env RECOMPLAUNCHER) nothing is ever read or sent: the launcher
// does the updating. Setting: XCX_UPDATE_CHECK (daily / off; while off the state file is not even read). Tests set
// XCX_UPDATE_FEED in the environment: an https URL or a local file read instead of GitHub; every title screen then
// checks, and the state goes to update/state-test.json instead.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UPD_REPO "jmars125/xcx-recomp"   // the project's GitHub repository: the release list and the release pages

// The assets' url, size and digest are kept (and saved in the state file) for the download (runtime/update_get.c).
typedef struct UpdAsset {
    char name[128];          // e.g. XCX-Setup-0.2.1-windows.zip
    char url[512];           // browser_download_url (https)
    uint64_t size;
    char sha256[65];         // from the API's "digest" ("sha256:..."), lower-case hex; "" when absent
} UpdAsset;

typedef struct UpdRelease {
    char tag[48];            // v0.2.1
    char version[32];        // 0.2.1 (tag without v)
    char name[96];           // release title
    char published[24];      // ISO 8601 UTC
    bool critical;           // the body holds the marker <!-- xcx: critical -->
    char *notes;             // release body, Markdown, UTF-8, heap; NULL when empty
    int asset_count;
    UpdAsset *assets;
} UpdRelease;

typedef enum {
    UPD_OFF,                 // setting off
    UPD_LAUNCHER,            // RECOMPLAUNCHER set: never checks (RecompLauncher's rule)
    UPD_IDLE,                // nothing known yet (no check this session, no saved result) and not checking
    UPD_CHECKING,            // nothing known yet and a check runs

    UPD_CURRENT,             // a good list is known; nothing newer (or only skipped, or the installed version has no number)
    UPD_AVAILABLE,           // newer release(s), newest not skipped
    UPD_FAILED               // nothing known yet and the check failed (error: English reason, logged, not shown raw)
} UpdState;

typedef struct UpdStatus {
    UpdState state;
    int64_t checked_at;      // unix seconds of the last successful check, 0 never
    char error[128];
    bool checking;           // a check is running now (state still shows what is known)
    bool failed;             // the last check failed (error says why); an older good result still decides state
    int count;               // releases newer than the installed one, newest first (stable only on the stable channel);
                             // 0 when state is UPD_CURRENT
    const UpdRelease *newer; // valid until the next upd_status() call from the same thread; copy what you keep
    const UpdRelease *critical;   // the newest of newer marked critical, NULL none (same lifetime as newer)
    uint32_t list_gen;       // changes whenever the release list is replaced (the notes' text may have changed)
} UpdStatus;

void upd_init(void);                   // once at start: reads the state file while the check is on; no network
void upd_title_screen(void);           // call when the title screen shows: starts a check if due (once a day)
void upd_check_now(void);              // the player asked: checks even if not due (still never under the launcher)
UpdStatus upd_status(void);            // snapshot. The last good result of a check (this session or an earlier one,
                                       // from the state file) counts: UPD_CURRENT / UPD_AVAILABLE show at once, with notes.
void upd_skip(const char *tag);        // that release and older stay quiet; a newer one shows again
bool upd_is_skipped(const char *tag);
int  upd_version_cmp(const char *a, const char *b); // numeric per dot part; "0.2.0+973c626" == "0.2.0"
void upd_installed(char *out, size_t n);   // the installed version without its build suffix: "0.2.0+973c626" -> "0.2.0"
bool upd_card_due(const char *tag);    // the title card for that release has not been shown yet (a newer tag is due again)
void upd_card_shown(const char *tag);  // records it in state.json ("card_shown"); never under the launcher
void upd_folder(char *out, size_t n);  // <game folder>/update (the state file's, the download's and Setup's folder)
bool upd_launcher(void);               // RecompLauncher started the game (RECOMPLAUNCHER set): nothing of ours updates
bool upd_check_off(void);              // the player set Check for updates to Off

// What Setup's update helper last did, from the result.json it writes (installer/update.py): the action
// ("apply-update"), whether it succeeded, the release it was taking the install to ("" when it stopped before it knew),
// the message id of its error (installer/text/en.json, "update.*"; "" on success) and its exit code (-1 when missing).
typedef struct {
    char action[24], to[40], error[64];
    bool ok;
    int exit;
} UpdHelperResult;
// False when path holds no readable result.
bool upd_helper_result(const char *path, UpdHelperResult *out);
