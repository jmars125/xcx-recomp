# Credits

<!-- written by tools/credits.py from runtime/credits.inc; edit that file, then run it with --write -->

The people who build XCX Recomp, and what each of them did. The number after each line is the release it first came in; earlier work, which something else has replaced since, names the releases it was in. The F1 menu's Credits tab shows the same, with the mod authors and the authors of the cheat codes.

## Collaborators

### [jmars125](https://github.com/jmars125)

**The port**

- Started XCX Recomp in October 2026 from TotK Recomp and got Xenoblade Chronicles X to boot, render and play on a PC. Everything since stands on that. *(0.1.1)*
- Added most of the original settings. *(0.1.1)*
- Set up the builds that let releases go out without a single game file in them. *(0.1.12)*

**Picture**

- Opened the game up to higher resolutions, 4K and beyond, where the Switch stopped at its own. *(0.1.7)*
- Made the interface fit ultrawide screens, then went on screen by screen: the map and the Affinity Chart in 0.1.16, the pause menu in 0.1.22, the Skell gauges in 0.1.23. *(0.1.13)*
- Added DLSS and DLAA, starting from TotK Recomp's code, and tracked the motion of each character and object so they leave no trails. *(0.1.16)*
- Brought HDR10 over from TotK Recomp and matched it to this game's colors, with settings for brightness and highlights. *(0.1.16)*
- A brightness setting, for daylight and white armor that are too much on your screen. *(0.1.15)*
- A choice between a window, a borderless window and fullscreen. *(0.1.22)*

**Running well on more PCs**

- Made the game run on older processors, the ones without AVX2, that Setup used to turn away. *(0.1.15)*
- Kept the game stable on graphics cards with little memory. *(0.1.22)*
- Tuned the Windows build with a recording of real play, for about 10% more frames. *(0.1.20)*
- Looked after saves: imported ones load, since 0.1.16 saving no longer loses or freezes anything, and since 0.1.22 they follow an install that moves. *(0.1.9)*

**XCX Setup**

- Gave Setup its Play screen and a command line, and let it install from an extracted game folder. *(0.1.22)*
- Redesigned Setup into the look it has today, with the Xenoblade X and Glass styles. *(0.3.0)*

**Cheats and mods**

- The Cheats tab and the code that runs cheats, with code cheats built into the game at setup. *(0.1.20)*
- The first support for mods that replace game files. *(0.1.18)*

**Reports and extras**

- The bug report that packs logs and crash details into one file and masks personal information. *(0.1.20)*
- The game's achievements in RecompLauncher. *(0.1.22)*
- The Tested systems page. *(0.3.0)*

**Earlier work**

- The mod manager in XCX Setup, and installing library mods from F1. *(0.1.18 to 0.2.1)* The Mod Catalog took over in 0.3.0.
- The mods library, started with its first listed mods. *(From 0.1.18)* Carried on by TechnoOerba.
- The first 60 and 120 fps modes, with game speed, cutscene and camera fixes. *(From 0.1.1)* Extended and partly rebuilt by HK47196 and TechnoOerba.
- The way Setup first took in the game. *(0.1.1 to 0.2.1)* Since 0.3.0 Setup takes only an extracted game folder or a .nup.

### [TechnoOerba](https://github.com/TechnoOerba)

**The Mod Catalog**

- A catalog inside the game to find, install, update and roll back mods, each with its own page, pictures, settings and load order. *(0.3.0)*
- Installs of mods that are downloaded from their own page, such as on Nexus Mods. *(0.1.23)*
- Collections of mods that go well together, profiles that keep a whole setup under a name, automatic updates, and installs from a zip, RAR or 7z you downloaded. *(0.3.0)*
- Protection when a mod goes wrong: after a crash the game goes back to the last setup that worked, and it warns you before loading a save that needs a mod you turned off. *(0.3.0)*

**Mods**

- Kill Chain, which makes better chests likelier as you defeat one family of enemies in a row. Feats, a record book for what the Achievements don't count. Battle Spoils, which collects the loot without stopping you. *(0.3.0)*
- Party AI Positioning, which walks your squad to an enemy's back or side before the arts that want it. Bigger Item Stacks. Classic: Enemy Index, which fills in as you fight, like the Wii U one. *(0.3.0)*
- Target Lines, which shows who is attacking whom. *(0.2.0)*
- Facial Hair Styles, together with WarpedEdge. *(0.3.0)*

**New places to explore**

- Mods can add a whole new area to Mira: land to walk on, buildings, enemies, people to meet, treasure and things to collect. It shows on the map and has its own survey rate and Collectopedia page. *(0.2.0)*
- A step-by-step guide that builds one such area from start to finish, and the tool to paint the map. *(0.2.0)*
- Sea around such an area, with waves and foam on the shore, and a tool that shapes its ground. *(0.3.0)*

