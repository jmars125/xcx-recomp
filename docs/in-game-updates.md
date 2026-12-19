# In-game updates

A new release of XCX Recomp brings fixes and features, but nothing in the game says when one is out. With the update
check on, the game asks GitHub once a day whether a newer release exists and tells you where you already look: a card
on the title screen, and the version at the top right of the F1 menu, which opens the release notes.

The update window's **Update** button downloads the new release's Setup, checks it, and builds the new version in the
background while you are at the title screen. When you quit (or at once with **Restart and update**) your saves are
backed up, the new version takes the old one's place in a few seconds, and the game starts again at the title screen.
The version it replaced is kept, so you can go back to it. You can still run the newer `XCX-Setup.exe` by hand as
before; the window's **Release page** button opens the release on GitHub.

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
4. **Ready.** From now on the new version builds in the background ("Building in the background" below), and quitting
   the game (closing the window, or the game's own exit) installs it: Setup waits for the game to close, backs up
   `profile/` to `update/save-backups/`, swaps the built version in (or, while the build is not done, rebuilds the game
   in place) and starts it again. With the background build off ("0.2.1 is ready: it installs when you quit.") the
   quit always rebuilds in place. **Restart and update** does the same at once;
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
"Updating from the game"). After a successful update the game removes the package it downloaded, except after a
switch that kept the old version: then its Setup stays for going back.

On Linux the AppImage mounts itself through FUSE; where `/dev/fuse` or `fusermount` is missing (some containers), the
game asks it to unpack itself into a temporary folder and run from there instead.

## Building in the background

Once a package is ready, the new Setup builds the new version into `update/staged/` beside the game (its `--stage`,
[installer.md](installer.md), "Updating from the game"), so the switch at quit is a swap of a few seconds instead of a
rebuild of some minutes.

- **At the title screen it starts by itself**, at the lowest priority (Windows' idle class; on Linux nice 19 and the
  lowest autogroup weight), with only as many compile jobs as the memory left free beside the game holds. The window
  shows how far it is, and that it pauses once you load a save.
- **Once a save is loaded it steps aside**: the game asks Setup to stop, and Setup ends its tools at once, so their
  memory and processor time go back to the game. It goes on where it stopped at the next title screen (Return to Title,
  or the next start). In the world the window offers **Keep building while I play**: then it runs on at the lowest
  priority with a quarter of the processor's threads (at least one; two on a Steam Deck), so the game comes first.
  **Pause the build** steps aside again. A build never outlives the game: Setup also stops when the game ends.
  On Linux without FUSE (the AppImage then runs unpacked, as above), a compile running as the game ends may go on
  until it finishes by itself.
- **When it is done**, a card says so ("XCX Recomp 0.2.1 is ready", in the look of the title card; also in the world
  when you kept the build going there, and never over F1), and the window
  says "0.2.1 is built: it switches in a few seconds when you quit." Quitting, or **Restart and update**, then starts
  Setup's swap (`--apply-staged`): it backs up the saves, swaps the new build's files in by renames, keeps the ones it
  replaced in `update/previous/`, and starts the game again. A build finished in an earlier run is found again at the
  next start.
- **A quit before it is done** installs the update the long way, as above: Setup's update mode rebuilds in place.
  The same happens when the background build failed (the window says so in amber), when another Setup kept it from
  running for about twenty minutes, and when the build can't be swapped in at the quit (the install changed since:
  Setup was run by hand, say); it is not tried again in that run.
- **Shaders**: with "Prepare shaders" set to now, the staged build prepares its shader seed as "background" instead,
  so the new version translates its shaders at its first start while you play; the swap stays a matter of seconds.
- **Room**: the build takes the room of a second game build (several GB) in `update/staged/` until the swap, and the
  replaced version stays in `update/previous/` afterwards. `update/staged/` also stays after **Don't install** or
  **Skip this version**, until the next update replaces it.
- No background build with **Check for updates** off (the package then waits, as above) or under RecompLauncher.

## Going back

After a switch the version it replaced stays in `update/previous/`, and the Setup that made the switch in
`update/setup-<version>/`. While nothing newer is out, the version in the F1 title strip reads "0.2.1 · 0.2.0 kept",
and Y, U or a click opens the window with **Go back to 0.2.0**. The press asks first (a second press goes), then the
game closes, Setup's `--rollback` backs up the saves and swaps the kept version back in, and the game starts again on
it. Only one version is kept: the next update replaces it, and an update installed the long way (a rebuild in place)
keeps none. After going back the newer release shows as available again; **Skip this version** quiets it. After going
back, `update/previous/` holds the newer build until the next update replaces it. With
**Check for updates** off there is no plate and no going back from the game. A going back that Setup refused (the kept
version was made for other game files, say) is not offered again.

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
