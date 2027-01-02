# Mods that decide

Some choices the game makes can be a mod's: today what a squad member, or the character the player controls, does next in a fight. The game asks a question, a module answers from what
it is told, and the game carries the answer out by its own rules. Anything the mod leaves open stays the game's.

```json
{"id": "my-mod", "decide": "decide.wasm", "requires": ["mod-choices"]}
```

[examples/mods/heal-first](../examples/mods/heal-first) is a whole one: a member with a healing art that is ready uses it when somebody in the party is under half their HP.
[examples/mods/focus-fire](../examples/mods/focus-fire) leaves the arts to the game and only says whom to fight: the player's foe, at the part nearest to breaking.
[examples/mods/auto-battle](../examples/mods/auto-battle) fights for the player while they want it to.

## A question

The module exports a function for each kind of question it answers, and nothing calls it but the game. It is built like any other
([wasm-mods.md](wasm-mods.md#a-module)).

```c
#include "mod_api.h"
#include "squad_choice.h"

void MOD_EXPORT(choose_squad)(void) {
    static SquadFight fight;
    static SquadSelf self;
    static SquadAnswer answer;
    ask_block(0, &fight, sizeof fight), ask_block(1, &self, sizeof self);
    // ... fill answer ...
    answer_block(&answer, sizeof answer);
}
```

| Call | Does |
|---|---|
| `ask_key()` | which one of its kind the question is about |
| `ask_block(which, to, len)` | copies a block of the question into the module's memory and gives its size, 0 when there is none |
| `answer_block(from, len)` | the answer; the last one counts, and what it leaves off at its end is 0. 0: empty or longer than the game takes, and not taken |
| `pass()` | no answer. The same as returning without one |

- **Nothing is kept.** The module's memory is as in its file in every question: a global set in one is not set in the next, and `init` is the script's,
  so a table has to be there from the start (`static const`). What a choice needs to know from before is in the question. All of that memory is put back after each question, so keep it small.
- **One other call:** `shared`, for what another part of the mod gave it with `share` ([wasm-mods.md](wasm-mods.md#keeping-numbers-and-sharing-bytes)), such as what the player switched on.
  Any other, the log's, the settings' and the store's too, stops it.
- **Several mods.** They are asked in the order of the **Load order** tab, and the first that does not pass has decided. `SquadSelf.recent` shows a mod its own orders only.
- **Co-op.** Nobody is asked for another player's character, or for the companions of the room's owner in a game that joined it: those are chosen for in their own game. Say `"coop": "shared"`
  in `mod.json` when your mod changes how the squad fights, so the mod catalog compares it between the players.
- **Limits.** 10,000 steps a question, 40,000 for all questions of a kind in one frame (past them the question is left out, and what was decided before stays), 256 KB of memory
  that can't grow, 16 mods that decide. Putting the memory back counts for the frame too: a step for every 64 bytes, so many large
  modules in line can use a frame up before the last of them is asked.
- **A module that breaks** a limit, traps or makes a call it may not is stopped until a save loads, and the game's own choice is back. The mod's page in
  the Mod Catalog says so, and the log has the reason. Its script and box go on.

It runs in the middle of the game's frame, on the game's thread, so an answer is there at once.

## `choose_squad`

Asked for each squad member on foot who fights, about six times a second, and before the game's own AI uses its first art, revive or Overdrive in a fight.
A hired avatar is asked for too: their `row` is `SQUAD_HIRED` to `SQUAD_HIRED + 2`, as the game's tables have none for them, and the facts about a character (`fact(PC_LEVEL, row, 0)` and the like, which the script or a page asks, never a question) are 0 there. In co-op, who came with another player is in the fight as `SQUAD_OTHER`, which several members can be at once; those facts are 0 for them too. Tell who a member is by `row`, never by place: the places of `fact(PARTY, i, 0)` leave hired avatars out.
`tools/wasm_mod/squad_choice.h` has the blocks: 0 is the fight (`SquadFight`: the party and up to 16 foes), 1 the member asked (`SquadSelf`: their arts and what stands in each one's
way, their last orders and how those ended). The key is the member's place in the party, 1 to 3. The character the player controls is a question of its own, [`choose_player`](#choose_player).

The answer (`SquadAnswer`) is up to 40 orders, the most wanted first. The game goes down the list to the first it can carry out now.

| Order | Does |
|---|---|
| `ORDER_ART` | uses the first of the palette slots in `slots` whose art can go off now, walking in when none can and one lacks only reach |
| `ORDER_REVIVE` | helps up the downed ally the game picks for the member, for 3000 TP. `SquadSelf.revive` is -1 while there is none; with several down it may name another of them |
| `ORDER_OVERDRIVE` | enters Overdrive or renews a running one, for 3000 TP |
| `ORDER_HOLD` | keeps the member on `foe`, and the next order counts too. Of several, the first whose foe stands counts. With -1 it does nothing |
| `ORDER_STAND` | sends the member ahead of time to the side of the foe the arts in `slots` want, and the next order counts too |
| `ORDER_ATTACK` | auto-attacks only. It ends the list |
| `ORDER_GAME`, `ORDER_GAME_NO_TP` | the game's own AI chooses, the second without arts that cost TP. They end the list |

- **`tag`** is a number of the mod's own, 1 to 255. `SquadSelf.recent` tells under it what became of the last orders: used, thrown away, or walked in for. `hold_tag`, `walk_tag`
  and `steer_tag` name the orders a hold, a walk and a longer way in belong to now.
- **`foe`** is -1 for the member's own target, or the index of a foe. The member is then put on that foe and kept there for as long as an order for it comes
  back in each answer. An `ORDER_ART` does so only when one of its arts can be used there, waits for its side, or is walked in for, and
  an art's own foe goes before an `ORDER_HOLD` for another. While an art waits for its side at its own foe, an `ORDER_ATTACK` or `ORDER_GAME` below it counts there too. `ORDER_STAND` counts only while its foe is the target; `ORDER_REVIVE` and `ORDER_OVERDRIVE` don't look at `foe`. A foe that is down or gone passes the order over.
- **The player's battle commands go first.** "Concentrate fire!" has the target for as long as it stands. Any other new command ends a hold, and orders for a foe count again a second
  later: some commands, such as melee arts only, last for the whole fight.
- **An art's rules stay.** Its recharge, TP, range and the game's other rules count as they do for the player, so an order can't use an art that isn't ready.
- **An answer holds the game's own arts back** until the next question, also when none of its orders can be carried out and when `n` is 0: "do nothing for now". Pass
  to leave the choice to the game.
- **Nobody is asked while an art waits.** An order for an art goes into the game's queue; until the art starts, something takes its place or four seconds are over, the member gets no
  other order, and what the game's own AI asks for is left out. Only a revive or Overdrive that is the game's goes before it. A member who walks in for an art is asked on the way.
- **`part`** says where hits land while the order is carried out: `ORDER_PART_BODY`, `ORDER_PART_BREAK` for the part nearest to breaking (`SquadFoe.part`), or the game's choice. The
  answer's own `part` counts while no order is. In an `ORDER_HOLD` or `ORDER_STAND` it does nothing.
- **Revives and Overdrive** stay the game's too until the answer's `mine` claims them: `MINE_REVIVE` holds the game's own revives back, `MINE_OVERDRIVE` keeps the member from following
  the leader into Overdrive. The player's "Activate Overdrive!" always
  goes through. What stays the game's takes the place of an act that waits.
  `ORDER_GAME` and `ORDER_GAME_NO_TP` let the member revive whatever `mine` says.
- **An art out of reach** counts as one that can be carried out: when only the distance is in its way, the member walks in for it and the orders below wait, also an attack
  or an art that is ready where the member stands. When they get no nearer, the orders below have their turn for up to eight seconds before the next try. A mod that wants a
  member to stay put leaves such an art out of its answer: its `SquadSlot.objections` is 8, out of reach, and nothing else.
- **A walk** ends when an order above it can be carried out, when its own order is gone from the answer, or when it gets no nearer. The member is asked on the way. When the walk has begun and
  an order without an art takes its place, the game may still finish it and use the art.
- **What stays the game's:** where members walk otherwise, and everything outside a fight.
- **The `zero` fields** are for what comes later and must be 0. An order with something in one, or with a kind or `part` the game doesn't know, is passed over. An answer with something
  in its own, or with a `part` or `mine` the game doesn't know, counts as a pass, and the log says so once.

**Arts from behind a foe or from its side.** While [Party AI Positioning](squad-positioning.md) is on, the game walks the member there before such an art, and the orders below it
get their turn meanwhile. The art goes off from where the member stands when the foe faces them, the way is too long or it has waited for 5 seconds in all
since it was last used ([the limits](squad-positioning.md)). `SquadSlot.side` says which arts those are; with that mod off none is. `uses` in the answer names the
slots the mod uses for this member at all, so that one with both kinds waits near the line between the two sides. A mod that wants this names `positioning` in its `depends`.

## `choose_player`

The same question about the character the player controls, with the same blocks and the same answer; the key is 0. A module that exports it can fight for them, by the same orders as a
squad member, from when their weapon is drawn. One that is about the squad leaves it out, and nobody asks it. The player always goes first:

- **The left stick** takes the controls back until 0.4 s after it is let go. Orders for arts then start through the palette, as a press would; walks, sides, revives and Overdrive wait.
- **An art the player asks for** goes before any order. While the mod has the controls or another art runs, one that recharges for no more than 4 s waits its turn, 4 s at most. One out of reach is
  walked in for: 8 s at most, and no longer than 2 s without getting on; after the stick or a pick the time starts again. One that is short of TP or needs the other weapon is refused, as ever.
- **A foe the player picks** with L or R, in the fight or within 50 m, stays the target until it is out of the fight. Orders for another foe wait, and one that hadn't begun is taken back.
  No order goes out while the button is down alone, and for half a second after. The game takes no new target during an art or while a Soul Challenge is up, so a press then is kept and given when it can be, for 4 s at most, and new arts wait for it, the player's own too. Pressing another button with it drops it; opening Battle Commands drops it and an art that waits for it. When there is no other foe to pick, nothing changes, as ever.

The controls are given back in the same step when the mod passes, breaks or is turned off, the weapon is put away, the fight ends or they get into a Skell. When other mods' questions leave no steps to ask
this one, they are given back after about a second, until it is asked again. A mod should give the player a
switch for it, such as holding Minus ([`minus.held`](mod-logic.md#events)), and tell the question with `share`:
[examples/mods/auto-battle](../examples/mods/auto-battle) lets the game's own AI fight for them that way.

`XCX_SQUAD_PERF=2` with the [test hooks](testing.md) logs each new answer, what became of each order, each request of the game's own AI and what the questions cost.
