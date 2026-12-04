# Nazi Zombies: Portable for this engine

Nazi Zombies: Portable (NZ:P) by the NZ:P Team: game code GPL-2.0, assets CC-BY-SA 4.0 with the third-party
attributions in the package's `licenses/`. Started with `-nzp` (engine/common/fs.c): game `nzp`, main config
`nzportable.cfg`, protocol name `NZP-REBOOT` (as nzp-team/fteqw's). Nothing is downloaded for it.

## The packages

The NZ:P Team's last FTE build: their web port, github.com/nzp-team/nzp-team.github.io `7f04e06` (2026-09-03).
NZ:P 2.0 runs on its own engine (Vril) since; its current releases and nzp-team/quakec no longer target FTE.

| File | What | git blob |
|---|---|---|
| `nzp/game.pk3` | maps, models, sounds, textures, menus, `default.cfg`, `nzportable.cfg` (94 MB) | `3b5f231c44c7` |
| `nzp/progs.pk3` | `qwprogs.dat`, `csprogs.dat`, `menu.dat` built for FTE (2026-09-02) | `ea58555f8681` |

Both are used as they are, byte for byte. The app ships them in its assets (`game_files/FTEQW/nzp/`), which land in
the engine's home directory; the launcher passes that directory as `-basedir` too. To update: take both files of
one commit of that repository.

The program files in `game.pk3`'s `shaders/` (`mg_ammo`, `outline`, `splat`, `splat2`) are not used by anything in
it (no material or progs names them); they are not GLSL ES clean either. Nothing in it replaces the engine's own
programs.

## Engine changes it needs

nzp-team/fteqw changed FTE for it. Those its gamecode depends on are taken in, for it only (`FS_GameIsNZP`, true for
any manifest of game `nzp`):

- `client/cl_main.c` (`CL_Fog_NZP`): its maps and gamecode (`zoning_core.qc`) give dQuake's fog: start and end
  distances, 0-255 colours. Its numbers, as nzp-team/fteqw turns them into FTE's density and colour.
- `common/pr_bgcmd.c` (`QC_FixFileName`): its csqc writes `scripts/<model>.shader` for its alpha-tested models;
  QC writes go to `data/` otherwise, where the engine never reads shaders.
- `client/cl_ents.c`: `EF_FULLBRIGHT` draws fullbright (the dogs' spawn lightning).
- `common/cmd.c`: `saveconfig` from its menu (menuqc's localcmd is insecure, Patch 483 refuses it);
  and its own `default.cfg` is kept: with none of the files `M_GameType` knows it counts as quake, and the app's
  quake binds would replace its binds and cvars.
- `gl/gl_font.c`: `gfx/charset` is its console font (it has no `gfx.wad`).

Left out: the paths of TE_LIGHTNING1/2's bolt models (nzp-team/quakec's sources send no such effect), and changes to console
messages, the chat line's place, sdl input and the master server.

Every builtin its three progs declare was checked against the engine's tables: the ones it calls are there. Its
`qwprogs.dat` and `menu.dat` are stripped of names, so they bind by number only.
