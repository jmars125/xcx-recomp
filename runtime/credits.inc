// The people and projects of the F1 menu's Credits tab, docs/credits.md and the README's People section
// (runtime/credits.c, tools/credits.py). Who built each setting is credited beside its row instead
// (runtime/cfg_rows/README.md, "Credits").
//
//   CREDIT_COLLABORATOR(github name)              the people who build XCX Recomp together, in the order listed
//   CREDIT_CONTRIBUTOR(github name)               the people who contributed to it, the most commits first
//                                                 (python tools/credits.py --sort, at each release)
//   CREDIT_CONTRIBUTOR_AS(github name, shown name)
//                                                 a contributor who goes by another name: the credits show that one
// Under each person, what they did:
//   CREDIT_TOPIC(heading)                         a part of the project they worked on
//   CREDIT_ITEM(version, text)                    one thing they built under it, and the first release that had it
//   CREDIT_EARLIER(versions, text, what came after)
//                                                 work that something else has replaced since, after the topics: the
//                                                 releases that had it, and what took its place
//   CREDIT_PROJECT(project, by, what)             a project XCX Recomp builds on (the main ones of the README's Credits
//                                                 list, which names them all)
//
// The texts are in English: names and credits are not translated. A long one goes on as adjacent strings on the next
// lines. Write what a player or mod author gets from the work, in full sentences, not a list of the bugs on the way.
// A first contribution comes with an entry, in the same pull request; a maintainer writes or edits it. Whoever cuts a
// release brings every entry up to date with what its person built since: new work goes in with its version, and
// replaced work moves to CREDIT_EARLIER instead of going away. python tools/credits.py --write then updates the
// pages.

CREDIT_COLLABORATOR("jmars125")
    CREDIT_TOPIC("The port")
    CREDIT_ITEM("0.1.1", "Started XCX Recomp in October 2026 from TotK Recomp and got Xenoblade Chronicles X to "
                "boot, render and play on a PC. Everything since stands on that.")
    CREDIT_ITEM("0.1.1", "Added most of the original settings.")
    CREDIT_ITEM("0.1.12", "Set up the builds that let releases go out without a single game file in them.")
    CREDIT_TOPIC("Picture")
    CREDIT_ITEM("0.1.7", "Opened the game up to higher resolutions, 4K and beyond, where the Switch stopped at its "
                "own.")
    CREDIT_ITEM("0.1.13", "Made the interface fit ultrawide screens, then went on screen by screen: the map and the "
                "Affinity Chart in 0.1.16, the pause menu in 0.1.22, the Skell gauges in 0.1.23.")
    CREDIT_ITEM("0.1.16", "Added DLSS and DLAA, starting from TotK Recomp's code, and tracked the motion of each "
                "character and object so they leave no trails.")
    CREDIT_ITEM("0.1.16", "Brought HDR10 over from TotK Recomp and matched it to this game's colors, with settings "
                "for brightness and highlights.")
    CREDIT_ITEM("0.1.15", "A brightness setting, for daylight and white armor that are too much on your screen.")
    CREDIT_ITEM("0.1.22", "A choice between a window, a borderless window and fullscreen.")
    CREDIT_TOPIC("Running well on more PCs")
    CREDIT_ITEM("0.1.15", "Made the game run on older processors, the ones without AVX2, that Setup used to turn "
                "away.")
    CREDIT_ITEM("0.1.22", "Kept the game stable on graphics cards with little memory.")
    CREDIT_ITEM("0.1.20", "Tuned the Windows build with a recording of real play, for about 10% more frames.")
    CREDIT_ITEM("0.1.9", "Looked after saves: imported ones load, since 0.1.16 saving no longer loses or freezes "
                "anything, and since 0.1.22 they follow an install that moves.")
    CREDIT_TOPIC("XCX Setup")
    CREDIT_ITEM("0.1.22", "Gave Setup its Play screen and a command line, and let it install from an extracted game "
                "folder.")
    CREDIT_ITEM("0.3.0", "Redesigned Setup into the look it has today, with the Xenoblade X and Glass styles.")
    CREDIT_TOPIC("Cheats and mods")
    CREDIT_ITEM("0.1.20", "The Cheats tab and the code that runs cheats, with code cheats built into the game at "
                "setup.")
    CREDIT_ITEM("0.1.18", "The first support for mods that replace game files.")
    CREDIT_TOPIC("Reports and extras")
    CREDIT_ITEM("0.1.20", "The bug report that packs logs and crash details into one file and masks personal "
                "information.")
    CREDIT_ITEM("0.1.22", "The game's achievements in RecompLauncher.")
    CREDIT_ITEM("0.3.0", "The Tested systems page.")
    CREDIT_EARLIER("0.1.18 to 0.2.1", "The mod manager in XCX Setup, and installing library mods from F1.", "The "
                   "Mod Catalog took over in 0.3.0.")
    CREDIT_EARLIER("From 0.1.18", "The mods library, started with its first listed mods.", "Carried on by "
                   "TechnoOerba.")
    CREDIT_EARLIER("From 0.1.1", "The first 60 and 120 fps modes, with game speed, cutscene and camera fixes.", "Extended "
                   "and partly rebuilt by HK47196 and TechnoOerba.")
    CREDIT_EARLIER("0.1.1 to 0.2.1", "The way Setup first took in the game.", "Since 0.3.0 Setup takes only an "
                   "extracted game folder or a .nup.")

