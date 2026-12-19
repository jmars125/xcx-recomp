// In-game updates, the download and the switch: the update window's Update button downloads
// the release's Setup package (the asset for this system, through mod_fetch on a thread of its own), checks it against
// the SHA-256 digest GitHub lists for it, and unpacks it into <game>/update/setup-<version>/. Nothing in the install
// changes until the game quits: then (or at the window's Restart button) the game starts that Setup's update mode
// (installer/update.py: --apply-update --wait-pid <game> --relaunch), which backs up the saves, rebuilds the game in
// place and starts it again, back at the title screen. Under RecompLauncher (RECOMPLAUNCHER set) none of it is offered.
//
// Files under <game>/update/: download/<asset>.part while it downloads; setup-<version>.part/ while it unpacks, renamed
// to setup-<version>/ with xcx-ready.json in it once whole (a ready package outlives a restart, so it is not fetched
// again). As the game starts the helper it writes xcx-started.json (with the time) and removes xcx-ready.json: a package
// is tried once, never again at every quit. result.json is the helper's answer (installer/update.py), read at the next start. A dropped package is
// renamed to setup-<version>.part/ first, which every start removes. Linux keeps the AppImage itself in setup-<version>/.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "update_check.h"

typedef enum {
    UPG_IDLE,          // nothing downloaded for the newest release (or it was cancelled or dropped)
    UPG_DOWNLOADING,   // done / total bytes
    UPG_VERIFYING,     // the SHA-256 of the whole file
    UPG_UNPACKING,     // done / total entries
    UPG_READY,         // whole and checked: the update runs at the next quit or at Restart
    UPG_FAILED,        // error says why; nothing in the install changed
} UpgState;

typedef enum {
    UPG_ERR_NONE,
    UPG_ERR_CANCELLED,   // the player stopped it (shown as a plain state, not an error)
    UPG_ERR_OFFLINE,     // the server could not be reached
    UPG_ERR_DOWNLOAD,    // the download broke off, or the server refused it
    UPG_ERR_CHECKSUM,    // the file is not the one the release lists (SHA-256 or size)
    UPG_ERR_DISK,        // not enough free space on the game's disk (need says how much)
    UPG_ERR_WRITE,       // a file could not be written
    UPG_ERR_DAMAGED,     // the package could not be unpacked
} UpgError;

typedef struct {
    UpgState state;
    UpgError error;
    char version[32];    // the release being fetched or ready ("0.2.1")
    char sha256[65];     // its package's digest (lower-case hex); "" for a ready package whose mark has none
    uint64_t done, total;   // bytes (DOWNLOADING, VERIFYING) or entries (UNPACKING); total 0 when unknown
    uint64_t need;       // UPG_ERR_DISK: the bytes it needs free
} UpgStatus;

// The release's Setup package for this system with a digest to check it by: Windows *windows*.zip, Linux *.AppImage.
// NULL when the release has none (then no Update button: the player updates by hand, as before).
const UpdAsset *upg_asset(const UpdRelease *r);
// The Update button is offered: not under RecompLauncher, and the release has such an asset.
bool upg_offered(const UpdRelease *r);
// Starts the download of r's package (a copy of what it needs is kept). False when one runs already, when that package
// is ready already, or when r has none. A package ready for another release (or another file of this one) is dropped.
bool upg_start(const UpdRelease *r);
// Stops a download or unpack that runs (it ends as UPG_IDLE with UPG_ERR_CANCELLED, its files removed), or drops a
// ready package (its folder is removed; the update then does not run at quit). The stop takes effect between reads; a
// connection still being made ends at WinHTTP's own timeouts (15 s; curl's on Linux) first.
void upg_cancel(void);
UpgStatus upg_status(void);
// Looks at <game>/update/ once per run (later calls return at once): a package left ready by an earlier run becomes
// UPG_READY, a package whose install ended without its version (result.json written since it started) goes, and the
// folders of finished or broken-off updates are removed on a thread. upg_status and upg_start do it
// too; the title screen calls it so a ready package shows before the window opens.
void upg_scan(void);
// Ready, and the package's program is there: true, and the caller closes the game (the helper starts as it quits).
// False otherwise; a package that lost its program is dropped and shows as UPG_ERR_DAMAGED.
bool upg_restart_now(void);
// Called as the game quits cleanly (the window closed, the game's own exit): starts the helper when a package is ready
// for a release newer than this one, unless a menu restart (rt_restart_game) already started a copy or Check for
// updates is off; from then on no menu restart starts one (rt_restart_claim).
void upg_at_quit(void);
// The last in-game update that did not bring a newer version, from <game>/update/result.json: true with the version it
// was for, the helper's message id (installer/text/en.json, "update.*"; may be "") and its exit code (3: it needs the
// game files, so Setup must be run by hand). False when there is none, or the installed version is that one or newer.
bool upg_last_failure(char *version, size_t vn, char *err, size_t en, int *exit_code);
