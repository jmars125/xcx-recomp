<!-- Made by tools/mod_capabilities.py from tools/data/mod-capabilities.json: change that file, not this one. -->
# What a mod can ask of the game

Every name a `mod.json` can give in `requires`, `features` and `build`, with the first release that has it.
[Compatibility](mods/04-compatibility.md#name-what-your-mod-needs) says how to use them, and what it means when a name is
deprecated or removed.

The copy of this page [on `master`](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-capability-list.md) is the newest: a name can be
deprecated after a release.

**Not released yet** is for what the next version brings. A mod that needs it waits in the library until a release has it.

## Capabilities

For `requires`: what the game has to have for your mod to work.

| Name | What it gives you | Since |
|---|---|---|
| [`row-keys`](mod-ids.md#row-keys) | Row keys made of names in your tables, so that two mods never add the same row. | 0.3.0 |
| [`row-like`](bdat-merge.md#tables-of-only-some-rows) | `$like` in a table of only some rows: a new row that starts as a copy of another. | 0.3.0 |
| [`row-remove`](bdat-merge.md#removed-rows) | `$remove` in a table of only some rows: takes rows of the game out. | 0.3.0 |
| [`patch-names`](file-patches.md#numbers-of-the-mods-own-flags) | File patches that put in the number the game gave one of your flags. | 0.3.0 |
| [`flag-answers`](mod-flag-answers.md) | Flags with an `answer`, and `options` for the features your mod turns on. | 0.3.0 |
| [`settings-pages`](mod-settings.md#a-page-in-modjson) | `settings` in `mod.json`: a page with your mod's own settings. | 0.3.0 |
| [`setting-flags`](mod-settings.md#conditions-that-follow-a-setting-setting-in-flags) | Flags whose answer is one of your settings (`@setting:`). | 0.3.0 |
| [`setting-variants`](mod-settings.md#settings-the-game-reads-at-the-start) | `variants`, and table values that come from a setting. | 0.3.0 |
| [`saved-names`](mod-state.md#renaming-a-saved-value) | `was`: a new name for something a save keeps, without losing it. | Not released yet |
| [`game-events`](mod-logic.md#events) | Game events and actions for scripts. | 0.3.0 |
| [`chest-events`](mod-logic.md#events) | The event `chest.dropped`, and `own` in `enemy.defeated`. | 0.3.0 |
| [`mod-rules`](mod-logic.md#rules) | Rules in `logic`: what happens at a game event, without a script. | 0.3.0 |
| [`answer-chest-bonus`](mod-logic.md#answers) | Answers to the question `chest-bonus`. | 0.3.0 |
| [`ask-chest-bonus`](mod-logic.md#sums) | Answers to `chest-bonus` that count with what the game gives along with the question. | 0.3.0 |
| [`mod-choices`](mod-choices.md) | `decide`: your mod makes a choice for the game, such as a squad member's next move. | Not released yet |
| [`mod-tutorials`](tutorials.md#from-any-mod) | A tutorial of your own in the game's tip window, and what opens it. | 0.3.0 |
| [`mod-screens`](mod-screens.md) | `menu`: a page of your mod in the game's own menu. | 0.3.0 |
| [`party-list`](mod-screens.md) | `"list": "party"` in `menu`: the row of your page is in the Party list, not in Intel. | Not released yet |
| [`page-closed`](mod-screens.md#when-the-page-closes) | `on_page_closed`: your script hears that your page in the game's menu has closed. | Not released yet |
| [`game-facts`](mod-screens.md#the-party-arts-and-classes) | `fact`, `picture` and names such as `{art.12}`: the party, its arts and classes, with the game's own names and pictures. | Not released yet |
| [`wasm-mods`](wasm-mods.md) | A script in WebAssembly (`"script": "main.wasm"`). | 0.3.0 |
| [`wasm-draw`](wasm-mods.md#drawing) | Drawing over the game from WebAssembly (`draw`). | 0.3.0 |
| [`mod-builds`](mod-builds.md) | `build`: files the game makes on the player's PC from their own game. | 0.3.0 |
| [`creator-hairstyles`](character-creator.md) | The feature `creator-hairstyles` is in this build. | 0.3.0 |
| [`creator-facial-hair`](character-creator-beards.md) | The feature `creator-facial-hair` is in this build. | 0.3.0 |

## Features

For `features`: what is built into the game and that a mod turns on. A game that lacks one ignores it; only `requires` keeps your mod off that game. Where a capability has the same name, put it in `requires` too.

| Name | What it gives you | Since |
|---|---|---|
| [`battle-spoils`](battle-spoils.md) | Takes everything after a battle without the Battle Spoils window. | 0.3.0 |
| [`creator-facial-hair`](character-creator-beards.md) | Mustache and beard styles in the character creator. | 0.3.0 |
| [`creator-hairstyles`](character-creator.md) | Every hairstyle in the character creator, for everyone. | 0.3.0 |
| [`enemy-index-stages`](enemy-index-stages.md) | Enemy Index entries that fill in as you defeat the enemy. | 0.3.0 |
| [`feats`](feats.md) | Feats: records with four tiers each, a card when you reach one, and a screen of their own. | 0.3.0 |
| [`positioning`](squad-positioning.md) | Squad members walk to a foe's back or side before an art that does more from there. | 0.3.0 |
| [`stack-size`](bigger-item-stacks.md) | Bigger stacks of items. | 0.3.0 |
| [`target-lines`](target-lines.md) | Arcs in battle that show who is attacking whom. | 0.3.0 |

## Builders

For `build`: what the game makes for a mod on the player's PC. Put `mod-builds` in `requires` too, and the capability with the builder's own name where there is one.

| Name | What it gives you | Since |
|---|---|---|
| [`facial-hair`](mod-builds.md) | The head models with every mustache and beard style. | 0.3.0 |

## Ways to install a mod from the library

You don't name these: the library sees from your files which one your mod needs.

| Name | What it gives you | Since |
|---|---|---|
| [`install-1`](installer.md#mods) | One archive, or a hosted mod of scripts, `mod.json`, page and pictures. | 0.3.0 |
| [`install-2`](installer.md#mods) | A hosted mod with `.wasm` files, texts or a tutorial's pictures too. | Not released yet |
| [`install-3`](installer.md#mods) | A hosted mod whose game files are in a zip on its author's page. | Not released yet |
| [`install-4`](installer.md#mods) | A hosted mod with its own patches, data tables and artwork, without a zip. | Not released yet |