CREDIT_COLLABORATOR("TechnoOerba")
    CREDIT_TOPIC("The Mod Catalog")
    CREDIT_ITEM("0.3.0", "A catalog inside the game to find, install, update and roll back mods, each with its own "
                "page, pictures, settings and load order.")
    CREDIT_ITEM("0.1.23", "Installs of mods that are downloaded from their own page, such as on Nexus Mods.")
    CREDIT_ITEM("0.3.0", "Collections of mods that go well together, profiles that keep a whole setup under a name, "
                "automatic updates, and installs from a zip, RAR or 7z you downloaded.")
    CREDIT_ITEM("0.3.0", "Protection when a mod goes wrong: after a crash the game goes back to the last setup that "
                "worked, and it warns you before loading a save that needs a mod you turned off.")
    CREDIT_TOPIC("Mods")
    CREDIT_ITEM("0.3.0", "Kill Chain, which makes better chests likelier as you defeat one family of enemies in a "
                "row. Feats, a record book for what the Achievements don't count. Battle Spoils, which collects the "
                "loot without stopping you.")
    CREDIT_ITEM("0.3.0", "Party AI Positioning, which walks your squad to an enemy's back or side before the arts "
                "that want it. Bigger Item Stacks. Classic: Enemy Index, which fills in as you fight, like the Wii "
                "U one.")
    CREDIT_ITEM("0.2.0", "Target Lines, which shows who is attacking whom.")
    CREDIT_ITEM("0.3.0", "Facial Hair Styles, together with WarpedEdge.")
    CREDIT_TOPIC("New places to explore")
    CREDIT_ITEM("0.2.0", "Mods can add a whole new area to Mira: land to walk on, buildings, enemies, people to "
                "meet, treasure and things to collect. It shows on the map and has its own survey rate and "
                "Collectopedia page.")
    CREDIT_ITEM("0.2.0", "A step-by-step guide that builds one such area from start to finish, and the tool to "
                "paint the map.")
    CREDIT_ITEM("0.3.0", "Sea around such an area, with waves and foam on the shore, and a tool that shapes its "
                "ground.")
    CREDIT_TOPIC("WebAssembly mods")
    CREDIT_ITEM("0.3.0", "Mods written in a language such as C, with limits that stop a broken one instead of "
                "letting it hang the game. They react to what happens in play, draw on the screen, open pages of "
                "their own in the game's menu and keep records with your save, and the game prepares them by itself.")
    CREDIT_ITEM("0.4.0", "They can decide which art a squad member uses next, and the Mod Catalog installs and "
                "updates them like any other mod.")
    CREDIT_TOPIC("More for mod authors")
    CREDIT_ITEM("0.1.23", "Mods that change the same game data work side by side, where the last one used to win. "
                "Since 0.2.0 each can ship only what it changes, never a copy of a game file.")
    CREDIT_ITEM("0.3.0", "Settings pages, rules that need no script, events for Lua mods, tutorials in the game's "
                "own tip window, a starter mod to copy, and a checker that explains each mistake.")
    CREDIT_TOPIC("Online and co-op")
    CREDIT_ITEM("0.2.0", "Simulated Online, which brings the online side of the game back with no server: a squad "
                "of BLADEs who come and go, squad tasks and their rewards, in all nine game languages.")
    CREDIT_ITEM("0.2.0", "The Online mode setting, and the connection points that co-op plugs into.")
    CREDIT_ITEM("0.3.0", "The question at a save's load: Simulated Online, co-op or offline.")
    CREDIT_ITEM("0.3.0", "Split screen for two players on one Windows PC, after Fainted93's split-screen mod.")
    CREDIT_ITEM("0.3.0", "Co-op fixes, and the guide to playing with friends.")
    CREDIT_TOPIC("World and picture")
    CREDIT_ITEM("0.1.22", "Draw distance for grass, objects and crowds, far beyond the original.")
    CREDIT_ITEM("0.1.23", "Ambient occlusion, bloom, depth of field and rain on the camera, each with its own "
                "setting.")
    CREDIT_ITEM("0.1.23", "Day and night: how long a day lasts, how long dawn and dusk take, and how dark the night "
                "gets.")
    CREDIT_ITEM("0.3.0", "Water reflections, grass that bends around the party, Skells and enemies, and sharpening "
                "without upscaling.")
    CREDIT_ITEM("0.2.0", "Ultrawide fixes: the title screen, and since 0.3.0 Soul Voices, target markers, damage "
                "numbers and the arts palette.")
    CREDIT_ITEM("0.2.1", "Grass that no longer flickers black, on every AMD card first and since 0.3.0 on every "
                "card.")
    CREDIT_TOPIC("Battle, sound and cheats")
    CREDIT_ITEM("0.2.0", "Quicker battle results, and field music that plays on through ordinary fights.")
    CREDIT_ITEM("0.3.0", "5.1 surround sound, and Overdrive music together with ulvvi.")
    CREDIT_ITEM("0.2.0", "A Cheats tab that is hard to break: cheats that clash become one choice, a cheat can last "
                "only until the restart, and one button turns them all off.")
    CREDIT_ITEM("0.1.23", "Chest cheats that no longer lose a mission's key item.")
    CREDIT_ITEM("0.2.0", "A hover cheat, since 0.3.0 with half-meter steps, and more steps for the EXP cheat.")
    CREDIT_TOPIC("Menus and controls")
    CREDIT_ITEM("0.1.23", "Sorted the F1 menu into the tabs it has now, and in 0.3.0 gave it the look of the game's "
                "own menus.")
    CREDIT_ITEM("0.1.22", "Dead zones and centering for the sticks.")
    CREDIT_ITEM("0.3.0", "New default keys made for this game, separate pages for the controller and for the "
                "keyboard and mouse, a screenshot key, and bindings for paddles and the touchpad.")
    CREDIT_ITEM("0.2.0", "The credits beside every setting, and this tab.")
    CREDIT_TOPIC("Updates and Setup")
    CREDIT_ITEM("0.3.0", "Updates from inside the game: they build while you are at the title screen, switch in "
                "seconds, and the version before can be brought back. What's New shows what changed.")
    CREDIT_ITEM("0.1.23", "Shader preparation, for less stutter the first time you see something. In 0.3.0 it "
                "became about four times faster on Windows and seven on the Steam Deck.")
    CREDIT_ITEM("0.3.0", "Updates that no longer ask for the game again.")
    CREDIT_TOPIC("Speed and stability")
    CREDIT_ITEM("0.1.22", "Less processor work for each thing drawn.")
    CREDIT_ITEM("0.3.0", "Brought valentderah's faster game code over from TotK Recomp, for about 12% less "
                "processor time.")
    CREDIT_ITEM("0.1.23", "The right speed above 30 fps: conversations that no longer end or skip a choice too "
                "early, the map and the character creator since 0.2.0, screen shakes and battle effects since 0.3.0.")
    CREDIT_ITEM("0.1.23", "Crashes and hangs at startup, fixed one after another.")
    CREDIT_ITEM("0.2.0", "Reports that say what happened when the game crashes or freezes, and where the player was.")
    CREDIT_ITEM("0.1.23", "Steam Deck settings measured on the device, so it holds 40 fps, with a guide.")
    CREDIT_TOPIC("For players and the project")
    CREDIT_ITEM("0.1.22", "The documentation: guides for players, mod authors and contributors, since 0.3.0 with "
                "pictures from the game.")
    CREDIT_ITEM("0.1.23", "Test scripts that play the game by themselves.")
    CREDIT_ITEM("0.3.0", "A generator that makes a save for a chosen point in the story.")
    CREDIT_ITEM("0.1.23", "The release notes, and since 0.2.0 the checks every change goes through.")
    CREDIT_ITEM("0.3.0", "The filters that hide harmful links on the project's GitHub page.")

