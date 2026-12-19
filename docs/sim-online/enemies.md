# The owner's enemies

In a co-op room the creator owns the world ([session.md](session.md), "the owner"), and that includes its enemies:
every game shows the owner's enemies, in the owner's places, moving as the owner's game moves them. This page is about
how they get to the other games. Hits, deaths and rewards across games are a later step. Code:
`runtime/coop_enemies.c`, called from `runtime/coop_game.c`.

## What the game does in a mission

An online mission's enemies are network objects of type 4 that belong to the host.

- **The spawn.** A placement's spawn, main+0x384c60(&level, bank, ordinal, enemy, &place, scale, network, flag, yaw),
  takes the network path when its argument `network` is set and a session is up (main+0x45e710). On the host the
  interface makes the object (main+0x443de8, with the map, the placement, the enemy, the place, the turn, the scale,
  the level and the body's generation), the body factory builds the body with a network part (main+0xfd4b4), and the
  body holds the object at +0x1c8. With `network` set and the controller's byte +0x10e8 clear it makes no enemy at all
  (main+0x384d78).
- **The update.** The online controller updates each object of the host's (main+0x43af2c), which sends what changed.
  It does that itself only in a mission (the controller's byte +0x10e9), as for the players' objects
  ([players.md](players.md)).
- **The copies.** The other games read the objects. The step after a read (main+0x43b77c, from main+0x3b00d8) leaves an
  enemy's object as it is; a mission's other games build a copy of each with the game's builder main+0x124360 from a
  short description (id, generation, enemy, scale, level), which enters the copy in the list of remote enemies. That
  list has 64 places and takes the next one from a free stack whose count it does not check (main+0x37dfec).

In the open world every placement calls the spawn with `network` 0 (main+0x384aa0 takes it from the placement's row),
so each game makes its own enemies, and two games roll the same placement differently: one placement gave three of one
enemy on one game and five of another on the other.

## What co-op does

The owner's enemies are the shared ones; a game that joined shows copies of them and none of its own.

- **On the owner's game.** While the session is up, a placement's spawn (the call from main+0x384bac) gets `network`
  set, unless the controller's byte +0x10e8 is clear, so the game makes the enemy the way a mission's host does. The
  enemies that stood before the session were spawned locally: the owner gives each its object afterwards, the one
  nearest its player first, one per update, with the same call the network spawn makes (main+0x443de8) and the network
  part the network spawn's body gets. That call needs the placement each body came from and its enemy and scale, which
  only the spawn knows, so from the start of the game, while the co-op add-on is on, the local spawns of placements
  are noted: the body factory (main+0xfcc90, called from main+0x384ea8) is told the enemy and the scale, the
  placement's set-up of the body (main+0x384f70, called from main+0x384bcc) the body and its placement. Each update the
  owner runs the objects' own update (main+0x43af2c). Like a player's object, the object posts an event when its state
  differs from the last one it posted, which only a mission's controller takes; that word (+0x1788) is written first,
  so no event is posted.
- **On a game that joined.** While the session is up its placements spawn nothing: a placement's spawning update
  (main+0x383e40, which main+0x382aa8 calls once the placement's spawn timer has run out) does not run. That update
  takes the next waiting spawn off the placement's list (+0x178, count +0x1cc) before it spawns, so a spawn answered
  with no enemy would lose it, and the placement would not make that enemy again after the session (seen in the game:
  the joiner's own enemies stayed away after it left). Held at the entry, as the update's own early returns hold it,
  the timer stays run out and the waiting spawns stay on the list. The enemies its own placements made before it joined go, once, with the game's own retirement request
  (main+0x1ef7e0). For each of the owner's enemies whose object it has read (the step after a read, main+0x43b77c) it
  builds a copy with the game's builder (main+0x124360), once the object holds the owner's values (its keys at +0x58
  and its HP at +0x260/+0x264 have arrived, and the object is not removed), and only while the list of remote enemies
  has a free place. The copy's handle is the last node of that list. At most four are built in one update.
- **When the owner removes an enemy**, the session removes its object on every game, and the copy goes with it: the
  game's own removal. A copy that goes while this game's player stays is not built again; one that went with a change
  of scene (a travel, a reset) is built again.
- **At the end.** On the owner's game each enemy keeps its body as a local one: its object is let go
  (main+0x43b0f0, main+0xbae8b0, while the session still holds it), its network part is removed (main+0x1ed5c4) and
  the body no longer holds it, as for a player ([players.md](players.md)). On a game that joined the copies are retired
  with the game's own request, and its placements' updates run again and spawn its own enemies.

### A fight before step 10

Hits, battle starts, deaths and rewards across games are step 10. Until then a fight is each game's own:

- **The owner's enemies on the owner** are its own bodies: the network spawn gives them an object, they are not copies.
  Its kill runs the game's death handler as offline, with experience and spoils through the answers of 4b
  ([provider.md](provider.md)); a tyrant it kills goes through the same handler (not shown). In the game (`fk1`) the
  owner fought one of its shared enemies beside the joiner, and the fight ran and ended as offline; its result window
  was not captured. 4b's runs showed a kill in a session paying 125 base experience and its spoils.
- **Quests, on every game, in any session.** The quest manager asks main+0xcff68 before it counts a kill and before its
  update looks at the running quests, and that answers 0 while the game's online session is ready, as in a mission. So
  while a room lasts no game counts a kill for a quest, and running quests are not checked or completed; after the end
  they are again. This is from the code and the two-player mod's readout (its V249: the manager's pass over the running
  quests never ran in a session); it is so since 4b. In the mod, answering "no session" to that one caller (return
  address main+0xcff80), and letting a copy's death make the game's own "enemy defeated" call (main+0xef690, skipped for
  a copy at main+0x1a424c), counted and completed an accepted kill mission on both games (automated runs); that comes
  with step 10.
- **A joiner and the owner's enemies.** A joiner can target a copy and fight it, but nothing it does reaches the owner's
  enemy before step 10. In the game (`fk2`) the joiner fought a copy for 85 s, its TP rising, while the copy's HP bar
  stayed full and the owner's game showed no fight. So a joiner gets no kill of the owner's enemies, no reward and no
  quest count for them, and no tyrant of the owner's is marked defeated in its save.
- **Joining during a fight.** The main menu, where the Online screen is, does not open in a battle (+ opens the battle's
  item list, `fk1`), and `coop_start` joins when a save loads, so a game joins out of battle and retires no enemy it is
  fighting. Not shown: an owner in a battle when a game joins.

### The game's own checks

| Check | Why it is here |
|---|---|
| a placement's update is held only when its caller is main+0x382aac, on a game that joined, while the session is up | the owner's placements and every game outside a session spawn as before |
| the spawn's caller is main+0x384bac and its `network` is 0 | only a placement's own spawn changes; a scripted one (the call from main+0x385358) is the story's, and step 9b |
| the controller's byte +0x10e8 is 1 before `network` is set | with it clear the game makes no enemy at all (main+0x384d78) |
| a body gets an object only while it stands, lives, has no object, no network part, is not remote and is not being removed | the network spawn makes the object for a body that has none |
| the object the call made is an enemy object, its generation is the body's, it is this game's, its enemy is the body's | the body holds only what the call made for it |
| a copy is built only while the list's free count is above 0 | the list takes the next place without a check (main+0x37dfec) |
| a copy is built only once its object holds the owner's values | the builder takes the enemy, scale and level from the object |

## What is tested

`tests/coop_game_check.c`, `enemies()`, with the game's calls answered by a stand-in:

- the owner: no change without a session; the nearer of two enemies first, with the call's arguments (map, placement,
  enemy, scale, level, generation, place); a body the spawn did not note gets no object; each object updated once a step
  with its state posted first; a placement's spawn gets `network`, another caller's does not, and none while the byte is
  clear; a network spawn's enemy is updated; a removed object is not; at the end the enemies keep their bodies and lose
  their objects and parts;
- a placement's update runs without a session and on the owner's game;
- a joining game: its own enemy goes; its placement's update is held, another caller's is not, and its spawn is not
  changed; after the end the update runs again; objects of the
  owner's are built once each after their values arrived, its own objects and another caller's reads are not; a copy
  that went is built again only in a new world; none while the list is full; a removed object is not built; at the end
  the copies are retired.

In the game (two games on one computer, 640x360, the owner from a save in Noctilum, the joiner from a save in New Los
Angeles, 2026-12-18): the owner gave objects to its 56 enemies; the joiner travelled to it and built 56 copies, and
every 10 s the same 35 to 47 of them had moved the same 670 to 950 m on both games; no id twice. The owner warped 650 m
away: it spawned 33 enemies the network way, the joiner built 33 copies, and both then showed the same 20. A second
joiner, after the first left, built all 56 again. A joiner from the owner's own save at the owner's place retired its
27 own enemies and built the owner's 58; the pictures show the same enemies in the same places on both games, with no
second set.

The ends, with the game running on (each game left the room as the details screen's Leave does, by a temporary plan
line): the joiner left first and retired its 57 copies; its placements then spawned 57 enemies of its own at once, and
its picture shows the same three enemies beside it as before it joined. The owner left later: its 55 to 57 enemies kept
their bodies, alive, with no object and no network part, and went on moving (38 to 47 of them each time); later both
games spawned the same new enemies as evening came, and the owner's daytime ones went, on both. Then the owner's player
targeted the nearest of them and fought it: the enemy took damage and hit back (pictures). Before the hold of the
placement's update, the joiner's own enemies did not come back after it left: only ten spawned in 85 s, all of them
the evening's new ones. With the final code (no plan line), the owner's game quit, which ended the room for the
joiner: it retired its 57 copies, and its picture 50 s later shows its own three enemies beside it again.

Not shown in the game: whether a copy plays its walking and other animations (its place follows the owner's; the
pictures did not show one up close), and more than 64 of the owner's enemies near a joining game.