**WebAssembly mods**

- Mods written in a language such as C, with limits that stop a broken one instead of letting it hang the game. They react to what happens in play, draw on the screen, open pages of their own in the game's menu and keep records with your save, and the game prepares them by itself. *(0.3.0)*
- They can decide which art a squad member uses next, and the Mod Catalog installs and updates them like any other mod. *(0.4.0)*

**More for mod authors**

- Mods that change the same game data work side by side, where the last one used to win. Since 0.2.0 each can ship only what it changes, never a copy of a game file. *(0.1.23)*
- Settings pages, rules that need no script, events for Lua mods, tutorials in the game's own tip window, a starter mod to copy, and a checker that explains each mistake. *(0.3.0)*

**Online and co-op**

- Simulated Online, which brings the online side of the game back with no server: a squad of BLADEs who come and go, squad tasks and their rewards, in all nine game languages. *(0.2.0)*
- The Online mode setting, and the connection points that co-op plugs into. *(0.2.0)*
- The question at a save's load: Simulated Online, co-op or offline. *(0.3.0)*
- Split screen for two players on one Windows PC, after Fainted93's split-screen mod. *(0.3.0)*
- Co-op fixes, and the guide to playing with friends. *(0.3.0)*

**World and picture**

- Draw distance for grass, objects and crowds, far beyond the original. *(0.1.22)*
- Ambient occlusion, bloom, depth of field and rain on the camera, each with its own setting. *(0.1.23)*
- Day and night: how long a day lasts, how long dawn and dusk take, and how dark the night gets. *(0.1.23)*
- Water reflections, grass that bends around the party, Skells and enemies, and sharpening without upscaling. *(0.3.0)*
- Ultrawide fixes: the title screen, and since 0.3.0 Soul Voices, target markers, damage numbers and the arts palette. *(0.2.0)*
- Grass that no longer flickers black, on every AMD card first and since 0.3.0 on every card. *(0.2.1)*

**Battle, sound and cheats**

- Quicker battle results, and field music that plays on through ordinary fights. *(0.2.0)*
- 5.1 surround sound, and Overdrive music together with ulvvi. *(0.3.0)*
- A Cheats tab that is hard to break: cheats that clash become one choice, a cheat can last only until the restart, and one button turns them all off. *(0.2.0)*
- Chest cheats that no longer lose a mission's key item. *(0.1.23)*
- A hover cheat, since 0.3.0 with half-meter steps, and more steps for the EXP cheat. *(0.2.0)*

**Menus and controls**

- Sorted the F1 menu into the tabs it has now, and in 0.3.0 gave it the look of the game's own menus. *(0.1.23)*
- Dead zones and centering for the sticks. *(0.1.22)*
- New default keys made for this game, separate pages for the controller and for the keyboard and mouse, a screenshot key, and bindings for paddles and the touchpad. *(0.3.0)*
- The credits beside every setting, and this tab. *(0.2.0)*

**Updates and Setup**

- Updates from inside the game: they build while you are at the title screen, switch in seconds, and the version before can be brought back. What's New shows what changed. *(0.3.0)*
- Shader preparation, for less stutter the first time you see something. In 0.3.0 it became about four times faster on Windows and seven on the Steam Deck. *(0.1.23)*
- Updates that no longer ask for the game again. *(0.3.0)*

**Speed and stability**

- Less processor work for each thing drawn. *(0.1.22)*
- Brought valentderah's faster game code over from TotK Recomp, for about 12% less processor time. *(0.3.0)*
- The right speed above 30 fps: conversations that no longer end or skip a choice too early, the map and the character creator since 0.2.0, screen shakes and battle effects since 0.3.0. *(0.1.23)*
- Crashes and hangs at startup, fixed one after another. *(0.1.23)*
- Reports that say what happened when the game crashes or freezes, and where the player was. *(0.2.0)*
- Steam Deck settings measured on the device, so it holds 40 fps, with a guide. *(0.1.23)*

**For players and the project**

- The documentation: guides for players, mod authors and contributors, since 0.3.0 with pictures from the game. *(0.1.22)*
- Test scripts that play the game by themselves. *(0.1.23)*
- A generator that makes a save for a chosen point in the story. *(0.3.0)*
- The release notes, and since 0.2.0 the checks every change goes through. *(0.1.23)*
- The filters that hide harmful links on the project's GitHub page. *(0.3.0)*

### [WarpedEdge](https://github.com/WarpedEdge)

**Character creator**

- More Hairstyles: every hairstyle on every face, fitted in the field and in cutscenes, with pictures to pick from. *(0.3.0)*
- The Modify window of the character creator, where you give a hairstyle your own size, position and tilt. *(0.3.0)*
- Facial Hair Styles, together with TechnoOerba: new mustaches and beards. Their size, position and tilt can be your own too, set in a file. *(0.3.0)*
- A fix for hair that sparkled on AMD graphics cards. *(0.1.22)*