CREDIT_COLLABORATOR("WarpedEdge")
    CREDIT_TOPIC("Character creator")
    CREDIT_ITEM("0.3.0", "More Hairstyles: every hairstyle on every face, fitted in the field and in cutscenes, "
                "with pictures to pick from.")
    CREDIT_ITEM("0.3.0", "The Modify window of the character creator, where you give a hairstyle your own size, "
                "position and tilt.")
    CREDIT_ITEM("0.3.0", "Facial Hair Styles, together with TechnoOerba: new mustaches and beards. Their size, "
                "position and tilt can be your own too, set in a file.")
    CREDIT_ITEM("0.1.22", "A fix for hair that sparkled on AMD graphics cards.")
    CREDIT_TOPIC("Co-op rooms")
    CREDIT_ITEM("0.2.0", "Opened up the game's own Online and squad screens, so rooms are made and joined where the "
                "game always meant them to be.")
    CREDIT_ITEM("0.3.0", "Rooms for two to four players that carry on when their creator leaves, and joining a "
                "fight that is already under way.")
    CREDIT_ITEM("0.3.0", "Room and network settings in the menu.")
    CREDIT_TOPIC("Lua mods")
    CREDIT_ITEM("0.1.18", "The first support for mods written in Lua, with their own settings in the menu. Later "
                "Lua mods all build on it.")
    CREDIT_ITEM("0.2.0", "Hooks that let a Lua mod fill the game's own squad and passcode screens.")
    CREDIT_TOPIC("Saves")
    CREDIT_ITEM("0.2.0", "Thirty save slots, on pages you can name.")
    CREDIT_ITEM("0.1.22", "Load in the game's Data menu, so you can load a save without going back to the title "
                "screen.")
    CREDIT_TOPIC("Controls and screens")
    CREDIT_ITEM("0.1.18", "The on-screen keyboard that lets a controller type names, and the button icons with "
                "their styles.")
    CREDIT_ITEM("0.3.0", "Map hexagons that reach the edges of ultrawide screens, and a message that says why an "
                "upscaler isn't running.")
    CREDIT_ITEM("0.2.0", "Pasting text with Ctrl+V on Linux.")
    CREDIT_EARLIER("Never in a release", "An early co-op, built as a mod of its own before the current one.", "Co-op "
                   "now runs on Fainted93's engine; its work on the game's screens lives on.")

