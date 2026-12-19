# In-game updates

A new release of XCX Recomp brings fixes and features, but nothing in the game says when one is out. With the update
check on, the game asks GitHub once a day whether a newer release exists and tells you where you already look: a card
on the title screen, and the version at the top right of the F1 menu, which opens the release notes.

The update window's **Update** button downloads the new release's Setup, checks it, and installs it when you quit (or
at once with **Restart and update**): your saves are backed up, Setup rebuilds the game from the files you already have,
and the game starts again at the title screen. You can still run the newer `XCX-Setup.exe` by hand as before; the
window's **Release page** button opens the release on GitHub.

**Check for updates** (the F1 menu's Game tab, **Updates** group; `update_check` in the `[game]` section of `xcx.ini`):

| Value | What it does |
|---|---|
| `daily` (*Daily*, the default) | once a day, when the title screen shows, the game reads the project's list of releases |
| `off` (*Off*) | no check, no card, and (outside RecompLauncher) no plate; `update/state.json` is not even read |

Only `off` turns the check off; any other word means Daily. The setting applies at once.

## What you see

- **The title card.** When a newer release is out, a card in the corner of the title screen says so for at least 12
  seconds, once per release, in the game's language, a few seconds after the title screen comes up. When any release
  since yours is marked as an important fix, a second line says so. Open the menu while the card shows (F1, or Minus and
  Plus together on a controller: the card shows the buttons of whichever you used last) and the update window opens.
  Loading a save from the F1 menu is not a visit to the title screen: no card and no check then.
- **The version plate.** While a newer release is out, the version at the top right of the F1 menu shows the version
  you have and the one that is available ("0.2.1 available"), in amber for an important fix. Click it, or press Y on a
  controller or U on the keyboard, to open the update window. In the Game menu style the footer's hints add the same
  key ("See 0.2.1"); the Classic style has no hint line, so its plate names the key itself.
- **The update window**, over the F1 menu: your full version (with the build and the game version, as the F1 menu's
  version line has them), the new one, **Skip this version**, **Release page** (it has the cursor when the window
  opens), and the notes of every release since the one you have, newest first. When the important fix is not the
  newest release, the window says which one it is. B or Esc closes it. While it is up, the F1 menu behind it is dimmed
  and takes no clicks.

![The title screen with a card at the top left: XCX Recomp 0.2.2 is out, the release title, and Press F1.](images/in-game-updates-card.webp)
*The title card (a test release list)*

![The update window over the F1 menu: the installed and new versions, Skip this version, Release page, and the notes.](images/in-game-updates-window.webp)
*The update window in the Game menu style*

**Skip this version** quiets that release and every older one: the card and the plate come back only for a newer
release. The menu has no way to undo a skip; the next release shows as usual.

## Updating from the window

**Update** shows only when the release has a Setup package for your system (`XCX-Setup-<version>-windows.zip` on
Windows, the `.AppImage` on Linux) with a SHA-256 digest on GitHub, and never under RecompLauncher.

1. **Downloading.** The package downloads in the background, with its progress in the window. You can close the window
   and play on meanwhile; **Cancel** stops it and removes what was downloaded (it downloads into `update/download/`).
   Before it starts, the game checks that the game's disk has room for the package and the rebuild: on Windows the zip,
   its unpacked files (about four times the zip) and 2 GB; on Linux the AppImage and 2 GB. A release that lists a
   package over 2 GB is not offered.
2. **Checking.** The whole file's SHA-256 must match the digest GitHub lists for it, and its size the listed size. A
   file that does not match is deleted.
3. **Preparing.** On Windows the package is unpacked into `update/setup-<version>/` in the game folder; on Linux the
   AppImage is put there. `xcx-ready.json` in that folder marks it whole and checked.
4. **Ready.** "0.2.1 is ready: it installs when you quit." From now on, quitting the game (closing the window, or the
   game's own exit) starts the new Setup's update mode, which waits for the game to close, backs up `profile/` to
   `update/save-backups/`, rebuilds the game in place and starts it again. **Restart and update** does the same at once;
   in the world it asks first, as F1's Restart does, because anything since the last save is lost. **Don't install**
   removes the prepared package, and quitting then changes nothing. A ready package stays ready across restarts: it is
   not downloaded again. **Update** for a newer release replaces a package still ready for an older one. With **Check
   for updates** off, a ready package waits: it installs at a quit once the check is on again.

If anything goes wrong before the game quits (no connection, a broken-off download, a checksum that does not match, too
little room, a file that cannot be written, a package that cannot be unpacked) the window says so and offers **Try
again**: nothing in the game folder has changed. A package is installed from once: as the game starts Setup's update
mode, it writes `xcx-started.json` beside the package's ready mark. When that update ends without the new version
(Setup stopped, or the new release needs your game files again, for a new game update for example), the next start
removes the package, and the window says what happened and offers **Update** again; for game files it asks you to run
XCX-Setup by hand. An update that sends no answer at all (stopped before it began) counts as ended after two hours. No
quit starts a failed update again. If Setup's update mode can't be started after **Restart and update**, the game
starts again as F1's Restart does. Setup's own record of the run is `update/result.json` ([installer.md](installer.md),
"Updating from the game"). After a successful update the game removes the package it downloaded.

On Linux the AppImage mounts itself through FUSE; where `/dev/fuse` or `fusermount` is missing (some containers), the
game asks it to unpack itself into a temporary folder and run from there instead.

Starting F1's **Restart** (after a mod change) while an update is ready restarts the game without updating it; the update
then runs at the next quit.

## What is sent

One request a day to `api.github.com`, for the project's public list of releases. Nothing about you or your game goes
with it. **Update** downloads the release's Setup package from GitHub; nothing is sent with that either. Drafts and pre-releases are left out, and so are tags that are not a plain version number. After a failed
check (no connection, GitHub busy) the game tries again at the next title screen at least an hour after the failed
try, or at the next start. The answer is kept in `update/state.json` in the game folder, so the plate and the notes
show at once on the next start, even offline.

## RecompLauncher

When RecompLauncher starts the game (it sets `RECOMPLAUNCHER`), the game never checks: the launcher keeps the game up
to date and its rules ask games not to check for updates themselves. The plate still shows, whatever the setting: it
reads the full version text, then "· RecompLauncher", and opens nothing. The Check for updates row is grayed out with
"RecompLauncher keeps this game up to date.".

## For release makers

A release whose notes contain the line `<!-- xcx: critical -->` is shown as an important fix, to everyone whose version
is older than it, even after newer releases without the marker. The marker is an HTML comment, so the release page on
GitHub does not show it. The notes are drawn in the window from their Markdown: headings, lists, bold and the text of
links. HTML comments and tags are dropped, and anything else shows as plain text.

For tests, the environment variable `XCX_UPDATE_FEED` (an https URL or a local file in the shape of GitHub's releases
API; it is not an `xcx.ini` setting) replaces the GitHub request, and every title screen then checks. The answer, the
skip and the card then live in `update/state-test.json`, so a test never touches the player's `update/state.json`.
`tests/update_check/feed.json` is such a file. A test feed's assets may name local files (`file:<path>`) instead of
https links; `XCX_UPDATE_TEST_SLOW_MS` slows such a copy down (milliseconds per 64 KB) so the progress can be seen.
