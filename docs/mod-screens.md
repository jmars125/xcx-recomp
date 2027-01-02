# Pages of mods in the game's menu

A mod can have a full page that opens from the game's own menu: a book of records, a planner, a list of goals. The mod is WebAssembly
([wasm-mods.md](wasm-mods.md) says how to write, compile and build one); it draws the page from the game's pieces and hears the controller. The game does the
rest: the row in the menu, the backdrop, windows and cursor in the look of its own pages, the bar of buttons, fonts, and
closing a page that goes wrong.

```json
{
  "id": "my-page",
  "requires": ["wasm-mods", "mod-screens"],
  "menu": {"list": "intel", "label": "{title}", "screen": "main.wasm"}
}
```

| Key | |
|---|---|
| `list` | the list of the game's menu the row goes in: `"intel"`, at its end, with room for two rows of mods, or `"party"`, after Soul Voices, with room for one |
| `label` | what the row says, `{name}` for a text of the mod's folder. At most 95 bytes, without a backslash (write `é` as it is, not as `\u00e9`); the menu shows the first 63, without the button icons |
| `screen` | the `.wasm` with the page; it may be the one of `"script"`, `"draw"` or `"decide"` |

Pages need game version 2.0.0. `"mod-screens"` in `"requires"` is needed: a game without pages would show the mod as on, and no row. The Party list came later: a row there needs `"party-list"` in `"requires"` as well. The rows go to the first mods on the **Load order** tab that
want one; the others say so on their page in the Mod Catalog.

Once a save has a Skell the game fills all nine places of the Party list. The tenth is made when the game starts, so a mod with a row there
that is turned on later shows it in such a save only from the next start (the log says so), and never while a mod has its own copy of the
menu's layout, `ui/image/03010_mainmenu.wilay`.

## The module

Three functions, all or none of them:

```c
#include "mod_api.h"
static int at;

void MOD_EXPORT(screen_open)(void) { at = 0; }

void MOD_EXPORT(screen_input)(uint32_t down, uint32_t held) {
    (void)held;
    if (down & PAD_B) screen_close();
    if (down & PAD_DOWN) at = (at + 1) % 3;
    if (down & PAD_UP) at = (at + 2) % 3;
}

void MOD_EXPORT(screen_draw)(uint32_t ms) {
    (void)ms;
    crumb("{title}");
    piece(PIECE_WINDOW, "{list}", 40, 60, 400, 200);
    for (int i = 0; i < 3; i++) {
        if (i == at) piece(PIECE_CURSOR, "", 52, 96 + 40 * (float)i, 376, 36);
        text_fit(i == 1 ? "{second|20}" : "{other}", 64, 104 + 40 * (float)i, 18, 350, 0xf0f4f8ff, 0);
    }
    hint(BUTTON_B, "{back}");
}
```

- **`screen_open`** when the page opens. The module is a fresh one each time: its memory is as in the file, so what is to last goes into the save with
  `store_set`, and what the script counts is there with `store_get` ([wasm-mods.md](wasm-mods.md), "Keeping numbers and sharing bytes").
- **`screen_input(down, held)`** once for each press, in their order, before the frame is drawn. `down` is the button pressed (`PAD_A` ... `PAD_DOWN`), `held`
  all that are down. The left stick counts as the arrows. A held arrow comes again after 0.35 s and then every 0.08 s; other buttons come once. A press is a call
  of its own, up to 32 while a frame is slow; buttons that went down at the same moment come in one. The sticks' clicks, ZL and ZR are not heard.
- **`screen_draw(ms)`** for every frame, with a clock in milliseconds. It draws the whole page: nothing stays from the frame before.

The page is up until `screen_close()`. While it is up the game hears no button. **Holding B for a second and a half always closes it**, whatever the page does. It also closes when
its mod is turned off.

## When the page closes

A page can't change the game itself: an action stops it. It leaves what the player chose in the store, and the mod's script does it once the page has closed:

```c
// the page
if (down & PAD_A) store_set("pick", item[at]), screen_close();

// the script
void MOD_EXPORT(on_page_closed)(void) {
    const uint32_t id = store_get("pick", 0);
    if (id && action_give(type_of(id), id, 1)) store_set("pick", 0);
}
```

- `"requires"` lists `"page-closed"`, beside the names above: a build without it refuses the whole module for a function it does not know.
- Only the script of the page's own mod is called, a moment after the page closed, **however it closed**: by `screen_close`, by B held down, with the menu, or because the page was
  stopped or could not open. So write the choice when the player makes it, and take it out of the store once it is done. A mod that was turned off is not called.