CREDIT_CONTRIBUTOR_AS("m90403", "Fainted93")
    CREDIT_TOPIC("The co-op engine")
    CREDIT_ITEM("0.3.0", "Wrote the engine that lets people play together in one open world. It grew out of a "
                "split-screen mod for two players on one PC.")
    CREDIT_TOPIC("A shared world")
    CREDIT_ITEM("0.3.0", "Players see each other with their own looks and gear, and travel, ride lifts and live "
                "through the host's time and weather together.")
    CREDIT_TOPIC("Fighting together")
    CREDIT_ITEM("0.3.0", "The same enemies and quest bosses for everyone, with experience, class points, spoils and "
                "quest kills for each player.")
    CREDIT_TOPIC("Companions and Skells")
    CREDIT_ITEM("0.3.0", "The host's companions fight beside everyone, and Skells can be seen parked, ridden and in "
                "battle.")
    CREDIT_TOPIC("Rooms between computers")
    CREDIT_ITEM("0.2.0", "The network code under every room.")
    CREDIT_ITEM("0.3.0", "Encrypted connections between computers that open with an invite.")

CREDIT_CONTRIBUTOR("ShannoonRuaaa")
    CREDIT_TOPIC("Languages")
    CREDIT_ITEM("0.3.0", "The F1 menu and the overlay in Japanese, Korean, Traditional Chinese, French, Italian, "
                "Spanish, German, Dutch and Portuguese.")
    CREDIT_TOPIC("Picture")
    CREDIT_ITEM("0.3.0", "Choices for how wide the interface spreads on ultrawide screens, and more game "
                "resolutions.")
    CREDIT_ITEM("0.3.0", "Movies that keep their shape, and ambient occlusion with screen-space rays.")
    CREDIT_ITEM("0.3.0", "Contrast and saturation settings for the picture.")
    CREDIT_ITEM("0.3.0", "72 and 80 fps limits.")
    CREDIT_TOPIC("Play")
    CREDIT_ITEM("0.3.0", "A walk key with its own speed, and play time for the session and for all your saves.")
    CREDIT_ITEM("0.3.0", "A gamepad that works while another window is in front, on Linux.")
    CREDIT_ITEM("0.3.0", "Stick dead zones of up to 50%.")
    CREDIT_TOPIC("Memory and speed")
    CREDIT_ITEM("0.3.0", "Low memory mode for smaller graphics cards, the frame queue, and less waiting on textures "
                "and shaders.")
    CREDIT_ITEM("0.3.0", "Fixes for objects drawn with out-of-date data.")
    CREDIT_ITEM("0.3.0", "Reports that show how the game uses graphics memory, to trace crashes.")
    CREDIT_TOPIC("Linux")
    CREDIT_ITEM("0.2.1", "Setup that opens where it used to fail.")
    CREDIT_ITEM("0.3.0", "Shortcuts on the desktop and in the menu.")

