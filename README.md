# Terraria Wii

A vibecoded version of Terraria 1.0.6.1 for the Wii (work in progress).

In the code it's still called TerraView. On the SD card its folder is `apps/TerrariaWii`. If you have the older `apps/TerraView`, the game renames it when it starts, and your saves stay in it.

Play your PC worlds and characters on a Wii or in Dolphin. You can make new worlds with the game's own world generator, mine, build, craft, fight, use town NPCs and their shops, and save. You can also play worlds from the old phone version after converting them.

**This repository doesn't contain Terraria.** It has only TerraView's own code and the tools that convert the game. You need your own copy of **Terraria 1.0.6.1** (the PC version). `setup.py` reads it and makes the game's parts on your computer: its code (converted to C), pictures, sounds and music. Those files are Re-Logic's, so don't upload or share them, or a built `boot.dol`.

## Easy install (Windows)

1. Download `TerrariaWiiSetup.exe` from the [Releases](../../releases) page and run it. It isn't signed, so Windows may show a blue "Windows protected your PC" box: choose **More info**, then **Run anyway**.
2. Choose your Terraria 1.0.6.1 folder, and your SD card (or Dolphin's SD card folder).
3. Wait a few minutes. Everything it needs is built in. Worlds, characters and settings already there are kept.

To fill in the "Install to" box for you, the installer checks for an SD card with an `apps` folder and reads the SD folder setting in Dolphin's `Dolphin.ini`. You can change the box to anything. Apart from that it only reads the folders you choose.

Just for fun: put a `pickaxe.png` of your own next to the installer, and the Demolitionist digs with it.

The installer has nothing from Terraria in it: it does the steps below for you, using your copy. The rest of this page is for Linux, macOS, or doing it by hand. (`installer/` shows how it's put together.)

## What you need

| | Windows | Linux | macOS |
|---|---|---|---|
| Terraria 1.0.6.1 | `Terraria.exe` and its `Content` folder | same | same |
| Python 3.9+ | python.org | your package manager | python.org or Homebrew |
| Python packages | `pip install numpy pillow dnfile dncil` | same | same |
| Node.js 18+ | nodejs.org | your package manager | nodejs.org or Homebrew |
| ffmpeg (for music) | ffmpeg.org, on your PATH | your package manager | Homebrew |
| devkitPro (devkitPPC + libogc) | devkitPro installer | `dkp-pacman -S wii-dev` | `dkp-pacman -S wii-dev` |

You need Terraria **1.0.6.1** specifically. Its `Terraria.exe` has MD5 `725a67e5cd554c2138a761c4178c88e5`, and setup warns you if yours is different. Other versions won't convert correctly.

## Making the game files

From this folder:

```
python3 setup.py --terraria "path/to/Terraria"
```

(On Windows, use `py setup.py ...` or `python setup.py ...`.) The `--terraria` folder is the one with `Terraria.exe` and `Content` in it.

Setup takes a couple of minutes. It makes:

- `source/*_gen.c`, `source/*_gen.h` and `source/worldgen_tables.c`: the game's code converted to C (block shapes, the world generator, NPCs, items, recipes)
- `sd/apps/TerrariaWii/`: `terraview.pak`, `armor.pak`, `menu.pak`, `sounds.pak` and `music/`

Optional extras:

| Option | What it adds |
|---|---|
| `--console "folder"` | The console edition's look: inventory, crafting menus, font and cursor. The folder must contain the TerrariaOGC (Xbox 360) decompilation and the 360 version's Content. The folder with `TerrariaOGC.exe` works too, if it's still inside the full TerrariaOGC project: the `.cs` files are looked for in the folders around it. Setup searches for `_sheetSprites.cs`, `FontSmall.cs`, `Recipe.cs`, `_sheetsprites.tga`, `cursor.tga`, `small.dds` and `small2.dds`. You can switch between the two looks in the pause menu. |
| `--wiiu-font "file.tga"` | The Wii U edition's own button icons instead of the included ones, cut from the Wii U edition's bold font texture (a Cemu texture dump). Needs `--console`. |
| `--zapinator "Item_126.xnb"` | The picture for the test Zapinator, from Terraria 1.0.0.0's `Content/Images`. |
| `--no-music` | Skip the music. |
| `--build` | Also run `make` and copy the result into `sd/apps/TerrariaWii/boot.dol`. Needs devkitPPC in this shell. |

## Building

Once setup has run:

- **Linux and macOS:** run `make` in this folder, with `DEVKITPPC` set. Or run setup with `--build`.
- **Windows:** open the **devkitPro MSYS2** shell (from the Start menu, installed with devkitPro). Go to this folder, for example `cd /c/Users/you/TerraView`, and run `make`.

You get `TerraView.dol`. Copy it into `sd/apps/TerrariaWii/` as `boot.dol`.

## Playing

- **Wii:** copy `sd/apps/TerrariaWii` to `apps/TerrariaWii` on your SD card, then launch it from the Homebrew Channel.
- **Dolphin:** either drag `TerraView.dol` into Dolphin, or put the files in Dolphin's SD card folder (Config → Wii → SD Card) under `apps/TerrariaWii`.

Your PC worlds (`.wld`) go in `apps/TerrariaWii/worlds/` and characters (`.plr`) in `apps/TerrariaWii/players/`. You can also make new ones in the game.

Phone worlds: run `python3 tools/mobile/mobile2wld.py in.world out.wld`. The phone version has newer blocks and items, which are changed to their closest 1.0.6.1 equivalents.

### Controls

- **Wii Remote:** point at the screen.
  - B: use item. A: jump.
  - + and −: change hotbar slot. 1: inventory. 2: zoom.
  - Nunchuk C or D-pad Up: open chests and doors, talk to NPCs.
  - HOME: pause menu.
- **GameCube controller:** B: use item. A: jump. L and R: hotbar slot. Y: inventory. X: open, talk. Z: zoom. Start: pause menu. The C-stick aims.
- **Classic Controller (and Pro):** ZR or B: use item. A or ZL: jump. L and R: hotbar slot. Y: inventory. X: open, talk. − (Select): zoom. + (Start) or HOME: pause menu. The right stick aims.
- **Talking to an NPC:** A picks their option (Shop, Help, Heal...). B closes.

### Settings worth knowing

- **Picture → TV: 240p** is for CRT TVs: a real 240-line signal, where each pixel of the art is one scanline. If your TV can't show it, wait 12 seconds and the normal picture comes back. If you kept it by mistake, hold B while the game starts.
- **Picture → Filter** gives flat screens scanlines, or a CRT look with a curved screen.
- **Dev Options** adds a free camera, skipping to day or night, boss tests and coordinates to the pause menu.

## How it works (for the curious)

- `tools/il2c.py`, `il2c_gen.py` and `il2c_npc.py` read the game's .NET code (IL) straight from `Terraria.exe` and write equivalent C. This means block shapes, the world generator and NPC behaviour match the PC game exactly. For example, the same seed gives the same world.
- `tools/items2c.py` and `recipes2c.py` pull out the item and recipe tables.
- `tools/xnb2png.mjs` reads the game's XNB pictures and fonts. `make_pak.py` and `make_menu_pack.py` turn them into Wii textures (RGB5A3, 4×4 tiles).
- `source/` is TerraView itself: drawing with the Wii's GX chip, input, menus, saving, and the parts of the game rewritten by hand (the player, combat, lighting and the inventory).

## Credits

- Terraria is made by Re-Logic. Terraria Wii is a fan project, not affiliated with or endorsed by Re-Logic.
- Terraria, its name, logo, art, music and sounds are by [Re-Logic](https://re-logic.com) and belong to them. This is an unofficial fan project, not affiliated with or endorsed by Re-Logic. None of their files are included: setup reads your own copy, and the pictures in the installer's window come from it too. If you like this, buy [Terraria](https://terraria.org).
- The controller button icons are from [Input Prompts](https://kenney.nl/assets/input-prompts) by Kenney (public domain, CC0).
- The installer's icon is from [Twemoji](https://github.com/jdecked/twemoji) (CC BY 4.0) and its fonts are [Jersey 10 and 15](https://github.com/scfried/soft-type-jersey) (OFL).
- The optional console look comes from [TerrariaOGC](https://github.com/PPrism/TerrariaOGC) by PPrism, a decompilation of the Xbox 360 / PS3 version. None of its files are included here; setup reads your own copy.
- Built with devkitPro, libogc and libfat.
- The XNB reader is the [xnb](https://www.npmjs.com/package/xnb) npm package.
