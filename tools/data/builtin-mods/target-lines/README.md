<!-- why -->
> Fights in this game get crowded fast... four party members, packs of enemies, and damage numbers covering the screen, with no real way to tell who is attacking whom. I loved how Final Fantasy XII just drew lines between fighters so you could actually read the room.
>
> I put together something simple that reads who's targeting what and draws an arc between them, with a thicker red one when something is coming right at you. It doesn't touch how the fight plays out at all, it just lets you see what's happening.
>
> — TechnoOerba

## How to read a fight

![Arcs between the party and the enemies they are fighting.](pictures/crowd.jpg)
<!-- side -->

#### Who attacks whom

Every fighter in the fight gets an arc to its target. Arcs rise over the fighters, so they never hide the characters they join.

Two fighters attacking each other get two arcs side by side.

![Your own arc ending on the part you are aiming at.](pictures/3.jpg)
<!-- side -->

#### Every aim, on the part

An arc to an enemy ends on the body part its fighter goes for (the head, a leg, here the posterior): yours right where the game's reticle is, your party's where their attacks aim.

Pick another part, or watch a teammate switch, and the end glides over to it.

![An enemy attacking you, drawn with a thicker red arc.](pictures/1.jpg)
<!-- side -->

#### Danger first

An enemy attacking *you* draws a thicker red arc, so the threat stands out even without its color.

![Arcs from the party up to a giant they are fighting.](pictures/giant.jpg)
<!-- side -->

#### Big targets

Against a giant, every arc runs up to the same target, so you can see at a glance who is on it.

## Which arcs

| Arcs shown | What you see |
|---|---|
| All | every fighter's arc, your party's included |
| Only enemies | every enemy's arc, none of your party's |
| Enemies on you | only the enemies attacking the character you control |

> [!TIP]
> In a boss fight, *Enemies on you* leaves one arc that tells you when the boss turns on you.

## When arcs show

- Only while you are in a fight, and only between fighters in it: an enemy that hasn't noticed you has no arc.
- With *All*, your own arc starts the moment you attack.
- Never in cutscenes or movies. The game's own HUD (names, damage numbers) stays on top.

## Good to know

- Arcs are not hidden by trees or hills in front of the fighters.
- A mod that replaces the game's final scene shader can stop the arcs from drawing.

## If you turn it off

<!-- turn-off -->
Your saves keep working.

<!-- columns: bad good -->
| Stops | Stays |
|---|---|
| The arcs | Your **Arcs shown** choice, for when it is back on |
| | The fight itself: the mod only draws |

## Questions

### Does it change the fight?

No. It only reads who targets whom and draws; nothing in the game is changed.

### Can I see arcs in a Skell?

Yes, on foot and in a Skell. A party member in a Skell has one arc, from the Skell.
