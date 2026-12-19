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

The other players' characters are stepped on the same condition. In a mission the controller's own pass updates every
object and the characters tied to them (the controller's byte +0x10e9, the interface's +0x21); stepping them here as
well would drive each one twice. Outside a mission the two bytes stay 0, so in a co-op session the step runs every
update.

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

## The owner's companions

Step 7 of jmars125/xcx-recomp#396: the AI companions belong to the owner, the creator's game, and the others show them.
The owner sends a companion as the game sends a player, with a network object of the same type, which names the
companion's party entry in the owner's game (1 to 3) where a player's names 0. On a game that is not the owner's, an
object from the owner that names entry 1 to 3 is that companion's; one that names 0 is the owner's player. An object
from another station that names an entry is no one's: only the owner has companions.

A companion goes through the same steps as another player, in the entry it has in the owner's game, so that what names a
companion by its entry means the same one on every game. When another player holds that entry here, it takes the
highest free one. With two players this game shows `this game's player, companion, companion, the owner`; with three,
where the owner holds an entry for the second joiner and shows one companion, `this game's player, companion, the other
joiner, the owner`. This game's own story members leave for the session and come back after it, as for a player, and
stay in its save.

When the owner's station leaves, its player and its companions go together.

**On the owner's game.** A party entry shows its companion while an AI member stands in it (its record's mode says a
follower, not this game's player or another game's) and no other player holds it. Once this game's player has its
object, the game's own function makes the companion's object (main+0x446720) with the descriptor a mission gives for a
member of its party, whose party entry is the companion's. The object is given the member's data with the game's setter
(main+0x449710), as the owner's refresh (main+0x462c80) gives the player's. That setter raises the data's version, which
makes the receivers build the character again, unless the object's byte "no data yet" (+0x56a) is set; making the object
used that byte up for the player's data, which it copies, so it is set again for this first call and the companion is
built once. The object is then tied to the companion's character as the player's is, and updated with it.

When another member comes into the entry (Active Members), its data differ from the ones the object was given, and the
setter is called again: the receivers build the new member once. A change of scene leaves the entry empty for a while
and keeps the object; the new character is tied to it. When the member leaves the party, or a player takes the entry,
the object goes (main+0x43e380, main+0xbae8b0). On the other games the session then lets go of it; the companion that
held it leaves, and the game's own member comes back into the entry.

**Active Members.** The main menu greys the row while one of the party's members is not free: before it lets the player
open the screen, a function (main+0xf17b8) asks it of each entry's character (main+0x1f8254, from four calls, one for
each entry). A character that another game drives is never free here, because its state is that game's; in a mission,
where such characters stand, the main menu is not there. So the owner, who decides the party, could not change it while
anyone was connected. On the owner's game the question about an entry that another game's player holds is answered
"free" (hook at main+0x1f8254, by the caller's return address); every other entry and caller gets the game's own answer,
and on the other games the row stays grey, as their party is the owner's.
On the owner the screen shows the other player in its entry as a player character (in the run "Cross", Drifter, with the
other player's face), and lets the owner pick it and put a reserve member there. The game then writes that member into
the save's party list and builds the party again. At the next update the entry is held again: the member who is away
goes back into the list, and the other player is built again in the entry, so the entry and the body agree, on the owner
and on the other player's game. The pick does not stay: when the player leaves, the member who was away comes back, not
the one picked (an in-game run, `am9`, with the party list read at each change).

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

Fights and Skells come with later pieces; travelling with the owner, its fast travels and its game over are in
[world.md](world.md). A player who rides a Skell is not shown riding. A player's weapon files that the receiving game
has never loaded are not loaded ahead: the game does that when it loads a mission.

## What is tested

`tests/coop_game_test.py`, with stand-ins for the game's functions: three other players beside two story members and an
empty entry, who stands in which entry, the save's party list when the game overwrites it and when it saves right after,
one player leaving while the others stay, the records and the heading of a member that returns, a character the game
asked for by itself, other gear on either side, a change of scene, the records that stay here, an end outside the world
and one at the title, and that nothing stays allocated. On a joiner: the owner's two companions in their own entries
beside the owner's player, a companion seen before its player, another joiner's object that names an entry, the save's
party list, this game's members back after the end; with three players, the companion beside the other joiner, and the
owner leaving with its companion, and one companion that the owner stops showing. On the owner: no companion in an
entry a player holds, Active Members free on the owner only and only for an entry another game holds, a member that
comes back when a player leaves shown as a companion, the first data without a new
version, the objects updated each frame, another member in an entry, a change of scene, a member that leaves the party,
and the end.

It does not show that the game builds and moves the characters. That needs two copies of the game.