CREDIT_CONTRIBUTOR("HK47196")
    CREDIT_TOPIC("The right speed at high frame rates")
    CREDIT_ITEM("0.3.0", "Much of the game's motion was made for 30 fps. Went through it piece by piece, so it runs "
                "at the right speed above that: hair and cloth, weather and light, walking and jumping, Skells, the "
                "camera, cutscenes and fades.")
    CREDIT_ITEM("0.3.0", "Clocks, weather and the length of the day that no longer drift in a long session.")
    CREDIT_TOPIC("Stability")
    CREDIT_ITEM("0.2.1", "Fixed crashes above 1080p.")
    CREDIT_ITEM("0.3.0", "Fixed textures that overwrote each other or broke after hours of play, and the shadows on "
                "terrain.")
    CREDIT_TOPIC("Speed")
    CREDIT_ITEM("0.3.0", "Less work for the processor and the graphics card, fewer stalls, and a lighter FSR 4.")
    CREDIT_TOPIC("Also")
    CREDIT_ITEM("0.3.0", "Pausing the whole game, with its sound and clocks, while it is in the background. HDR10 "
                "on Linux with Wayland.")
    CREDIT_ITEM("0.2.1", "Traced why quests and the Barracks broke in Simulated Online, and worked out the fix "
                "TechnoOerba built.")
    CREDIT_ITEM("0.3.0", "Moved the tools and guides to version 2.0.0 of the game.")

CREDIT_CONTRIBUTOR("JulienLEUILLIER")
    CREDIT_TOPIC("Upscaling for every graphics card")
    CREDIT_ITEM("0.2.0", "AMD FSR 4 for Radeon RX 6000, 7000 and 9000 cards, and the shared layer it runs on beside "
                "DLSS.")
    CREDIT_ITEM("0.3.0", "FSR 3.1 for most graphics cards. Setup installs both.")
    CREDIT_ITEM("0.3.0", "Moving characters, vehicles and enemies with clean edges, in DLSS and FSR alike.")
    CREDIT_TOPIC("Picture")
    CREDIT_ITEM("0.2.0", "A shadow curve that gives HDR its dark tones back, and a fix for grass that flickered "
                "black on Radeon RX 9000 cards.")
    CREDIT_TOPIC("Speed")
    CREDIT_ITEM("0.3.0", "About 6% more frames where the game itself is what holds the frame rate back.")
    CREDIT_TOPIC("For the project")
    CREDIT_ITEM("0.3.0", "Cut the checks each change waits for from 16 minutes to about 9.")

CREDIT_CONTRIBUTOR("Xarishark")
    CREDIT_TOPIC("RecompLauncher")
    CREDIT_ITEM("0.1.21", "Made XCX Recomp installable from RecompLauncher, with no Setup window and the game files "
                "handed over by the launcher.")
    CREDIT_ITEM("0.3.0", "Settings in the launcher that really reach the game, a button for the mods folder, and a "
                "list of what the game needs from your PC.")
    CREDIT_TOPIC("XCX Setup")
    CREDIT_ITEM("0.3.0", "Installing from a .nup package.")

CREDIT_CONTRIBUTOR("wdiasjunior")
    CREDIT_TOPIC("Linux and Steam Deck")
    CREDIT_ITEM("0.1.4", "Built the Linux version for TotK Recomp: the game running natively, Setup as a single "
                "AppImage, and a Steam Deck profile. XCX Recomp has run on that work since its first Linux release.")
    CREDIT_TOPIC("Picture")
    CREDIT_ITEM("0.1.4", "A picture that keeps its proportions on screens of other shapes.")
    CREDIT_ITEM("0.1.11", "Shadows without dashed edges on AMD and Intel graphics cards.")