**Co-op rooms**

- Opened up the game's own Online and squad screens, so rooms are made and joined where the game always meant them to be. *(0.2.0)*
- Rooms for two to four players that carry on when their creator leaves, and joining a fight that is already under way. *(0.3.0)*
- Room and network settings in the menu. *(0.3.0)*

**Lua mods**

- The first support for mods written in Lua, with their own settings in the menu. Later Lua mods all build on it. *(0.1.18)*
- Hooks that let a Lua mod fill the game's own squad and passcode screens. *(0.2.0)*

**Saves**

- Thirty save slots, on pages you can name. *(0.2.0)*
- Load in the game's Data menu, so you can load a save without going back to the title screen. *(0.1.22)*

**Controls and screens**

- The on-screen keyboard that lets a controller type names, and the button icons with their styles. *(0.1.18)*
- Map hexagons that reach the edges of ultrawide screens, and a message that says why an upscaler isn't running. *(0.3.0)*
- Pasting text with Ctrl+V on Linux. *(0.2.0)*

**Earlier work**

- An early co-op, built as a mod of its own before the current one. *(Never in a release)* Co-op now runs on Fainted93's engine; its work on the game's screens lives on.

## Contributors

### [Fainted93](https://github.com/m90403)

m90403 on GitHub

**The co-op engine**

- Wrote the engine that lets people play together in one open world. It grew out of a split-screen mod for two players on one PC. *(0.3.0)*

**A shared world**

- Players see each other with their own looks and gear, and travel, ride lifts and live through the host's time and weather together. *(0.3.0)*

**Fighting together**

- The same enemies and quest bosses for everyone, with experience, class points, spoils and quest kills for each player. *(0.3.0)*

**Companions and Skells**

- The host's companions fight beside everyone, and Skells can be seen parked, ridden and in battle. *(0.3.0)*

**Rooms between computers**

- The network code under every room. *(0.2.0)*
- Encrypted connections between computers that open with an invite. *(0.3.0)*

### [ShannoonRuaaa](https://github.com/ShannoonRuaaa)

**Languages**

- The F1 menu and the overlay in Japanese, Korean, Traditional Chinese, French, Italian, Spanish, German, Dutch and Portuguese. *(0.3.0)*

**Picture**

- Choices for how wide the interface spreads on ultrawide screens, and more game resolutions. *(0.3.0)*
- Movies that keep their shape, and ambient occlusion with screen-space rays. *(0.3.0)*
- Contrast and saturation settings for the picture. *(0.3.0)*
- 72 and 80 fps limits. *(0.3.0)*

**Play**

- A walk key with its own speed, and play time for the session and for all your saves. *(0.3.0)*
- A gamepad that works while another window is in front, on Linux. *(0.3.0)*
- Stick dead zones of up to 50%. *(0.3.0)*

**Memory and speed**

- Low memory mode for smaller graphics cards, the frame queue, and less waiting on textures and shaders. *(0.3.0)*
- Fixes for objects drawn with out-of-date data. *(0.3.0)*
- Reports that show how the game uses graphics memory, to trace crashes. *(0.3.0)*

**Linux**

- Setup that opens where it used to fail. *(0.2.1)*
- Shortcuts on the desktop and in the menu. *(0.3.0)*

### [HK47196](https://github.com/HK47196)

**The right speed at high frame rates**

- Much of the game's motion was made for 30 fps. Went through it piece by piece, so it runs at the right speed above that: hair and cloth, weather and light, walking and jumping, Skells, the camera, cutscenes and fades. *(0.3.0)*
- Clocks, weather and the length of the day that no longer drift in a long session. *(0.3.0)*

**Stability**

- Fixed crashes above 1080p. *(0.2.1)*
- Fixed textures that overwrote each other or broke after hours of play, and the shadows on terrain. *(0.3.0)*

**Speed**

- Less work for the processor and the graphics card, fewer stalls, and a lighter FSR 4. *(0.3.0)*

**Also**

- Pausing the whole game, with its sound and clocks, while it is in the background. HDR10 on Linux with Wayland. *(0.3.0)*
- Traced why quests and the Barracks broke in Simulated Online, and worked out the fix TechnoOerba built. *(0.2.1)*
- Moved the tools and guides to version 2.0.0 of the game. *(0.3.0)*

### [JulienLEUILLIER](https://github.com/JulienLEUILLIER)

**Upscaling for every graphics card**

- AMD FSR 4 for Radeon RX 6000, 7000 and 9000 cards, and the shared layer it runs on beside DLSS. *(0.2.0)*
- FSR 3.1 for most graphics cards. Setup installs both. *(0.3.0)*
- Moving characters, vehicles and enemies with clean edges, in DLSS and FSR alike. *(0.3.0)*

