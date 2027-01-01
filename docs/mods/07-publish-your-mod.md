# 07 · Publish your mod

The [community library](https://github.com/jmars125/xcx-recomp-mods) is the list players see in the Mod Catalog. They install
and update your mod from there, and see its page with the cover and pictures before they install it. You add a mod with a
pull request on GitHub.

[Test your mod](06-test-your-mod.md) first. The library checks a mod's files, not whether it works.

## Which way fits your mod

| Your mod | How it is listed |
| --- | --- |
| A Lua mod or a `mod.json`, with nothing beside it but its page, pictures, texts and tutorial | **Hosted**: its files go in the library itself. [Do this](#a-hosted-mod). |
| Has a `romfs` folder, or others the game reads, such as `cheats` or `variants`, and no script or `.wasm` file | **Linked**: the download stays on your own page, such as GameBanana, and the library holds a link to it. [Do this](#a-linked-mod). |
| Has a script or a `.wasm` file, and a `romfs` folder too | **Hosted**, with the game files in a zip on your own page. [How the two go together](#a-mod-with-a-script-and-game-files). |
| Has a script or a `.wasm` file, and folders such as `cheats` or `variants`, but no `romfs` | The library can't take these. [Share the folder](#without-the-library). |
| Has a `.wasm` file, and none of those folders | **Hosted**, together with its source. [What it needs](#a-mod-with-a-wasm-file). |
| Has a DLL or SO | The library doesn't take compiled code. [Share the folder](#without-the-library). |

To install a hosted mod with a `.wasm` file, texts, a tutorial, or game files in a zip from the library, players need XCX Recomp
0.4.0 or newer ([more below](#players-on-an-older-version)).

Publish only what you made, or what its author lets you share. Never put the game's own files in a mod: a change to a large
game file can be shipped as a [patch](https://github.com/jmars125/xcx-recomp/blob/master/docs/file-patches.md) that holds
just your part.

## A hosted mod

You need a GitHub account, [Git](https://git-scm.com) and [Python 3](https://www.python.org). The
[starter mod](01-start-here.md#start-from-the-starter-mod) is laid out this way, so you can compare yours with it.

1. Fork [the library](https://github.com/jmars125/xcx-recomp-mods) and clone your fork.
2. Copy your mod's folder to `mods/<id>/`. The folder's name is the mod's id, the same one as in your `mod.json` or `mod.ini`.
3. Add an `info.ini` to that folder, or change the one from the starter mod. `license` says what others may do with your mod:

   ```ini
   description=Counts your fast travels, and says so.
   author=Your name
   license=MIT
   ```

4. Open a terminal in the library's folder and run its check. If `python` isn't found, try `py` on Windows or `python3` on
   Linux:

   ```text
   python tools/build_index.py
   ```

   It names the file and the problem when something doesn't fit. When everything does, it also writes the library's lists:

   ```text
   only in index-4.json, as they need a game that reads it: my-mod
   5 mods checked, the lists are written
   ```

   The first line is there for a mod that older versions of XCX Recomp can't install ([more below](#players-on-an-older-version)).
5. Commit your folder together with the lists, push to your fork, and open a pull request. The same check runs there.

If the lists conflict with somebody else's pull request, get the library's newest state, run the check again, and commit the lists
it writes. Don't edit them yourself. Get the newest state before a later update too:

```text
git pull --no-rebase https://github.com/jmars125/xcx-recomp-mods main
```

### What the check is strict about

| What | The rule |
| --- | --- |
| Cover | At most 300 KB and 1280 x 720, 16:9. |
| Other pictures | At most 500 KB and 1920 x 1080 each; the gallery's are 16:9. |
| All pictures | `.jpg` or `.png`, names in lower case, 4 MB together. |
| Tutorial pictures | `tutorial/<name>.jpg`: baseline JPEGs of exactly 704 x 400, at most 500 KB each, each shown on a page of the tutorial. |
| Pictures in a README or changelog | Each on a line of its own, and from your mod's folder, not from another site. |
| Extra files | Only the ones the library knows, at most 48 besides `src/`, and none empty. A picture that nothing shows is refused too. |
| Text files | LF line endings, and UTF-8 without a byte-order mark. Most editors show both at the bottom of the window. Git doesn't change the files you copied in, so save them with LF yourself. |
| Names of files and folders | None that Windows keeps for itself, such as `aux`, `con` or `nul`. |
| `version` | Three numbers, like `1.0.0`. |
| `requires` in `mod.ini` | Only mods with a script that are in the library. |
| `text/` | Needs `text/en.json`. The other languages can be `ja`, `fr`, `de`, `it`, `es`, `ko`, `zh-Hans` and `zh-Hant`. `words.json` may be there too, for words of the game's own. |
| `text/`, `tutorial/`, and rules, flags or `requires` in `mod.json` | Only without a `mod.ini`. [Name the script in `mod.json`](#a-modjson-instead-of-a-modini) instead. |
| `description` in `info.ini` | At most 399 bytes. |

The library can be behind the game. For now it refuses some newer parts of a `mod.json`, such as `feats`, `tables` and
`answers` in the rules, and it knows fewer names for `requires`. If it refuses something that `--check-mod` finds nothing wrong
with, [open an issue there](https://github.com/jmars125/xcx-recomp-mods/issues).

### A mod.json instead of a mod.ini

A Lua mod can do without `mod.ini`. Move what it says into `mod.json`: `"version"`, `"name"` and `"script": "main.lua"`. If `mod.ini` had
`api=1`, add `"api": 1` too, because a script named in `mod.json` runs as `api` 2 otherwise. A `coop` line
becomes `"coop"`, and the author goes in `info.ini`. Two things change:

- **A mod that yours needs** goes in `"depends"` instead of `requires`, at most 8 of them in the library. The Mod Catalog offers it to the
  player, but the game doesn't start it first, and starts your mod without it too. If yours can't run without the other mod, keep `mod.ini`.
- **Players before 0.3.0** can't install the mod after that ([more below](#players-on-an-older-version)).

### A mod with a `.wasm` file

A reviewer can read a Lua script, but not a `.wasm`. So the library also asks for its source, and somebody builds it again before the
mod is accepted: the result has to be the same file, byte for byte.

Follow the steps for [a hosted mod](#a-hosted-mod), and do these too before you run the check.

1. Name the file in `mod.json`, and list in `"requires"` what it is used for: `"wasm-mods"` for a `script`, `"wasm-draw"` for a `draw`,
   `"mod-screens"` for a [page in the game's menu](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-screens.md). A mod with several of these
   lists each one. Give it a `"version"` of three numbers, leave out `mod.ini`, and put the author in `info.ini` only.
   [What goes in the file](https://github.com/jmars125/xcx-recomp/blob/master/docs/wasm-mods.md).
2. Add the source in a folder `src/`: up to 32 UTF-8 text files, 256 KB together. Their names, and those of folders in it, have
   only letters, digits, `_`, `-` and `.`, and start with a letter, a digit or `_`. If the source is larger, put a `source=` line in
   `info.ini` instead, with a link to one commit on GitHub, GitLab or Codeberg, with all 40 digits, such as
   `https://github.com/you/mod/tree/<40 digits>`. A link to a branch or a tag is refused, because what it shows can change.
   Players don't download the source.
3. Build without debug information. It holds the name of your folder, so nobody else could make the same file. In C that is
   `"-Wl,--strip-all"`, in Rust `-C strip=symbols`. Give the memory a largest size too, of at most 1 MB, which the game asks for: in C
   `"-Wl,--max-memory=131072"` (keep the quotes: PowerShell can't read these flags without them), in Rust `-C link-arg=-zstack-size=8192 -C link-arg=--max-memory=1048576`.
4. Add a `build=` line to `info.ini`: the compiler, its version, and the command, all in one line of at most 600 bytes. It has to
   name each `.wasm` file it makes, and give the version with a dot, like `23.1`:

   ```ini
   description=Counts what you defeat, and says so at every tenth.
   author=Your name
   license=MIT
   build=clang 23.1.4: clang --target=wasm32 -O2 -nostdlib -ffreestanding -I <xcx-recomp>/tools/wasm_mod "-Wl,--no-entry,--strip-all,-z,stack-size=8192,--max-memory=131072" src/main.c -o main.wasm
   ```

A `.wasm` file lies beside `mod.json`, which names every one there is. Its name has only `a-z`, `0-9`, `_` and `-`, at most 58 of
them before `.wasm`. The file is at most 1 MB, with at most 256 KB of code and 32 KB in one function. A mod has one script, in Lua or as a `.wasm`; a
Lua mod can still have a drawing or a page in a `.wasm`. The
library's check looks at the form of the file, not at whether it works, so try the mod in the game first.

### A mod with a script and game files

One mod can have a script, in Lua or as a `.wasm`, and a `romfs` folder. Its two parts come from two places, and players still install
it with one press:

- **In the library**, in `mods/<id>/`: `mod.json`, the script, and the page with its texts and pictures.
- **On your own page**, such as GameBanana: a zip with the `romfs` folder. The library never holds those files.

1. Set up the folder as for [a hosted mod](#a-hosted-mod), without `romfs` and other folders of game files, such as `variants`,
   `minimap` or `cheats`: the library's check refuses them. `"variants"` in `mod.json` stays. The mod needs a
   [`mod.json`, and no `mod.ini`](#a-modjson-instead-of-a-modini). With a `.wasm` file, do
   [what that needs](#a-mod-with-a-wasm-file) too.
2. Pack the zip. It can be the whole mod, for players who
   [copy it into `mods`](https://github.com/jmars125/xcx-recomp/blob/master/docs/installing-a-mod.md#a-mod-with-a-script)
   themselves; **Install from a file** refuses it. The game takes `romfs` from it and, from beside it,
   `minimap`, `mapscreen`, `collectopedia`, `variants` and `art`. It leaves out everything else, a script too: the script that runs is the
   one in the library. Cheats are left out too.
3. Upload the zip, and download it again from your page. In the library's folder, run:

   ```text
   python tools/mod_zip.py "path/to/your.zip"
   ```

   It lists what the game takes from the zip, and prints the `sha256=` and `size=` lines for the next step.
4. Add four lines to `info.ini`. `url` is the address of the file itself, as for [a linked mod](#a-linked-mod):

   ```ini
   homepage=https://example.com/moonlit-streets
   url=https://example.com/moonlit-streets/download.zip
   sha256=the SHA-256 of the zip
   size=the size of the zip in bytes
   ```

5. Run `python tools/mod_zip.py <id>`, with your mod's id. It downloads the zip from `url` and compares it with `info.ini`, as a reviewer
   will.
6. Run the library's check and open a pull request, as for any hosted mod.

The library's check, also the one on your pull request, doesn't open the zip: `mod_zip.py` does. It wants a plain zip of at most
1 GB with one `romfs` folder in it: no password, no RAR or 7z, no Zip64, compressed with "deflate" or not at all. If a file name in it has an accent
and `mod_zip.py` refuses it, pack it again with 7-Zip: type `cu=on` under **Parameters** in its window, or give `7z` the option
`-mcu=on`. A mod that can only be downloaded from its page, or that
comes in several parts, can't be listed this way.

## A linked mod

1. Pack your mod as a zip, with `mod.json` and the files of its page beside `romfs`:

   ```text
   romfs/           the files your mod changes
   mod.json
   README.md
   CHANGELOG.md
   card/
   pictures/
   ```

   A folder with a name the game doesn't know is left behind when a player installs the zip, so keep your pictures in `card`
   and `pictures`. In a zip without `romfs`, such a folder makes the game refuse the whole zip.
   [Which files and folders are taken along](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-json.md#other-files-and-folders).
   A linked mod can't bring a script, a drawing or a page in the game's menu: the game refuses the whole zip, and the library's check
   doesn't notice. For one that has these as well, see [a mod with a script and game files](#a-mod-with-a-script-and-game-files).
2. Upload the zip to your page. Then download it from there, install that file with
   [Install from a file](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-catalog/installing.md#install-from-a-file) in
   a copy of the game, and [go through the checks](06-test-your-mod.md#a-round-of-checks) once more. This tests the
   file players will get. The catalog's own download is stricter about two things: the game's files have to be in a folder named
   `romfs`, as above, and file names with accents, or other letters beyond English, have to be stored as UTF-8 (in 7-Zip, `cu=on`
   under **Parameters**). **Install from a file** also takes a zip without either.
3. Fork [the library](https://github.com/jmars125/xcx-recomp-mods), clone your fork, and add `links/<id>.ini`:

   ```ini
   name=Moonlit Streets
   version=1.0
   description=Softer light in the city at night.
   author=Your name
   homepage=https://example.com/moonlit-streets
   url=https://example.com/moonlit-streets/download.zip
   sha256=the SHA-256 of the zip
   size=the size of the zip in bytes
   ```

   This mod is made up. `url` is the address of the file itself, not of the page with the download button. On GameBanana it looks
   like `https://gamebanana.com/dl/1234567`. The file is a zip of at most 1 GB, which is as much as the game downloads by itself.
   The library's check refuses a larger one, unless it is listed with `download=manual`, for players to fetch from your page: at
   most 4 GB, with `page=` and `file=` instead of `url=`.

   For the last two lines, open a terminal in the folder with the zip you downloaded in step 2:

   - **Windows**, in PowerShell:

     ```powershell
     (Get-FileHash -LiteralPath 'moonlit-streets.zip').Hash.ToLower()
     (Get-Item -LiteralPath 'moonlit-streets.zip').Length
     ```

   - **Linux:**

     ```text
     sha256sum 'moonlit-streets.zip'
     stat -c %s 'moonlit-streets.zip'
     ```

4. If your `mod.json` has rules, settings, answered flags or `variants`, its `requires` list has to name what they need, such as
   `mod-rules`, `settings-pages`, `flag-answers` or `setting-variants`. Otherwise players before 0.3.0 get the mod without those
   parts. Repeat the list here, as in `needs=mod-rules,row-keys`. The catalog then says so before a player downloads a mod their
   game can't run. If the check refuses a name that `--check-mod` accepts, the library doesn't know it yet:
   [open an issue there](https://github.com/jmars125/xcx-recomp-mods/issues) before you publish.

   A zip without a `romfs` folder needs the line `gamefiles=no`.
5. For pictures in the catalog, add a folder `links/<id>/` with `cover.jpg` and `1.jpg` to `8.jpg`, and a `pictures_from=`
   line that says whose they are and where they allow their use.
6. Run the check and open a pull request, as for [a hosted mod](#a-hosted-mod).

Link someone else's mod only if they allow it, and credit them as on their page.

[The library's README](https://github.com/jmars125/xcx-recomp-mods#readme) has every field and limit. It also covers RAR files, mods
that come in several parts, and sites such as Nexus Mods, where the download works only from the mod's own page.

## Without the library

Anyone can install a zip, RAR or 7z file with **Install from a file** in the Mod Catalog, except when the mod runs code of its
own. For a mod with a `.lua` or `.wasm` file, share the folder as a zip, and tell players to
[copy it into `mods`](https://github.com/jmars125/xcx-recomp/blob/master/docs/installing-a-mod.md#a-mod-with-a-script). If it also has a
`romfs` folder, or others such as `variants` or `minimap`, [name the script in `mod.json`](#a-modjson-instead-of-a-modini) and leave out
`mod.ini`. With a `mod.ini`, the game uses either the script or those files, not both. A mod with compiled code needs [more than that](../native-providers.md).

The catalog marks a mod that isn't in the library as **Not checked by the mod library**, and players get no updates for it.

## Updates

1. Raise the version in every file that has it: `mod.json`, `mod.ini`, and `version=` of a linked mod.
2. Write what changed in `CHANGELOG.md`. Players read it on the **Versions** tab.
3. Keep the id, and the names of settings, values and flags. Saves and settings remember them by name.
4. In the library, change the files. With a new zip, also change its `url`, `sha256` and `size`, in the link or in `info.ini`. For a
   hosted mod with a zip, a new zip or a new `url` needs a new version in `mod.json` too, even when nothing else changed: the check on your pull
   request refuses it otherwise. Run the check and open a pull request.

For a mod with a zip, upload the new one beside the old one, under an address of its own, and leave the old file up until a day or so
after the pull request is merged: until then the library, or a game that is still open, points to it. If your page can only replace
the file under the same `url`, the game refuses the download from that moment until the library has the new `sha256`.

Once the pull request is merged, players see the new version when they next start the game and open the Mod Catalog. Most mods
the game can download also update by themselves: the game looks once a day while it is played, and uses the new version from the
next start. Others wait until the player presses **Update**, for example when the update could matter to a save. That is
always so for a changed `.wasm` file, and for many scripts that change something in the game. A mod that can only
be downloaded from its own page waits for the player to fetch the new file.
[What decides that](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-catalog/installing.md#updates).
Settings and saves are kept.

## Players on an older version

The library keeps older lists for XCX Recomp before 0.3.0, and leaves out of them what those versions can't install. They still get:

- Lua mods with `api=1` and no `coop=` line in their `mod.ini`, whose `mod.json`, if there is one, only describes the mod: no
  settings, rules, flags, `depends`, `conflicts` or `saves_need`. Each mod it `requires` must be one of these too;
- linked mods without a `needs=` or `gamefiles=no` line.

They get your mod without its page and pictures.

Installing a hosted mod with a `.wasm` file, texts, a tutorial, or game files in a zip from the library needs XCX Recomp 0.4.0 or
newer. 0.3.x shows such a mod as needing a newer version, and doesn't download it. Versions before 0.3.0 don't list it.
