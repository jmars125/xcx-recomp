# Character creator: facial hair

What the Mustache and Beard rows of the creator's Hair tab do in this port, how the game draws and stores facial hair, and how the shared style list is built. Hairstyles, the Modify row and the category list are in [character-creator.md](character-creator.md). All addresses are offsets in the 2.0.0 `main`.

Status: checked on Linux with scripted input and by hand, on all seven male faces. The player's own avatar in the field takes the picks from the sidecar (see "In the field"). Checked from a new game: the avatar made in the creator, with Beard 5, shows it in the opening cutscene. The fit in the field was checked after a restart (a profile with a sidecar line and a fit file, the free field, the player seen from behind with a large back shift). Not checked: Windows, a fit of a style on a face other than 0 in the field, the Modify window with a borrowed style after a restart. The hooks are built only with `gen.py --avatar-hair-hook`.

## What the player gets

On every male face (0 to 6) the Mustache grid holds none and 4 styles, the Beard grid none and 8, in rows of 4 like the hair grid. The cursor over an item previews the style on the avatar, A picks it, the game's check mark sits on the picked item. Style n is the same shape on every face. Each item has an icon of its own, drawn by the game: a picture of the face wearing the style (see "Icons").

| Kind | Style | Donor (the head it is taken from) |
|---|---|---|
| Mustache | 1 to 4 | the mustaches of faces 3 to 6 (`fc121003`, `fc131001`, `fc131002`, `fc131003`) |
| Beard | 1, 2 | the goatee of face 1 and the thin chin line of face 2 (`fc121001`, `fc121002`) |
| Beard | 3 to 6 | the beards of faces 3 to 6 |
| Beard | 7 | the NPC goatee (`fc181060`) |
| Beard | 8 | the NPC full beard (`fc181030`; `fc181031` is the same) |

Which preset starts with what. Presets are counted in the grid's order; two presets share each face. A face's own styles are the game's own pieces, the others are borrowed.

| Presets | Face | Head | Own hairstyles (rows of `ITM_AvatarHairList`) | Own facial hair | Worn at start |
|---|---|---|---|---|---|
| 1, 2 | 0 | `fc111002` | 1 to 8, bonus 134 | none | none |
| 3, 4 | 1 | `fc121001` | 9 to 16, bonus 135 | beard 1 | none |
| 5, 6 | 2 | `fc121002` | 17 to 24, bonus 136 | beard 2 | none |
| 7, 8 | 3 | `fc121003` | 25 to 32 | mustache 1, beard 3 | both |
| 9, 10 | 4 | `fc131001` | 33 to 40 | mustache 2, beard 4 | none |
| 11, 12 | 6 | `fc131003` | 49 to 56 | mustache 4, beard 6 | none |
| 13, 14 | 5 | `fc131002` | 41 to 48 | mustache 3, beard 5 | both |

Without the mod faces 0 to 2 have no Mustache row (face 0 no Beard row either): the game's `HigeType` per face is 0, 1, 1, 2, 2, 2, 2.

## How the game draws facial hair

- A creator head model has facial-hair draws: ordinary meshes whose `flags1` has bit `0x100` and whose extended-component index names an entry of the Models extended table (16-byte entries, offset and count at Models+112/+116). The entries are `higeUA..higeUD` (attached to `JU_head`) and `higeDA..higeDD` (`FC_jaw`).
- The game draws such a mesh only while its component's float is 1. `main+0x32c8a4` finds the components by name through `main+0x962d30` and `main+0x962e24` stores the float, a plain store at entry `+0xa4` of the runtime component array (entries of `0xb0` bytes, array at the finder's `+0x10`, count at Models+`0x74`).
- The choice is two bits of the character record, byte `+0x57` bits 5 and 6 (creator words `UI+0x714` and `+0x718`, controller flags `+0x2bc` bits `0x20` and `0x40`). The game keeps on or off only, so the picked style number needs a file of ours (see "Saving").
- NPC heads (`fc18xxxx`) have their facial hair in a plain, always drawn mesh with a `hige` material and no component.

