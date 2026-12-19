# The players of a co-op room in each other's world

The second piece of step 4b of jmars125/xcx-recomp#396, on top of the play session of [provider.md](provider.md). Each
member's character stands and walks in the other members' worlds. The game replicates, builds, moves and animates it
with the code it has for online missions; `runtime/coop_players.c` does what a mission's setup would have done.

## This game's player

Once the session is up and the player stands in the open world, the game's own function makes the player's network
object (main+0x446720). The object is tied to the character in party entry 0: the character gets the network part that
characters have in a mission (main+0x1fe93c, 0x1ed56c, 0x1feadc) and a weak reference to the object. From then on the
character's update tells the object what it does.

In a mission the online controller updates the objects. In the open world that pass is off, so the object's update
(main+0x43e140) is called here, once per controller update. One word is written after it: the last state that the
object posted an event for. Only a mission posts those events, and while the word differs from the state, the game
sends the whole object each time.

After a change of scene the player has another character. The same object is tied to the new one, and the others get
the whole object once more.

A change of gear, fashion gear too, also makes the game build the character again (main+0x12bae0, where a hook takes
note of it). In a mission the game then gives the object the player's data from the save (main+0x462c80); outside of one
it leaves that out, so the same is done here, with the game's functions (main+0xd5dc, 0x34a700, 0x449710), once the new
character is there. Nothing is sent after a mere change of scene, when the looks are the same.

## Another player

| Step | What happens |
|---|---|
| its station enters the session | a party entry is chosen: the highest one that is empty, else the highest one with a story member; never entry 0 |
| a story member stands there | its record is kept, and the game's own removal takes the character out (main+0x1ef7e0) |
| the entry is empty | the game is asked for the character with its own command (main+0x445f80) |
| its station leaves, or the room ends | the character is removed, the record is written back through the game's setters, and the game places the story member as it does after a fall (main+0x12be18) |

Each player is in entry 0 of its own game, and its object says so. The object is told the entry it has here
(main+0x43e4c0) before the game builds anything from it, and again after each read (hook at main+0x43ebbc). While the
entry is not ready, the game's step after a read is left out; that step compares two counters in the object, so the
next read does it.

The game also asks for the character by itself when the looks that came with a read are new. One request is enough: two
would build the character twice at once, and the second build can find the first one's files being released. So ours is
left out when the game has asked.

When a player who is already there changes gear, the game takes the character out and builds it again from the new data
by itself; the party entry stays as it is meanwhile. If this game is in a change of scene just then, its step after the
read is left out, because the character the game has put into the entry for its own party would stay behind. The
player is then built from the object as it is afterwards.

When a station leaves, the game itself removes the character and the Skell in the party entry with the number of that
station's player (main+0x44661c). In a mission that entry is the player's; here it is usually a story member's, so that
lookup finds nobody while our session runs (calls at main+0x44663c and 0x446664), and the rest of the step stays.

The entries in use are held through `party_slot_hold` ([coop.md](coop.md)).

## What stays the player's own

- **The save.** A story member that is away stays in the save's party list. When the Active Members screen closes, the
  game writes that list from who stands in the party; an entry that another player holds gets its member back in the
  list at the next update. A save may be written before that update comes, in the same frame even, so the function that
  writes one (main+0xffa4, for a manual save and for the autosave) puts the list right first.
- **The story.** Records of category 1 are an online mission's shared state: flags, the clock, the weather, progress.
  They are not queued for the other games while a session runs (hook at main+0x4568d0).
- **The title.** When the player goes back to the title, the party that the entries were taken from is gone. Nothing is
  put back then, because the next party may come from another save.

If an entry cannot be given back within ten seconds, for example because the player is not in the open world, the
member's record is put back without its character. The game shows the member when it next builds its party.

## Not in this piece

Fights, Skells, the other members' story companions, and fast travel or a game over as shared events come with later
pieces. A player who rides a Skell is not shown riding. A player's weapon files that the receiving game has never
loaded are not loaded ahead: the game does that when it loads a mission.

## What is tested

`tests/coop_game_test.py`, with stand-ins for the game's functions: three other players beside two story members and an
empty entry, who stands in which entry, the save's party list when the game overwrites it and when it saves right after,
one player leaving while the others stay, the records and the heading of a member that returns, a character the game
asked for by itself, other gear on either side, a change of scene, the records that stay here, an end outside the world
and one at the title, and that nothing stays allocated.

It does not show that the game builds and moves the characters. That needs two copies of the game.