- It is the script's function, in WebAssembly. Lua scripts and [rules](mod-logic.md) don't hear it.
- It is handled as a game event is: it has the same steps, and a script stopped in it is back at the next save load. Like one it can be
  missed when very many come at once: the choice waits in the store for the next close. `EVENT_SEQ` counts the pages of all mods, so a gap in it means nothing.

## Drawing

All numbers are pixels of a 1280 x 720 page, which the game puts in the middle of any picture as large as fits. Colors are `0xRRGGBBAA`. What is drawn later is on top.

| Call | |
|---|---|
| `piece(PIECE_..., title, x, y, w, h)` | a part of the game's look: `WINDOW`, `POPUP`, `CURSOR`, `GRAB` (the cursor while something is moved), `BOX`, `CHECKED`, `TICK`, `PADLOCK`, `BUTTON` (the title names it: `"{button.l}"`) |
| `picture(name, x, y, w, h, tint)` | one of the game's own pictures: `art.12` an art's icon, `class.7` a class's emblem, `pc.0` a character's portrait (the player's with their hair). As large as fits in the middle; a wide place cuts a portrait. A tint of `0xffffffff` leaves it as it is, a darker one dims it. One the game does not have leaves its place empty, as does each for the frame it is first asked for |
| `text(s, x, y, size, angle, color, flags)` | one line; `CENTER`, `RIGHT` and `MIDDLE` say what `x` and `y` are. `NUMERALS` is for a box alone: a page leaves such a text out |
| `text_fit(s, x, y, size, w, color, flags)` | one line, cut with dots where it is wider than `w`; gives the width it took |
| `para(s, x, y, size, w, line, color)` | lines broken at `w`, `line` pixels apart; gives the height |
| `text_width(s, size)` | how wide a text is |
| `rect`, `line`, `circle`, `quad`, `panel`, `bar` | plain shapes; a `quad` with one corner given twice is a triangle |
| `clip(x, y, w, h)` | what follows is cut to that part; with a width of 0 to the whole page again |
| `crumb(s)` | where the page is, at the top left |
| `hint(BUTTON_..., word)` | a button and what it does in the bar at the foot, from the right; `BUTTON_MINUS` on the left, `BUTTON_SIDES` is left and right |
| `note(s)` | a band across the middle: a word to the player over the whole page |

`value`, `setting` and `now` read the mod's [rule values](mod-logic.md) and [settings](mod-settings.md). Actions and the other calls marked "script" or
"draw" alone in `mod_api.h` stop the page.

## Texts

The texts are in the mod's folder ([mod-folders.md](mod-folders.md)), `text/en.json` (`{"format": 1, "texts": {"title": "My Page"}}`) and one file for each other language, and the page names them in braces. The mod never
handles a player's language: the game fills the text in, measures it and picks the font.

- `{name}` is the text of that name, in the language of the game. One without a translation is in English.
- `{name|20|{hero}}` gives it parts: they stand for the `%d` and `%s` of the text in their order, and a part may be a name itself, four deep.
  A percent sign in a text with parts is written `%%`.
- The game has names of its own, by row, in its language and with the changes of the mods it started with: `{pc.0}` is a character (0 the
  player's own, by the name they chose), `{class.7}` a class, `{art.12}` an art, `{art.12.about}` and `{art.12.range}` its two lines, empty
  for an art without them. [`fact`](#the-party-arts-and-classes) gives the rows. They come before the folder's texts, and a row the game has not stays as it was written.
- `{button.a}` (`b`, `x`, `y`, `l`, `r`, `plus`, `minus`) is that button as the player's controller shows it.
- Keep every word a player reads in these files. In Japanese, Korean and Chinese the game's font has the characters of the files, and may lack one that is only in the module.
- Changed files are read again when a mod is turned on or off or updated, and at the next start.
- A name nobody has stays as it is written, braces and all, so a slip of the pen shows.

[examples/mods/field-goals](../examples/mods/field-goals) is a whole page in one file with the script that counts for it: a list with bars, a popup, and texts in English and German.
[examples/mods/art-book](../examples/mods/art-book) shows what the game knows: every learned art of a member with its icon, name and numbers, in a list that scrolls, sorts and filters.

## The party, arts and classes

A page and the mod's script read a fixed list of facts with `fact(what, row, i)`. Characters, arts and classes are the rows of the game's own tables; the player's own
character is row 0. An art's row is 1 to 255, also one a mod added. The answer is 0 when there is none. Without a save in play nobody is there.
Facts, the game's names and its pictures are newer than pages: a mod that uses them names `"game-facts"` in `"requires"` too, so an older build leaves the mod out and says why.

| `what` | `row` | `i` | |
|---|---|---|---|
| `PARTY`, `ROSTER` | a place | | the character there, in the active party or among all who joined; `NOBODY` past the last. Hired avatars are left out |
| `PC_LEVEL`, `PC_HEARTS`, `PC_CLASS`, `PC_RANK` | a character | | hearts of affinity 0 to 5, none for the player's own |
| `PC_WEAPON` | a character | 0 ranged, 1 melee | the type of the weapon worn |
| `PC_ART` | a character | a place, from 0 | the learned art there; 0 past the last |
| `PC_ART_LEVEL` | a character | an art | 0 when it is not learned |
| `PC_PALETTE` | a character | a slot, 0 to 7 | its art, 0 for an empty slot |
| `ART_KIND` | an art | | 1 melee, 2 ranged, 3 debuff, 5 buff or healing, 6 aura, healing ones too (there is no 4) |
| `ART_BUFF`, `ART_ELEMENT`, `ART_TP_COST` | an art | | the status it puts on, its element, the TP it costs |
| `ART_WEAPON` | an art | | the weapon type it needs: 1 to 6 and 13 are ranged, 7 to 12 melee, others a class's own; 0 for an art the game does not have |
| `ART_POWER`, `ART_RECHARGE` | an art | a level, 1 to 5 | percent, and thirtieths of a second |
| `CLASS_TOP_RANK` | a class | | the highest rank |
| `CLASS_WEAPON` | a class | 0 ranged, 1 melee | the weapon type it wears |

```c
for (uint32_t i = 0, who; (who = fact(PARTY, i, 0)) != (uint32_t)NOBODY; i++) { ... }
```

- The same rows give names and pictures: `text("{art.52}", ...)` is the art's name in the player's language, `picture("art.52", ...)` its icon with the ring of its weapon.
- Everything comes from the player's own game while it runs. Facts and names have the changes of the mods that were on when it started; pictures are the game's own, without a mod's replaced sheet. A mod ships none of it, and can't change it here. (Files of a mod replaced while the game runs may show before the game uses them.)
- Arts, classes and names are there once the game has read its tables: ask in `on_save_loaded` or later, not in `init`.
- A fact costs 96 steps, and a frame has 100,000. A long list is best read once when it changes, before the frame is drawn, as Art Book does, not at every press.

## Limits

| | |
|---|---|
| steps | 100,000 for a frame: `screen_open`, all presses and `screen_draw` together |
| shapes and texts | 1,024 shapes and 32 KB of text a frame |
| one text | 512 bytes, 1,023 with its names filled in |
| filled in | 128 KB of text a frame with its names filled in; measured texts have as much again |
| paint | a frame's shapes cover at most 24 pages |
| the module | as every module ([wasm-mods.md](wasm-mods.md#on-the-players-pc)) |
| folder texts | 1,024 names a mod, 16 mods |

A page past the first two, or one that traps, is **closed in the same frame**: the menu under it answers again, a notice on the field and the mod's page in the Mod Catalog
say that it stopped, and the log has the reason. The row stays, and choosing it starts the page anew. A single shape with a number that is not one, an unknown
piece, a text that is too long or not printable, and what comes past the paint or the filled-in text of a frame is left out alone, with a line in the log. A text that can't be measured is 0 wide.

A mod without a page costs nothing, and one with a page nothing while it is closed: the module is only loaded when its row is chosen.

## In the code

- `runtime/mod_screen_row.h`: `"menu"` in mod.json, for the game and for `--check-mod`.
- `runtime/mod_screen.c`: the rows, the page that is up. The game's thread reads the controller and queues presses, the overlay's thread runs the module. The
  menu's update never waits for a mod. `mod_game_page_closed` (`runtime/mod_game.c`) hands a closed page to its mod's script.
- `runtime/mod_menu_adapter.c` puts the rows into the game's lists; `runtime/party_layout.c` and `runtime/party_row10.c` make the Party list's tenth ([menu-rows.md](menu-rows.md)).
- `runtime/game_facts.c`: the facts and names. `runtime/game_party.c` reads the save in play, `runtime/game_tables.c` the game's tables, once, when a mod first asks.
  `runtime/ui/game_pics.cpp`: the pictures; a sheet of the game is loaded when a page first asks for one of its pictures.
- `runtime/wasm_page.c`: what a page may hold, and the names in its texts. `runtime/mod_texts.c`: a folder's texts by name.
- `runtime/ui/screen_page.cpp` draws it.
- Tests: `tests/wasm_page_test.py`, `tests/mod_screen_test.py`, `tests/screen_page_test.py`, `tests/game_facts_test.py`, `tests/game_party_test.py`, `tests/game_tables_test.py`, `tests/mod_check_test.py` (the notes on `"menu"`), `tests/folder_text_test.py` (with `mod_texts.c`), `tests/menu`, `tests/wasm_mod_build_test.py`, and for a page that closed `tests/mod_events_test.py` and `tests/mod_wasm_test.py`.
