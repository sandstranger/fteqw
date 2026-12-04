# Counter-Strike (FreeCS) for this engine

Counter-Strike 1.5 game logic written in QuakeC on Nuclide, with the Half-Life base it is built on.
Both are by Marco "eukara" Cawthorne, ISC licence (each package carries its `LICENSE-*.txt`).
Started with `-cstrike` (engine/common/fs.c): base game `valve`, game `cstrike`. Nothing is downloaded for it.

| Package | What | Source |
|---|---|---|
| `valve/radtherapy.pk3` | Rad-Therapy (formerly FreeHL): the Half-Life base, menu (`menu.dat`), fonts, gfx, decls, particles | github.com/eukara/freehl `041a3fd` (2025-10-12) |
| `cstrike/freecs.pk3` | FreeCS ("Tactical Retreat"): server and client game code, HUD, decls, bot waypoints | github.com/eukara/freecs `79893de` (2025-10-12) |

Both were built against the same Nuclide on the same day. The `.dat` files are the prebuilt ones from those
commits: their QuakeC sources need the Nuclide SDK, which is not here. `make_pk3.py` makes the packages from
the two checkouts (`make_pk3.py <freehl> <freecs> <output dir>`); the same commits give the same bytes.

## Install

The app ships both packages in its assets (`game_files/FTEQW/`), which land in the engine's home directory
(`-homedir`): its `valve/` and `cstrike/` sit above the player's own data in the Half-Life directory:

- `valve/` - Half-Life's original `valve` directory (pak0.pak, gfx.wad, ...);
- `cstrike/` - Counter-Strike's original `cstrike` directory (1.5 is what FreeCS targets; Steam's 1.6 data
  mostly works, but upstream does not take bug reports made with it).

The engine is started with `-basedir <Half-Life directory> -cstrike`.

## Left out of the upstream trees

- `src/`, `img/`, `Documentation/`, install scripts, `icon.ico`, the GIMP sources `maps/*.xcf` (25 MB) and the
  unused large map previews `maps/*_src.jpg`. Nothing in the progs refers to them.
- Rad-Therapy's `glsl/` replacements of the engine's own programs: `default2d`, `defaultfill`,
  `defaultadditivesprite`, `defaultskin`, `defaultskybox`, `defaultsprite`, `defaultwall`, `defaultwarp`,
  `wireframe`. A program found in the game data replaces the built-in one, and a failed compile is not
  replaced by anything. On GLES they are compiled as GLSL ES 3.00 (or 1.00), and `defaultwall`,
  `defaultskin`, `defaultsprite`, `defaultskybox` and `wireframe` do not compile there: their `!!cvardf`
  constants come in as ints and are compared with floats (`gl_ldr == 1.0`), floats are divided by
  `textureSize()`, `mod()` takes an int. Checked with glslang against the engine's own preamble. All nine are
  older copies of upstream FTE's built-ins and lack this fork's GLES work (mediump varyings, `DECLAMP`,
  auto-exposure in additive sprites). Lost with them: Rad-Therapy's look switches `gl_ldr`, `gl_mono`,
  `gl_kdither`, `gl_stipplealpha`, `gl_affinemodels`, `gl_halflambert`, `r_waterRipples`, `r_waterLit`.
- Kept: `glsl/postproc_software.glsl`, `postproc_unreal.glsl`, `postproc_voodoo.glsl` (the menu's picture styles):
  the engine has no programs of those names, and they compile as GLSL ES 3.00.

## Changed

- `cstrike/default_cstrike.cfg`: CS 1.6's default keys FreeCS leaves unbound are added (`n` nightvision,
  `z`/`x`/`c` radio menus); the app's on-screen buttons send them.

## Engine changes made for it

- `engine/common/fs.c`: the `-cstrike` game mode.
- `engine/client/pr_csqc.c` (`CSQC_KeyPress`): a touch the CSQC does not take while it shows a cursor is given
  to it again as mouse1, after moving its cursor to the finger. Nuclide's VGUI (buy and team menus) knows only
  the mouse; menuqc already had this.
- `engine/client/pr_menu.c`: `rotatevectorsbyangle` for menuqc. Rad-Therapy's menu calls it, and a missing
  builtin stops the whole menu ("Menu is not compatible").

Every builtin the six progs (FreeCS `progs.dat`, `csprogs.dat`, `hud.dat`; Rad-Therapy `menu.dat`, `progs.dat`,
`csprogs.dat`) declare was checked against the engine's tables; apart from the one above, those it lacks are
never called.
