# Simulated online: design overview

How simulated online ([README.md](README.md)) hooks the game and who answers each Online option. Every patch site:
[hooks.md](hooks.md). Saves: [saves.md](saves.md). The co-op seam: [coop.md](coop.md).

## The idea in one paragraph

The game's online layer is an online manager that sits above Nintendo's online library and answers the game's
questions: am I logged in, am I in a squad, how long does the squad last. Simulated online answers those questions
from the host and leaves the library asleep. Every screen the player sees stays the game's own. Nothing is sent
anywhere; sockets, name lookups and TLS still fail on the host as before.

## How it hooks the game

- **Three patch sets.** The hooks are code patches in `recomp/patches-upd.txt`: the set `sim_online`, which the
  runtime switches on at start and on each change of the Online mode; `online_prompt`, the load's online prompt (on
  in every mode); and `coop_card`, the squad screen's first card (on in every mode). Each redirected function begins with a jump through a slot on the patch page; at
  boot the slot gets the address of a host function (`hostfn_register`), which does the work and returns to the
  game's caller.
  The online manager's "logged in" and Quick Assignment's request are the two answers this part gives; the sessions
  and the other squad cards get stand-ins or the game's offline answers (see [hooks.md](hooks.md)).
- **Hook order with other hooks.** Our two sites in functions the native UI hook catalog of jmars125/xcx-recomp#419-#422
  hooks sit inside them (one at the function's call to the manager, one after its frame push), so a checked entry hook
  at the function start runs first. `tests/sim_online_hooks_test.py` checks that our sites and the catalog never
  overlap.
- **Our wording.** `runtime/sim_text.c` makes, at every start, a copy of the game's text file in which a few lines of
  the online tutorials, squad screen messages and Quick Assignment's description, and the load's online prompt's rows,
  are our own sentences (keyed by table and row id), in all nine of the game's languages (the prompt in English). Nothing
  of the game's text is shipped. A line stays the game's, or changes to its hybrid wording, when an add-on serves an
  option it speaks for ([coop.md](coop.md#wording)).

## Who owns each Online option

The Online mode row (`online_mode`) fills an owner table at start and again when the row changes in the run
(`runtime/online_route.c`, `online_route_apply`; `sim_online_apply` in `runtime/sim_online.c`): each
Online option (connect, quick join, friends, create, passcode, members, social, feed, tasks, Nemesis, scout) belongs to
the game, to simulated online, or to an external add-on such as a co-op mod. A host function that answers an option
starts with `sim_owns(option)`; an option that isn't ours gets the game's offline answer (a failed request, a "no"), so
an add-on hooking the screens above can take it. Three sites serve no single option and apply whoever holds the squad
([coop.md](coop.md#the-routing-table)). Without an add-on, Co-op and Hybrid fall back to Simulated with a log line.
`online_session()` is the one answer to "is the player in a squad, and whose" (a simulated squad first). The table and
the registration call are in [coop.md](coop.md).

Simulated online serves Connect to Server, Quick Assignment and the squad's members (the Player List). The rest stay
the game's unless an add-on registers them. Later parts add options to the list of those simulated online serves.

## Cost and limits

- **Off (default):** the `sim_online` set is not applied, so the game's online code runs as shipped. The
  `online_prompt` and `coop_card` sets are on (the second stores the game's own first card, one host call per squad
  screen), and one text copy is made under `<profile>\sim-online\<language>\` with every line in (ours stay pointed at
  the game's strings), for the prompt's rows and so a later switch can show our wording. The host functions are
  registered at start either way. The poll on each controller read compares the settings version and checks the text
  copy's state, a few loads.
- **Simulated:** at start, one copy of the text file of the game's language with our lines in (every Online mode's, so
  a change in the run only points a row's cell at another string, four bytes a row in the game's copy): a read of the
  player's copy (the game's or a text mod's), one write of the same size; the log line `sim online: text: ...` gives
  its time. In play the hooked functions answer from memory, and the poll on each controller read is a few loads;
  together well under a microsecond a frame. The game's tables for the squad's builds and looks are read once, on the
  first frame in the world (the `sim build:` log line gives the time), and while in a squad its records are rebuilt
  every five seconds. The online page's state machine runs instead of waiting for a server, as it does on a console
  online.
- **Text mods:** our rows are written over the copy the game would have read, a text mod's included, so a mod's
  own wording of those rows gives way to ours while simulated online is on. Every other row stays the mod's.
- **Languages:** the game opens one text file, `bdat/<folder>/common_ms.bdat`, for the language it runs in, and that
  file gets our sentences: each line has its own text in all nine languages (`us`, `jp`, `fr`, `ge`, `it`, `sp`, `kr`,
  `cn`, `tw`), written around the game's own terms in that language. A line without a text in a language keeps the
  game's line there, never the English one. Dutch and Portuguese read the game's Spanish file, so they see the
  Spanish lines. The load's online prompt is English only: in another language the box stays the game's.
- **The squad:** the pool is made once per profile (`roster.txt`); the squad's members are drawn again every quarter
  hour, and the Player List's records are filled from them every five seconds, from the controller-read hook
  (`runtime/ov_input.c` `npad_states`).
- **Not yet:** Play with Friends and the private squads give the game's offline answers.

## Files

| File | Role |
|---|---|
| `runtime/sim_online.c` | host functions at the online manager, the session, the game's "connected" answers |
| `runtime/online_route.c` | the owner table and the co-op add-on's registration (`online_addon_register`) |
| `runtime/sim_text.c` | our wording in the game's text |
| `runtime/sim_roster.c` | the BLADE pool, their levels over real days, the squad over the day |
| `runtime/sim_looks.c` | each BLADE's look, from the character creator's lists |
| `runtime/sim_build.c` | each BLADE's class, gear, arts, skills, soul voices and profile line |
| `runtime/sim_tables.c` | cells of the game's data tables, through the game's own reader |
| `runtime/host.h` | the `OPT_*`, `OWN_*` and `SESSION_*` enums, the `OnlineAddon` struct |
| `runtime/romfs_mods.c` | serves our copy of the text file in place of the game's |
