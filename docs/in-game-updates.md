# In-game updates

A new release of XCX Recomp brings fixes and features, but nothing in the game says when one is out. With the update
check on, the game asks GitHub once a day whether a newer release exists and tells you where you already look: a card
on the title screen, and the version at the top right of the F1 menu, which opens the release notes.

The game never downloads or installs anything. To update, run the newer `XCX-Setup.exe` as before; the window's
**Release page** button opens the release on GitHub.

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

## What's new

The first time the game starts after an update, the title screen opens the F1 menu with a **What's new** window for
the version you now have: its highlights, the people who made the release, and every change, by area. It shows once per
version, works offline, and works the same when RecompLauncher did the updating.

- **Highlights** are cards at the top. A highlight that adds a setting has **Try it**: it closes the window and puts
  the F1 menu's cursor on that setting, on whichever tab has it. When no tab shows it (a setting this system or Menu
  style hides), F1 stays on the tab it was on.
- **The release's contributors** are named on their own strip under the highlights, in at most three lines (a longer
  list ends in "+N"). The strip links to the F1 menu's **Credits** tab: choosing it closes the window and leaves F1
  open there.
- **Every change**, by area (Crashes, Graphics, Game and menus, ...), fills the pane below; the mouse wheel, L and R
  on a controller, or Page Up and Page Down scroll it.
- B or Esc closes the window, and the F1 menu with it when the window opened it.
- Under RecompLauncher the plate at the top right of the F1 menu ("0.2.1 · RecompLauncher") opens the same window
  again: Y on a controller, U on the keyboard, or a click.

**What's new after an update** (the F1 menu's Game tab, **Updates** group; `whats_new` in the `[game]` section of
`xcx.ini`): `1` (*On*, the default) or `0` (*Off*: never). The setting does not depend on the update check.

The notes come with the release, not from the network: Setup writes `whats-new.json` into the game folder when it
installs or updates a release (`installer/whats_new.py`), from the release's changelog fragments. Test builds carry
none, so they never show the window. A release candidate's notes match only that candidate: `0.3.0-rc1` and `0.3.0`
are different versions, each with its own notes and its own first start. The game keeps the version it last started on in
`update/whats-new-seen.txt`; a start on another version with notes for it shows the window, and the window records the
new version as soon as it opens. A start with nothing recorded counts as a new version too. A start with What's new
off records the version all the same, so turning it on later never brings up an older release's notes. Notes with
neither highlights nor changes (a release of only internal changes) show nothing. When the game folder can't be
written, the record can't be kept and the window shows at every start, like the update check's own state.

![What's new at the title screen: three highlights, the release's contributors and the changes by area.](images/in-game-updates-whats-new.webp)
*What's new in the Game menu style (a test release)*

## What is sent

One request a day to `api.github.com`, for the project's public list of releases. Nothing about you or your game goes
with it. Drafts and pre-releases are left out, and so are tags that are not a plain version number. After a failed
check (no connection, GitHub busy) the game tries again at the next title screen at least an hour after the failed
try, or at the next start. The answer is kept in `update/state.json` in the game folder, so the plate and the notes
show at once on the next start, even offline.

## RecompLauncher

When RecompLauncher starts the game (it sets `RECOMPLAUNCHER`), the game never checks: the launcher keeps the game up
to date and its rules ask games not to check for updates themselves. The plate still shows, whatever the setting: it
reads the full version text, then "· RecompLauncher", and opens What's new for the installed version (when the
install has its notes; otherwise nothing). The Check for updates row is grayed out with
"RecompLauncher keeps this game up to date.".

## For release makers

A release whose notes contain the line `<!-- xcx: critical -->` is shown as an important fix, to everyone whose version
is older than it, even after newer releases without the marker. The marker is an HTML comment, so the release page on
GitHub does not show it. The notes are drawn in the window from their Markdown: headings, lists, bold and the text of
links. HTML comments and tags are dropped, and anything else shows as plain text.

For tests, the environment variable `XCX_UPDATE_FEED` (an https URL or a local file in the shape of GitHub's releases
API; it is not an `xcx.ini` setting) replaces the GitHub request, and every title screen then checks. The answer, the
skip and the card then live in `update/state-test.json`, so a test never touches the player's `update/state.json`.
`tests/update_check/feed.json` is such a file. `XCX_WHATS_NEW_TEST` (environment only) names a notes file in the
shape of `whats-new.json` that is shown whatever version it names; its record lives in `update/whats-new-seen-test.txt`.
A driven start (`--seconds`, `XCX_INPUT_SCRIPT` or any test key) without it neither shows What's new nor records the
version, so a scripted run in a player's folder never uses up their window.

### Highlights in a release

A changelog fragment proposes itself as a highlight with a `highlight: <title>` line, and may name the setting it adds
(`setting: XCX_KEY`, which gives the card its Try it); `changelog/README.md` ("Highlights") says how. The release
picks one to three of the proposals (`--highlights`); without that it has none and the window shows the notes alone.
The game offers Try it only for a key among its own settings, so a key a later change renamed or removed gives a card
without the button. The window does not draw pictures: the packages carry none yet, and a `picture:` line is ignored.