## The head mod (`tools/beard_mod.py`)

A loose RomFS mod (`<mods>/<id>/romfs/chr/fc/*.wimdo` and `.wismt` for the seven male heads, plus `facial-hair-styles.txt` with the style counts and the fit manifest). The mod folder needs a `romfs-enabled.txt` that names it. It reads the player's own extracted game files and keeps nothing from the game in the repository. Python 3.14 or newer (the archive uses zstd), numpy and scipy. `python tools/beard_mod.py --romfs <extracted romfs> --out <mods>/<id>`.

Each head gets one component per style, `higeU<n>` and `higeD<n>`. On the donor's own head a style is an alias: a second mesh entry on the same buffers and material. On every other head the donor's draw is added:

- **Files.** New vertex buffers (weight words rebased, the donor's weight entries appended with the bone bytes mapped by name), new index buffers, the Models index-buffer count raised (the game sizes per-index-buffer arrays from it), the vertex region grown in `0x1000` steps with the shader and low-resolution texture entries shifted, and both copies of the streaming block patched (wimdo and the wismt header). Every mesh needs an index buffer of its own: two meshes on one buffer crashed the head load (`main+0x99f500`).
- **Material.** The recipient gets one new material per donor material, a copy of its eyebrow material (`mayu*`, whose shader takes the hair colour; face 6 has none and copies its beard material) with the donor's textures. The donor's small texture is appended to the recipient's low-resolution region and three tables grow (full-size texture indexes, low-resolution textures, chr texture names); the streaming block in the wimdo is longer than its copy in the wismt header, so the whole block stays where it is and only those tables move to the end. The draw keeps the donor's texture coordinates, so it looks like the donor's own beard, with the donor's fixed colour (the game's beards have no colour option).
- **Laying a shape on another face** (`transplant`). The faces differ, so every vertex is placed by a smooth field (a thin-plate spline through the original places) at the distance from the skin it had on the donor plus 1.2 mm (`--wrap`, `--smooth`), then moved at most 6 mm along the skin normal to that distance (`--smooth-fix`). Triangles are cut into 16 first (`--subdivide 2`) so the shape follows the curve of the skin; the mod grows to about 500 KB per head. Vertices whose triangle dips under the skin are lifted (`--wrap-clear`).
- **Height.** A mustache moves by the difference of the two faces' mouth heights (`MOUTH`). A beard hangs from the lower lip and ends on the chin: it is stretched between the chin tip and the lower lip of the recipient (`chin_front`, `MOUTH_B`, `--beard-shrink 0.98`). The rear 4 mm of every beard is cut (`--end-trim`).
- **Strip beards.** The rear end of beards 1, 2 and 6 would stand straight out behind the jaw; it is lifted up the jaw by up to 14 mm along a smooth ramp and put back on the skin (`--rear-rise`).
- **Goatee.** The NPC goatee loses the triangles on skin that faces straight down and every piece but the largest (`GOATEE_CUT`).
- **NPC full beard.** Its own texture is only the thin edge of a beard (2 percent opaque); the body is painted into that NPC's face texture. The shape wears the beard material of face 5, and every vertex takes the texture coordinate of the nearest point of face 5's beard mesh (`uv_transfer`), anchored at the chin tip, so the strands run along the jaw.
- **Fit manifest.** One line per numbered style mesh (`mesh <head> <U|D><n> ...`) tells the runtime where to find the vertices for Modify.

## Runtime hooks (`recomp/avatar_beard.py`, `runtime/avatar_beard.c`)

- **Components** (`avatar_beard_component`, entry of `main+0x962e24`). For the creator's avatar the numbered component of the picked (or hovered) item is on and every other `hige*` component, the game's own names included, is off. The sweep runs whenever the game sets one of its own components, not per draw, and also for heads the game builds fresh (the Base Selection avatar), because numbered components start at 1 and the game never sets them. Any other avatar keeps the game's behaviour with the numbered components off.
- **Grids.** The grid builder (`main+0x76dd90`) fills a vector of item ids (two for these grids) and loops over it. After the `ldp` that loads the vector's begin and end the end is moved so the loop runs once per style; an item past the vector gets the second id. The cursor, scroll and check mark work as for the hair grid. The pick handler (`main+0x778b90`) stores the item in `UI+0x714` or `+0x718`; the record loader (`main+0x769ee0`, run by every apply) collapses it to 0 or 1, so the UI update hook writes the picked item back on every update, which keeps the check mark and the cursor on it.
- **Preview.** The UI update hook (`avatar_beard_tick`) reads the grid cursor while a Mustache or Beard grid has the focus (`UI+0x758`) and, when the item the avatar should draw changes, sets bit 2 of the controller's dirty word (`+0x2c0`) so the loop runs again. The controller is `[[[ui+0x69b30]+0x28]+0x7e8]`. A new controller (after a hairstyle change) counts as a change. A record loaded while the cursor is on an item is a preview, not another avatar.
- **Faces and presets.** A record that arrives after the preset was chosen keeps the picks; one that differs in more than 6 bytes with no sidecar line gets the face's own styles when the record says "on".

## Saving

`<profile>/facial-hair.txt`: one line `<hash> <Mustache> <Beard> <face>` per avatar (the first line is `xcx-facial-hair-sidecar 2`; a file with the older first line `... 1`, whose lines have no face, is still read, and a line learns its face the next time the creator loads its record). The key is an FNV-1a hash of the avatar record (the `0x94` bytes at `UI+0xac`) without the two on/off bits. It is written when an item is picked and when the record changes by a few bytes while a style is on, and read when the creator loads a different record (a preset, a saved avatar). A record that says "on" with no line gets the face's own style (faces 3 to 6) or style 1. Everything resets when the creator goes back to the base selection.

The face (0 to 6, the creator's base face, which is also the head file in `head_names`) is there for the field: the game's own record of the player does not say which of the seven head files its model wears in a way the runtime knows, so the creator writes it down. Limits: two avatars whose records differ only in the two bits share a line; the file keeps the last 512 lines; there is no record field to hold the number.

## In the field

The game keeps the player's avatar record in its game data object (the pointer at `main+0x1DC1408`, the same one `runtime/mod_state.c` reads), `0xf8` bytes in: the name first, then the `0x94` byte layout the creator edits. `field_styles` hashes it like the creator's record and looks the hash up in the sidecar. Only the player's own models take the picks. Every model the game builds has a holder record (the controller's address, the word `0x0000010100000008`, and 96 bytes before it a pointer to the request object the model was built from: its first word is the vtable at `main+0x1c4a368`, the model's name sits inline at `+0x20`). The player on foot is built as `myAvatar` and in a Skell's cockpit as `cockpit_myAvatar`; a party member is `presetpc0011`, a hired avatar has a name of its own. Nothing points from the controller to its holder, so `model_is_players` looks for the controller's address once, keeps the holder, and reads the name through it every time after. The search reads one word per 4 KiB block of the game's memory pool (the holder's controller word is at offset `0xb28` of its block, below `0x400000000`; a few milliseconds), because a read of every word took 100 to 200 ms and a read of the mapped GPU memory above the pool from another thread than the game's crashed the host. A controller without a holder is searched for again every 6 ticks, up to 40 times, then left alone. The hair fit of the field asks the same question (docs/character-creator.md, "Fit in the field"). When the model is the player's, has numbered `hige` components (a head from the mod) and the sidecar knows the record, the component hook sets the numbered components to the picks, as in the creator. Any other model, a hired avatar on the same head file included, keeps the sweep's zeros, and a record the sidecar does not know leaves the game's own components alone. `XCX_BEARD_OWN_NAME` (a test key) replaces the name that counts as the player's, to check that another name is left alone.

Checked from a new game, by script: Hair tab, Beard 5, Confirm, Finish, Start. The record in the game data then hashes to the key the creator wrote to the sidecar (`7f039d88b8344190`, `XCX_BEARD_TRACE=1` logs both), and the avatar in the opening cutscene wears the beard. Also checked with a copy of the template save and a hand-written sidecar line: the sweep sets Mustache 3 and Beard 6.

### The fit in the field

The player's model wears the picked styles on the same head file as the creator's, so the creator's fit values are put on the model's copy of the vertex stream. `field_fit_publish` (from the component hook, which knows the model is the player's and what the sidecar says) notes the face (from the sidecar line), the picks and the controller; `avatar_beard_field_update`, called once per presented frame from `rt_frame_presented` (`runtime/boot.c`), does the work a few times a second: it finds the head's vertex stream with the creator's scan (`fit_locate`), drops copies that were freed (`field_copies`), and writes the values of the picked styles (`fit_apply_style`). It writes again when the request changes (another controller after a zone change or a Skell, other picks) or after a scan found the stream afresh, and looks again when no copy is left. The values are the ones of `facial-hair-fit.txt` (per face, kind and style), so what the player set for this face and style in the creator is what the field wears, and they stay after a restart because the file does. Two avatars of the same face with the same style share the values, in the creator as in the field. In a session where the creator changed the fit and the game then starts (a new game), the head's stream in memory already carries the creator's values, so the opening cutscene looks fitted with or without this step (a control run with the step off showed it too); the step is what makes it hold after a restart. A sidecar line without a face (written by the earlier version) gets no fit until the creator has loaded the record once; the field then keeps the built-in placement. The scan reads the whole heap on a helper thread and the game frees and commits memory while it runs (a loading screen most of all): the scan checks each megabyte against the memory state right before it reads it. (The first version listed the committed runs once and read them afterwards, and the host crashed in that read in two of two field runs at the first load.)

## Icons

Every item of the two grids shows its own picture, drawn by the game. The item's picture is a cell of the game's hair icon sheet (male sheet 1664 x 416, BC7, 64 cells of 104 texels, level 1 at 52). The route:

- A style item gets a virtual row id (`VROW` `0x4000`, `+0x100` for beards, plus the style number) where the grid's two ways of getting an id meet (`main+0x76e230` mustache, `main+0x76e420` beard). The icon kind after the pair table (`main+0x5ac3d0`) is set to 5, so the item setter (`main+0x5ac2b0`) takes the hair route; the `IconID` reader (`main+0x546798`) answers the virtual row (`avatar_beard_iconid`) and the cell lookup (`main+0x546aec`) answers the cell (`avatar_beard_iconno`). Kind 0 draws nothing (the cell pane has sub-panes for kinds 1 to 11).
- The sheet has five blank cells (59 to 63), and the last one holds the story characters' hairstyle icons (docs/character-creator.md, "One list"); the 12 styles are painted together into the other four and eight hair icons borrowed from the end of the sheet (58 down to 51, 50 when the worn hairstyle's is among them; never the worn hairstyle's). Painting both grids at once means the grid that is fading out shows no stray hairstyles. `avatar_icon_patch` (called from the sheet's upload in `runtime/vk_texture.c`) calls `avatar_beard_icon_paint`, which resamples the picture to the cell and encodes BC7 mode 6. The sheet is uploaded again when its generation changes, and the borrowed cells show hair again when the hair grid is built.
- The Mustache and Beard rows of the category list (and the Modify row when it edits one of them) show the picked style's picture. Their items ask for a row of `MNU_AvrIconMoustacheList` or `MNU_AvrIconBeardList` (two cells each, 208 x 104 textures of their own); `avatar_beard_cat_items` points both rows at the second cell and `avatar_beard_thumb_paint` paints it. The two sheets are told apart by the hash of the sheet as uploaded.
- The pictures are a file, `<profile>/facial-hair-icons.bin`: `XFIC`, tile size, columns (4 mustaches then 8 beards), rows (faces 0 to 6), then one RGBA atlas (8 bits, sRGB). A file with fewer than 12 columns is refused. It is made on the player's machine from pictures of their own game and never shipped; the tools repository's `scenarios/facial_hair_icons.py` makes it. The pictures show the preset's own skin and hair colour. Without the file every item keeps the game's icon with the style's number on it, drawn by the host overlay (`beard_labels_draw` in `runtime/ui/menu.cpp`), which is the only overlay left here: it is a fallback and can go when numbers have a native route.

## Modify

The Modify row edits the Mustache or Beard style picked last; after a hairstyle is picked it edits the hair again. The window is the hair's (Scale, Left / right, Up / down, Back / forward, Tilt, same buttons). A facial-hair style has no bones of its own, so its vertices are moved instead of rewriting a bind:

1. The runtime finds the head's vertex stream in guest memory: a background thread walks the committed heap (about 2 GiB, 0.4 s, once per head) for the manifest's first vertex and checks the last vertex and every other style mesh at their offsets. Every range that is read must lie in one committed run (`range_readable`).
2. The stream exists in several copies; the originals of every vertex are kept from a copy that still has the file's bytes, so a head that loads again is found again by its weight words and texture coordinates and gets its values back.
3. The values (scale, shifts, tilt about the left / right axis through the middle of the style) become new positions, normals and tangents from the originals; the page's write tracking carries them to the GPU. Writes happen on the UI update.
4. The values are kept per face, kind and style in `<profile>/facial-hair-fit.txt` (written a second after the last change). They are not versioned: clear the file when the mod changes. `runtime/avatar_beard_fits.inc` holds built-in start values and is empty, because the base placement is right on every face.

## Settings and tests

- `XCX_BEARD_STYLES=<mustaches>,<beards>` overrides the counts of `facial-hair-styles.txt` (`0` turns the feature off); `XCX_HAIR_BEARDS=0|1` forces the tabs off or on (on by itself while a mod provides `chr/fc/fc111002.wimdo`).
- Test keys (need the test hooks): `XCX_BEARD_TRACE=1` logs the hooks and the icon painting, `XCX_BEARD_FITTEST` gives every shown style Modify values, `XCX_BEARD_SHOT=<name>` photographs after each style change, `XCX_BEARD_PERF=1` logs the hooks' time (about 1 microsecond per UI update).
- The test bench lives in the tools repository (`scenarios/creator_shots.py`, `facial_hair_borrowed.py`, `facial_hair_icons.py`): a game that starts in the creator with a frame-numbered input script and a mod folder. The first start of a slot has no shader cache, so the avatar appears late (about frame 7500). The creator's model turns in jumps with the right stick, and the camera differs between runs, so compare pictures by view, not by angle.

## Limits and open points

- A borrowed style is the donor's geometry with the donor's material: only a face's own styles look exactly like the game's real facial hair. Behind the jaw, where the skin faces down, a short dark flat edge of a beard can show from low side angles (beards 3 and 5 on some faces); cutting it leaves holes, so it stays.
- The field's fit comes from a scan of the heap for the head's vertex stream. If the game keeps no copy of it in memory the styles stay at the built-in fit; the log says `the vertex stream of face N is gone` or `0 stream copies found`.
- With the mod on the frame rate fell over several minutes of the creator scene in one measurement (198 to 175 fps); the hooks' own time cannot explain it and the cause is not found.
- The creator's hover loads preview records with different bytes; the sidecar and the picks survive them (`avatar_beard_loaded`).
- Other things tried and dropped: `--material auto` (the head's own beard material: a washed-out smear), spreading one beard texture over a borrowed shape (zigzag weave, folded strips on the NPC full beard), one flat texture coordinate (a plate), skin weights copied from the nearest skin vertex (no change), overlays for the pictures (the game's own icon shows under them whenever the game fades or covers a cell). The research that led here is in the tools repository's `database/facial-hair/`.
