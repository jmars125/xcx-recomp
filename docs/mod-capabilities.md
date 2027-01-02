# Capabilities: what a mod can count on

A mod author writes down what their mod needs, never which release: `"requires": ["mod-rules"]`. This page is for whoever
changes XCX Recomp: when a change needs a name, and how a name is added, deprecated and removed.

Every name is in [`tools/data/mod-capabilities.json`](../tools/data/mod-capabilities.json), with the first release that
has it. Tests hold the list to what the game really has, and the mod library and the docs for authors go by it:

| Who | What it does with a name |
|---|---|
| The game | leaves out a mod that requires a name it doesn't have ([mod-state.md](mod-state.md#mods-that-need-a-capability)) |
| The [mod library](https://github.com/jmars125/xcx-recomp-mods) | takes a new mod that needs a name no release has yet, and holds it back until one does. An update of a listed mod waits as an open pull request. |
| Authors | look the name up in the [table](mod-capability-list.md), which is made from the list |

## Does my change need a name?

| Your change | What to do |
|---|---|
| A mod can do something new: a key in `mod.json`, an event, a call, a question the game asks | a new **capability** |
| A feature in the runtime that a mod turns on with `features` | a new **feature**, and a **capability** of the same name ([why](#a-feature-or-a-builder-has-two-entries)) |
| A builder a mod names with `build` | a new **build**, and a **capability** of the same name |
| The game can install another kind of library mod (`INSTALL_WAYS`) | a new **install** way |
| Something a mod could already do works differently, and mods made for the old way break | a new name for the new way, and [deprecate](#deprecate-a-name) the old one. An old name never changes its meaning. |
| It works better or faster, or a bug is gone, and every mod goes on as before | nothing |
| A small addition to something that is in no release yet | nothing: the name that is there covers it |

When you aren't sure, ask what an older game does with a mod that uses the new part. If the mod loads and something is
missing or wrong, it needs a name.

Things that come together and that no mod uses apart share one name. Names are short: a build holds at most 32 capabilities
(`CAPS_MAX` in `runtime/mod_state.c`), and each question the game asks mods takes two.

### A feature or a builder has two entries

Only `requires` keeps a mod off a game that is too old for it. A game ignores a feature it doesn't know, and the library's lists tell
it nothing about features and builders, so it would offer a mod it can't run. That is why every new feature and builder comes with a
capability of the same name, and its mods put that in `requires`, as `creator-hairstyles` does. The check of the list refuses one
without. Those of 0.3.0 stay as they are (`ALONE` in `tools/mod_capabilities.py`): every game that reads the library's newest list has them.

## Add a name

1. **Register it** in the code.
   - A capability every build has goes in `mod_capabilities_builtin` (`runtime/mod_state.c`). A question in
     `runtime/mod_rules.c` brings its two by itself.
   - A capability that depends on the game's version or on hooks goes in `runtime/boot.c` and `runtime/mod_whole.c` with its condition, and in
     `runtime/mod_check.c`, which checks files without a running game and so says `1` for what only needs the 2.0.0 game. Add it to the names
     in `mod_capability_state` (`runtime/mod_state.c`) when no setting turns it on: a player then reads that the mod needs a newer XCX Recomp. The
     test programs have `boot.c`'s names too, in `tests/mod_check_judge.c` and `test_the_folders_we_ship` of `tests/mod_state_test.py`.
   - A feature is there once the runtime asks for it (`mod_state_feature`, or a `ModSwitch`) and has its line in `runtime/mod_features.h`.
     Register a capability of the same name too.
   - A builder is a row in `runtime/mod_make.c` ([mod-builds.md](mod-builds.md#adding-a-builder)), and it needs its capability as well.
   - An install way is `INSTALL_WAYS` in `runtime/mod_library.c` and `installer/mods.py`.
2. **Add it to the list**, beside the others of its kind, with `"since": null`. A feature or builder gets two entries, its own and its capability:

   ```json
   {"name": "weather-events", "kind": "capability", "since": null, "what": "The event `weather.changed`.", "docs": "docs/mod-logic.md#events"},
   ```

   `what` is one line for authors: what their mod can do with it. Don't write the next release in `since`. Your change may miss it, and
   preparing a release [fills in the number](#at-a-release).
3. Run `python tools/mod_capabilities.py`. It checks the list and writes the table.
4. Add a capability to the `requires` of `tools/data/mod-check/cases/good-requires/mod/mod.json`, the example mod that needs
   them all.
5. On the page that `docs` names, say what it does and that a mod using it puts the name in `requires`.
6. If the files show that a mod uses it, let `--check-mod` say when the name is missing from `requires`, as for `mod-choices` in
   `runtime/mod_catalog_notes.c`. An author who forgets it gets a mod that older games load and that then doesn't work.

| Key | What it holds |
|---|---|
| `name`, `kind` | the name, and `capability`, `feature`, `build` or `install`. A name is there once for its kind. |
| `since` | the first full release that has it; `null` while none does. A candidate doesn't count. |
| `what`, `docs` | one line for authors, and the page that explains it |
| `deprecated` | `in`: the release that first says so (`null` until there is one). `gone`: the earliest release without it. `use`: the names that take its place. `guide`: the page that says how to change a mod. |
| `removed` | the release that took it out (`null` until there is one). The key being there is what makes a name a removed one. |
| `urgent` | why it was removed without notice |

## Deprecate a name

A deprecated name works as before. Authors are told that it will go, what to use and how to change their mod.
A feature or builder and the capability of its name go through this together.

1. **The replacement comes first**, in the same release or an earlier one. Without one there is nothing to move to.
2. **Write a guide** for authors, a page in `docs/mods/`: the mod before, the same mod after, and what is different for
   players. Add it to `PUBLIC_FILES` in `tools/mod_support.py`, since Setup installs that folder's pages.
3. **Add it to the entry:**

   ```json
   "deprecated": {"in": null, "gone": "0.9.0", "use": ["weather-events"], "guide": "docs/mods/moving-to-weather-events.md"}
   ```

   Leave `in` at `null`, also for a name that has been out for long: the next release fills it in, and the notice counts from
   there. `gone` is a promise to authors, not a plan: the name stays at least until that release. Count it from the next
   minor, also when the deprecation is to go out in a patch. Once a release has said it, `gone` can move to a later release,
   never to an earlier one. If the replacement is deprecated in its turn, add the newer one to `use` here too.
4. Run `python tools/mod_capabilities.py`, and move our own mods in `tools/data/builtin-mods/` and `examples/mods/` to the
   replacement.
5. **Once it is merged, tell the authors** with an issue in the mod library that names each mod using it, tags its author and
   links the guide.

**How much notice:** at least one minor. A name that 0.8.0 is the first to call deprecated can be gone in 0.9.0 at the
earliest. Give more when many mods use it or the change is a lot of work.

## Remove a name

1. Check that `gone` has come: the next minor is the release under "Works until" in the [table](mod-capability-list.md), or a later one. Merge
   the removal once the branch of the minor before that one is cut, or that minor goes out with it and `--release` refuses. Nothing has
   to go on its date.
2. Look at which mods in the library still use it. If an author doesn't answer, anyone may send the fix, where the mod's
   license allows it.
3. Take the code out, and the name out of every place of [Add a name](#add-a-name): the other registrations, the example mod and the
   test programs, and for a builder `tools/data/mod-check/mod-rules.json`.
4. Add `"removed": null` to the entry and leave the rest. Run `python tools/mod_capabilities.py`.

The entry stays in the list for good, so that the docs can say what happened to the name, and nobody uses it again with
another meaning. Only a minor removes a name, never a patch. Install ways aren't removed: the library's lists count on them.

A mod that still requires the name is then left out, as with any name the game doesn't have. Its settings and what it kept in saves
stay where they are, and a version of the mod that is moved to the replacement finds them again.

### When it can't wait

Something that damages saves or is a security hole goes at once, in a patch too, without having been deprecated:

```json
"removed": null, "urgent": "It could write past the end of a save."
```

`urgent` is the reason, in a sentence that authors read in the table. Nothing else is a reason to skip the notice.

If a deprecated name had this one in its `use`, give that one another replacement, or take its `deprecated` out again when there is none.

## At a release

`python tools/gather_changelog.py --release <version>` puts the version wherever the list has `null`, writes the table again and prints
what is new, deprecated and removed. A candidate fills in nothing, but the list is checked as for the release it leads to. When something
doesn't hold, such as a `gone` that leaves too little notice, it says so and changes no file. The promises of earlier releases are read
from their tags, so run it in a clone that has them: it prints which releases it compared with.

Merging the release branch back brings the numbers to `master`. Names that `master` got in the meantime stay `null`. If the
table conflicts, resolve the list and run `python tools/mod_capabilities.py`. When a patch and a minor each filled in their own number, the
earlier one is right.

A patch does the same for a name that was copied into it.

## Why it is built this way

- **Names, not versions.** An author can't know which release will have what is on `master` today, and a guess is wrong as soon as a release moves.
  With a name there is nothing to guess: the release that first has it makes the mod appear.
- **No names for plans.** The list has what is merged. A plan can change or be dropped, and a mod made for it would wait forever.
- **`null` instead of the next number**, for the same reason. The release knows its own number.
- **A change that breaks mods is a new name.** A level or version of a name would have to be compared by every reader, and by
  games that are already out. They only know whether they have a name.
- **Notice counts from a release**, since that is what authors and players have. A deprecation shows in the table on `master` at once, but
  that alone is no notice.

## What is checked

| What | Where |
|---|---|
| The list has each capability, feature and builder the game has, and no others: compared with what the compiled code has | `tests/mod_check_test.py` |
| `boot.c`, `mod_check.c` and `mod_whole.c` register the same, and the example mod needs them all | `tests/mod_rules_table_test.py` |
| `runtime/mod_features.h` has each feature the code asks for, read from its calls. The test fails on a call it can't read. | `tests/mod_features_test.py` |
| The list has the install ways of the code | `tests/mod_capabilities_test.py` |
| A deprecated name has a replacement and a guide, and a removed one had its notice or a reason | `tools/mod_capabilities.py`, run by the same test |
| Nothing that a release has is lost or comes back, and no promise gets shorter | the same with `--check`, in the `changes` job of the PR checks, which has the tags |
| No `null` in a release | `tools/gather_changelog.py --release` |
