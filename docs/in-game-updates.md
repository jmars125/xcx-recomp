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
- **The status window.** With nothing newer, the version text looks as it always did, but a click (or Y, or U) opens
  a small window that says how the check stands: up to date, with when it last checked ("checked 5 min ago") and a
  newer release you skipped, if there is one; why the last check failed (no connection, an error from GitHub, GitHub's
  hourly limit for your network, an answer that could not be read, or a check that cannot run here: a game folder it
  cannot write to, or no curl on Linux) and when
  the last good check was; or that the check is off. **Check now** checks at once. It can be pressed once a minute, and
  while it waits it counts the seconds down; after GitHub's hourly limit it waits out the hour. When a check finds a
  newer release, the update window takes the status window's place.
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

## What is sent

One request a day to `api.github.com`, for the project's public list of releases. Nothing about you or your game goes
with it. Drafts and pre-releases are left out, and so are tags that are not a plain version number. After a failed
check (no connection, GitHub busy) the game tries again at the next title screen at least an hour after the failed
try, or at the next start; after GitHub's hourly limit, the next start waits out the hour too. The answer is kept in
`update/state.json` in the game folder, so the plate and the notes show at once on the next start, even offline. The
file also keeps how the last check went, so the status window can say so after a restart.

GitHub allows 60 requests an hour without sign-in, shared by everyone behind one address (a household, a school, a
café). The game tells that limit apart from other refusals by the answer's `X-RateLimit-Remaining` header.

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
`tests/update_check/feed.json` is such a file. With a local file, `XCX_UPDATE_FEED_ANSWER` stands in for the server's
answer: `offline`, or an HTTP status (`403` and `429` as GitHub's rate limit sends them, others as an error; `200` reads
the file).
