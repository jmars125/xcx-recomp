# Simulated online: settings

In the F1 menu, **Game** tab, **Online** group, and in `xcx.ini`, section `[game]`.

| Row | `xcx.ini` | Values | Default | Applies |
|---|---|---|---|---|
| Online mode | `online_mode` | `off`, `simulated`, `coop`, `hybrid` | `off` | at once; connected or in a squad, at the title screen |
| Squad activity | `sim_activity` | `quiet`, `steady`, `lively` | `steady` | within a few seconds |

![The Online mode row in the F1 menu's Game tab.](../images/sim-online-mode-row.webp)
*Online mode row*

## Online mode

- **Off** (default): online play as the game has it. Connect to Server says it can't connect and no simulated squad
  exists. The one file simulated online writes is the text copy for the load's online prompt (below).
- **Simulated:** Connect to Server works and Quick Assignment puts you in a squad simulated on this computer. The
  other squad options (Play with Friends, the private squads) give the game's offline answers until the parts that
  fill them are in.
- **Co-op** and **Hybrid** are for a co-op add-on that plays with real people ([coop.md](coop.md)). All four values
  are listed; without an add-on, Co-op and Hybrid show "Coming soon" under the value and run as Simulated. Hybrid keeps
  the Quick Assignment squad simulated while friends and private squads go to the add-on. With an add-on, both open Connect to
  Server before the story does.
- A change applies at once: the owner table, the patch set and our rows in the game's text follow it. While you are
  connected (by Connect to Server, or in a squad), or while a co-op add-on runs the mode (Co-op, Hybrid) in the
  world or since its connection began at the load, it waits for the title screen ("Applies at the title screen" under the row), so a squad is never half one
  mode and half the other. Once the game has used one of simulated online's stand-in sessions, a change to Off or
  Co-op applies at the next start ("Applies at the next start").

## The online prompt at a save's load

Once a save has online play unlocked (mid Chapter 3), the game asks at each load how to play, unless its own
Preferred Play Style setting (System > Settings > Online) says otherwise. In every Online mode, Off included, the
box offers **Simulated Online (Solo)**, **Co-op (Play with Friends)** and **Play in Offline Mode**. The choice sets the
Online mode row (and `xcx.ini`) and applies at once: Simulated Online connects into a simulated squad, Co-op hands the
connection to the co-op add-on, Offline loads offline. Without a co-op add-on, Co-op is grayed and the message says
why. The game's next question, whether to show the box at every load, keeps its meaning: Hide after an online choice
connects at every load in the mode the row holds. Hybrid is set in the F1 menu; the box offers it (third, before
Offline) only when the row already says Hybrid, so a Hybrid player who keeps the box can stay in it. Other game languages keep the game's two-choice box (the prompt's rows are
English only); `XCX_ONLINE_PROMPT=0` keeps it too.

![The question shown at the first start about the online mode.](../images/sim-online-first-start.webp)
*The first-start question*

## Squad activity

How many squad mates are online, following this computer's clock: quietest overnight, busiest in the evenings and at
weekends, weekdays at about 80% of the weekend peak and Friday evening at 90%. A busier squad finishes squad tasks
faster. Grayed while Online mode is Off or Co-op.

| Value | Overnight | Weekend evening |
|---|---|---|
| Quiet | about 3 | about 14 |
| Steady | about 7 | about 24 |
| Lively | about 12 | the full 32 most evenings |
