# Battle music

Xenoblade X switches to a battle track for every fight, even a few seconds against a small animal, and the field's
music starts again afterwards. **Battle music** lets the field's music play on through ordinary fights and keeps the
battle themes for the fights that earn them. **Overdrive music** lets the fight's music play on through Overdrive
instead of the Overdrive theme. Both are rows on the F1 menu's Sound tab and keys in the `[audio]` section of `xcx.ini`.
They need game version 2.0.0: on another version the rows stay in the menu, grayed out with "Needs game version
2.0.0.".

| Row | Key | Values | Default |
|---|---|---|---|
| Battle music | `battle_music` | `original`, `big_fights` (*Big fights only*) | `original` (*Original*) |
| Overdrive music | `overdrive_music` | `original`, `battle_track` (*Keep battle track*) | `original` (*Original*) |
| Tyrant Music | `tyrant_music` | `original`, `black_tar` (*Black Tar*) | `original` (*Original*) |

![The Battle music row in the F1 menu's Sound tab.](images/battle-music-row.webp)
*Battle music row*

An unknown word means Original. A change takes effect the next time the music changes layers: when a fight starts,
when its rank rises, when its fight-start track times out (28 seconds in), or when an event's music comes and goes. So a
change in the first 28 seconds of an ordinary fight takes effect in that fight (to *Big fights only*, the field's music
comes back then); a later change waits for the next fight. Nothing is saved and no game file changes.

## What counts as a big fight

With *Big fights only*, a fight keeps the field's music only while all of these hold:

- the game ranks the fight as ordinary (the rank the battle music is chosen by: ordinary, Tyrant, boss, special);
- no track of the fight's own is set (a place or a script can set one);
- the enemy's battle track is one of the game's two common battle themes (the ones most ordinary enemies use);
- no scripted battle is running (the barrier a story or mission fight raises around the player).

So Tyrants, bosses, enemies with a theme of their own and story or mission fights play their music as before. In an
ordinary fight the whole battle layer is held back, so the fight-start track the game picks for a fight's first 28
seconds is held back as well. When a Tyrant joins an ordinary fight, the game raises the fight's rank and its theme
starts at that moment, as it would after any other battle track. When the fight ends, the field's music goes on from
where it was.

## Overdrive music

![The Overdrive music row in the F1 menu's Sound tab, at Keep battle track.](images/battle-music-overdrive-row.webp)
*Overdrive music row*

At *Original*, starting an Overdrive brings in the Overdrive theme for as long as that Overdrive lasts, with the fight's
music turned down under it, as in the game. At *Keep battle track* the theme never starts and the fight's own track
plays on at full volume: the battle theme in an ordinary fight, a Tyrant's or a boss's theme in theirs, a story fight's
track in a story fight. This holds for every Overdrive, Cross's and a party member's alike. An unknown word means
Original. A change takes effect with the next Overdrive: an Overdrive whose theme is already playing keeps it.

With Battle music at *Big fights only*, an ordinary fight keeps the field's music, and the game never plays the
Overdrive theme while the field's music plays, so Overdrive in such a fight keeps the field's music at either Overdrive
setting. If a Tyrant joins the fight while an Overdrive still runs, the Tyrant's theme starts and, at *Original*, the
Overdrive theme comes in with it for the rest of that Overdrive. In a big fight the two rows together keep the big
fight's theme through Overdrive.

The idea came from @ulvvi (Discussion #690), who also found where the game starts the Overdrive theme.

## Tyrant music

At *Original*, fighting a Tyrant plays the Tyrant theme, as in the game. At *Black Tar*, a Tyrant fight without a
scripted track of its own plays *Black Tar* instead, picking the on-foot or Skell version to match whether the
controlled character is in a Skell when the track starts. Bosses, story fights, and fights with a track of their own
keep theirs. The fight's rank stays a Tyrant, so nothing else about how the game treats the battle changes. An unknown
word means Original. A change takes effect with the next Tyrant fight (or when a Tyrant joins a fight): a Tyrant fight
whose theme is already playing keeps it.

With Battle music at *Big fights only*, a Tyrant still counts as a big fight and activates the battle layer, so at
*Black Tar* an ordinary fight keeps the field's music and a Tyrant fight plays *Black Tar* when it starts or when a
Tyrant joins. With Overdrive music at *Keep battle track* as well, *Black Tar* plays on through Overdrive during the
Tyrant fight. Boarding or leaving a Skell in the middle of a Tyrant fight leaves the track that is already playing as
it is.

## How it works

The game's music manager has four layers (field, battle, events, and result and other special screens) and plays
the highest active one. The battle director activates the battle layer when a fight starts and again whenever the
fight's rank goes up. A hook on the function that picks the layer to play takes the battle layer's active flag off
while the fight is ordinary in the sense above; everything else is the game's own, including the rank going up.

The fight's rank, its own-track flag and the file name of the enemy's track are read from the battle director. A
scripted battle is a map object (the battle lock) that a script or a mission switches on and off. Two more hooks, on the
functions that switch one on and off, keep a count of the locks that are on; locks without an id are barriers that an
area raises when it loads, which no fight belongs to, and are not counted. The game keeps a count of its own, but only
the script commands change it, and a lock can end without them, so it isn't used. Every end, the lock object's own
teardown included, goes through the hooked function; as a safeguard the count also goes back to 0 at the title screen,
where no fight runs.

Overdrive's theme is not a layer of its own. When an Overdrive starts, the battle director sets a pending flag and stores 
who initiated it. On its next update, it checks that pending flag, ensures the battle layer is currently playing, and loads 
the initiator before calling a function that checks the character's remaining Overdrive time and starts the theme on a third 
player of the music manager. While that Overdrive lasts, the third player turns the other two (the battle track) down, and 
over its last five seconds brings them back up. After the call returns, the director clears the pending flag back to 0. 
A request made while another layer is active waits for the battle layer and is dropped at the fight's end, and a request whose 
Overdrive has already expired before the third player starts plays nothing. At *Keep battle track*, an entry hook on that 
function returns early before it can reach the third player, leaving the battle layer and its track untouched. Nothing else 
calls this path, and no pending request is left behind because the director still clears the flag right after the call returns.

Tyrant fights play *Uncontrollable* on the battle layer (Layer 1). The battle director selects
the track during combat initialization or rank escalation (`main+0xe10fc`–`0xe11c4`), populating `DIR_TRACK` (`+0x2e8`)
from the battle music table (BDAT table 199). 

Because Ground and Skell battle music share a single track bank in `sound/Music.pck`, the engine determines whether the
party leader is mounted (`main+0x175504`) and assigns either the on-foot (`BgmID`, e.g. `x45_00`) or Skell 
(`BgmID2`, e.g. `x07_01`) battle theme accordingly. an entry hook intercepts the pending track update and
changes the music used. 


The hooks are at `recomp/battle_music.py` (sites checked against the 2.0.0 build's instructions; another build gets
none) and the code is `runtime/battle_music.c`.

## Cost

- The layer hook runs when the music changes layers, not every frame. At Original it reads one flag of ours and
  returns; at *Big fights only* it reads a few words of the battle director and compares the enemy's track name with up to
  four short names.
- The battle lock hooks run when a lock switches on or off, at every setting (so a change during a scripted fight is
  right too); they read two fields of the lock and change a counter of ours.
- The Overdrive hook runs once when an Overdrive starts in a fight with battle music; it reads one flag of ours.
- Every frame, one compare of the settings' version number and one read of whether the game is at the title.
- The Tyrant hook runs once per frame on the battle director's update (`main+0xddc80`). At *Original* it reads one flag
  of ours and returns; at *Black Tar* it reads the director's flags and returns unless a track pick is pending, and only
  when a Tyrant track is picked does it read the fight's rank (and the party's Skell state) and copy a 7-byte track
  name into the director.

Nothing in game memory is written at Original.

## Limits

- An ordinary enemy far above the party's level is still an ordinary fight.
- Skell fights follow the same rule; they have no handling of their own. Overdrive follows the fight's music, and the
  Overdrive music row decides only whether its theme comes in.
- A fight whose enemy uses a battle theme other than the two common ones always plays it, even when the fight is small.
- Since the Tyrant hook only replaces the track that is played, pairing it with big fights only will not make the field theme
  keep playing.