CREDIT_CONTRIBUTOR("Zey0829")
    CREDIT_TOPIC("Simplified Chinese")
    CREDIT_ITEM("0.2.0", "Translated the F1 menu into Simplified Chinese, the first language added after English "
                "and Russian, and made Chinese cheat names readable.")

CREDIT_CONTRIBUTOR("valentderah")
    CREDIT_TOPIC("TotK Recomp")
    CREDIT_ITEM("0.1.1", "Made TotK Recomp, the project XCX Recomp is forked from. The recompiler, the renderer and "
                "the first Setup began there.")
    CREDIT_TOPIC("Since then")
    CREDIT_ITEM("0.1.11", "Stability on AMD graphics cards, and a report that says what happened when the graphics "
                "card stops responding.")
    CREDIT_ITEM("0.1.11", "A fix for 3D textures that crashed the game at the start on some AMD graphics cards, based on a "
                "patch by Pelipooper.")
    CREDIT_ITEM("0.1.4", "Fixes for Linux.")
    CREDIT_ITEM("0.3.0", "Faster game code: about 12% less processor time, and a steadier frame rate in cities on "
                "the Steam Deck. TechnoOerba brought it over.")

CREDIT_CONTRIBUTOR("s-ilent")
    CREDIT_TOPIC("Picture")
    CREDIT_ITEM("0.1.22", "Anisotropic filtering, which keeps the ground and walls sharp into the distance.")

CREDIT_CONTRIBUTOR("ulvvi")
    CREDIT_TOPIC("Sound")
    CREDIT_ITEM("0.3.0", "Overdrive music: had the idea to let the battle track play on through Overdrive, and "
                "found where the game starts the Overdrive theme.")

CREDIT_CONTRIBUTOR("simonwjackson")
    CREDIT_TOPIC("Linux")
    CREDIT_ITEM("0.2.0", "Made the Linux build work from folders with special characters in their path, such as a "
                "dollar sign or a quote.")

CREDIT_CONTRIBUTOR("GJJS")
    CREDIT_TOPIC("Display")
    CREDIT_ITEM("0.2.0", "The size setting for the performance overlay, so it can be read on any screen.")

CREDIT_CONTRIBUTOR("lcd1232")
    CREDIT_TOPIC("Linux")
    CREDIT_ITEM("0.1.4", "Brought back Cyrillic text in the Linux Setup. Made for TotK Recomp and carried over.")

CREDIT_CONTRIBUTOR("tuwary")
    CREDIT_TOPIC("Picture")
    CREDIT_ITEM("0.1.11", "Fixed characters that turned into black silhouettes and surfaces that broke into "
                "checkerboards on older AMD graphics cards. Made for TotK Recomp and carried over.")

CREDIT_CONTRIBUTOR("Quirkynoodle")
    CREDIT_TOPIC("Picture")
    CREDIT_ITEM("0.1.15", "Fixed burnt-out daylight. Found why the game's exposure was stuck at its brightest, and "
                "wrote the change that corrects it.")

CREDIT_CONTRIBUTOR("h-a-forster")
    CREDIT_TOPIC("Linux")
    CREDIT_ITEM("0.1.4", "Found, measured and fixed a cost of about 685,000 system calls a second. On the laptop it "
                "was measured on, TotK Recomp went from 36 to 46 fps, and XCX Recomp carries the same fix.")

CREDIT_CONTRIBUTOR("Eaise")
    CREDIT_TOPIC("Cheats")
    CREDIT_ITEM("0.4.0", "The cheat that lets everyone equip ground weapons and armor above their level.")

CREDIT_PROJECT("TotK Recomp", "Valiantsin Dzerakh", "The project XCX Recomp is forked from.")
CREDIT_PROJECT("Ryujinx", "the Ryujinx team", "The shader translator and part of the sound code.")
CREDIT_PROJECT("deko3d", "devkitPro", "How the Switch lays out its textures.")
CREDIT_PROJECT("The 60FPS mod for XCX DE 1.0.1", "Fl4sh_ and StevensND", "Where the game sets its frame rate.")
CREDIT_PROJECT("Audune Prompts", "Audune", "Xbox and PlayStation button icons.")
CREDIT_PROJECT("Kenney Input Prompts", "Kenney", "Keyboard, mouse and Steam Controller icons.")
CREDIT_PROJECT("Switchbrew", "the Switch homebrew community", "Documentation of how the Switch works.")