**Picture**

- A shadow curve that gives HDR its dark tones back, and a fix for grass that flickered black on Radeon RX 9000 cards. *(0.2.0)*

**Speed**

- About 6% more frames where the game itself is what holds the frame rate back. *(0.3.0)*

**For the project**

- Cut the checks each change waits for from 16 minutes to about 9. *(0.3.0)*

### [Xarishark](https://github.com/Xarishark)

**RecompLauncher**

- Made XCX Recomp installable from RecompLauncher, with no Setup window and the game files handed over by the launcher. *(0.1.21)*
- Settings in the launcher that really reach the game, a button for the mods folder, and a list of what the game needs from your PC. *(0.3.0)*

**XCX Setup**

- Installing from a .nup package. *(0.3.0)*

### [wdiasjunior](https://github.com/wdiasjunior)

**Linux and Steam Deck**

- Built the Linux version for TotK Recomp: the game running natively, Setup as a single AppImage, and a Steam Deck profile. XCX Recomp has run on that work since its first Linux release. *(0.1.4)*

**Picture**

- A picture that keeps its proportions on screens of other shapes. *(0.1.4)*
- Shadows without dashed edges on AMD and Intel graphics cards. *(0.1.11)*

### [Zey0829](https://github.com/Zey0829)

**Simplified Chinese**

- Translated the F1 menu into Simplified Chinese, the first language added after English and Russian, and made Chinese cheat names readable. *(0.2.0)*

### [valentderah](https://github.com/valentderah)

**TotK Recomp**

- Made TotK Recomp, the project XCX Recomp is forked from. The recompiler, the renderer and the first Setup began there. *(0.1.1)*

**Since then**

- Stability on AMD graphics cards, and a report that says what happened when the graphics card stops responding. *(0.1.11)*
- A fix for 3D textures that crashed the game at the start on some AMD graphics cards, based on a patch by Pelipooper. *(0.1.11)*
- Fixes for Linux. *(0.1.4)*
- Faster game code: about 12% less processor time, and a steadier frame rate in cities on the Steam Deck. TechnoOerba brought it over. *(0.3.0)*

### [s-ilent](https://github.com/s-ilent)

**Picture**

- Anisotropic filtering, which keeps the ground and walls sharp into the distance. *(0.1.22)*

### [ulvvi](https://github.com/ulvvi)

**Sound**

- Overdrive music: had the idea to let the battle track play on through Overdrive, and found where the game starts the Overdrive theme. *(0.3.0)*

### [simonwjackson](https://github.com/simonwjackson)

**Linux**

- Made the Linux build work from folders with special characters in their path, such as a dollar sign or a quote. *(0.2.0)*

### [GJJS](https://github.com/GJJS)

**Display**

- The size setting for the performance overlay, so it can be read on any screen. *(0.2.0)*

### [lcd1232](https://github.com/lcd1232)

**Linux**

- Brought back Cyrillic text in the Linux Setup. Made for TotK Recomp and carried over. *(0.1.4)*

### [tuwary](https://github.com/tuwary)

**Picture**

- Fixed characters that turned into black silhouettes and surfaces that broke into checkerboards on older AMD graphics cards. Made for TotK Recomp and carried over. *(0.1.11)*

### [Quirkynoodle](https://github.com/Quirkynoodle)

**Picture**

- Fixed burnt-out daylight. Found why the game's exposure was stuck at its brightest, and wrote the change that corrects it. *(0.1.15)*

### [h-a-forster](https://github.com/h-a-forster)

**Linux**

- Found, measured and fixed a cost of about 685,000 system calls a second. On the laptop it was measured on, TotK Recomp went from 36 to 46 fps, and XCX Recomp carries the same fix. *(0.1.4)*

### [Eaise](https://github.com/Eaise)

**Cheats**

- The cheat that lets everyone equip ground weapons and armor above their level. *(0.4.0)*

## Built on

The projects XCX Recomp is made from. The [README](../README.md#credits) lists them all, and [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md) has their licenses.

- **TotK Recomp** by Valiantsin Dzerakh: The project XCX Recomp is forked from.
- **Ryujinx** by the Ryujinx team: The shader translator and part of the sound code.
- **deko3d** by devkitPro: How the Switch lays out its textures.
- **The 60FPS mod for XCX DE 1.0.1** by Fl4sh_ and StevensND: Where the game sets its frame rate.
- **Audune Prompts** by Audune: Xbox and PlayStation button icons.
- **Kenney Input Prompts** by Kenney: Keyboard, mouse and Steam Controller icons.
- **Switchbrew** by the Switch homebrew community: Documentation of how the Switch works.
