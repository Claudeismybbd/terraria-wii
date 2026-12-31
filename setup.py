#!/usr/bin/env python3
"""TerraView setup: makes the game-derived parts of TerraView from YOUR OWN copy of Terraria 1.0.6.1.

TerraView's repository only holds its own code. Everything that comes from the game (its code,
converted to C, its pictures, sounds and music) is made here, on your computer, from your files:

    python3 setup.py --terraria "<folder with Terraria.exe and Content>"

Optional extras:
    --console  "<folder>"   the console edition's look (Xbox 360 / TerrariaOGC files, see README)
    --wiiu-font "<file>"    the Wii U edition's own button icons, from its bold font texture dump (.tga)
    --zapinator "<file>"    Item_126.xnb from Terraria 1.0.0.0, the picture for the test Zapinator
    --no-music              skip the music (it needs ffmpeg)
    --build                 also run `make` (needs devkitPPC) and put boot.dol on the SD folder
    --install "<folder>"    also copy the finished game to this SD card or folder (into apps/TerrariaWii)

(On Windows, the installer on the Releases page does all of this for you.)

What it makes:
    source/*_gen.c, *_gen.h, worldgen_tables.c   the game's code and tables, converted to C
    sd/apps/TerrariaWii/                           copy this folder to your SD card's apps folder
"""
import argparse
import glob
import hashlib
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(HERE, "tools")
SRC = os.path.join(HERE, "source")
WORK = os.path.join(HERE, "build_assets")
SD = os.path.join(HERE, "sd", "apps", "TerrariaWii")
EXE_MD5_1061 = "725a67e5cd554c2138a761c4178c88e5"   # Terraria.exe 1.0.6.1 (Steam)


def step(msg):
    print(f"\n== {msg}", flush=True)


def fail(msg):
    print(f"\nSetup stopped: {msg}", file=sys.stderr)
    if "--strict" in sys.argv:                       # for the Windows installer's message box
        with open(os.path.join(HERE, "error.txt"), "w", encoding="utf-16") as f:
            f.write(" ".join(str(msg).split())[:900])
    sys.exit(1)


def run(args, **kw):
    """Run a command; stop with its output if it fails."""
    r = subprocess.run(args, capture_output=True, text=True, **kw)
    if r.returncode != 0:
        print(r.stdout[-3000:], r.stderr[-3000:], sep="\n")
        name = next((a for a in args if str(a).endswith((".py", ".mjs"))), args[0])
        fail(f"{os.path.basename(str(name))} failed")
    return r.stdout


def tool(name, *args):
    """Run one of the Python tools in tools/ (they import each other, so tools/ goes on the path)."""
    env = dict(os.environ, PYTHONPATH=TOOLS)
    return run([sys.executable, "-I", "-X", "utf8", os.path.join(TOOLS, name), *map(str, args)], env=env)


def find(root, name):
    """Find a file by name (any letter case) anywhere under root."""
    for dirpath, _, files in os.walk(root):
        for f in files:
            if f.lower() == name.lower():
                return os.path.join(dirpath, f)
    return None


def check_python_modules():
    missing = []
    for mod, pkg in [("numpy", "numpy"), ("PIL", "pillow"), ("dnfile", "dnfile"), ("dncil", "dncil")]:
        try:
            __import__(mod)
        except ImportError:
            missing.append(pkg)
    if missing:
        fail("missing Python packages. Install them with:\n    "
             f"{os.path.basename(sys.executable)} -m pip install {' '.join(missing)}")


def node_tools():
    node, npm = shutil.which("node"), shutil.which("npm")
    ready = os.path.isdir(os.path.join(TOOLS, "node_modules", "xnb"))
    if not node or not (npm or ready):
        fail("Node.js is needed to read the game's .xnb pictures. Get it from https://nodejs.org")
    if not ready:
        step("Installing the XNB reader (npm install, once)")
        run([npm, "install", "--no-audit", "--no-fund"], cwd=TOOLS, shell=(os.name == "nt"))
    return node


def make_code(exe):
    step("Converting the game's code to C (block shaping, world generator, NPCs, items, recipes)")
    tool("il2c.py", exe, os.path.join(SRC, "tileframe_gen.c"))
    tool("il2c_gen.py", exe, os.path.join(SRC, "worldgen_gen.c"), os.path.join(SRC, "worldgen_gen.h"))
    tool("il2c_npc.py", exe, os.path.join(SRC, "npc_gen.c"), os.path.join(SRC, "npc_gen.h"))
    items_json = os.path.join(WORK, "items.json")
    tool("items2c.py", exe, os.path.join(SRC, "items_gen.c"), items_json)
    recipes_il = os.path.join(WORK, "recipes.il")
    with open(recipes_il, "w") as f:
        f.write(tool("ildis.py", exe, "Recipe", "SetupRecipes"))
    tool("recipes2c.py", recipes_il, items_json, os.path.join(SRC, "recipes_gen.c"))
    tool("make_tables.py", exe, os.path.join(SRC, "worldgen_tables.c"))


def make_pictures(node, content, zapinator):
    step("Reading the game's pictures and fonts")
    png = os.path.join(WORK, "png")
    os.makedirs(png, exist_ok=True)
    files = sorted(glob.glob(os.path.join(content, "Images", "*.xnb")) +
                   glob.glob(os.path.join(content, "Fonts", "*.xnb")))
    if not files:
        fail(f"no .xnb files in {content}\\Images")
    out = ""
    for i in range(0, len(files), 200):          # (keeps the command line short on Windows)
        out += run([node, os.path.join(TOOLS, "xnb2png.mjs"), png, *files[i:i + 200]], cwd=TOOLS)
    bad = [l.split()[1] for l in out.splitlines() if l.startswith("FAIL")]
    if bad:
        print(f"   could not read {len(bad)} pictures (damaged files?): {', '.join(bad)}")
    if zapinator:
        tmp = os.path.join(WORK, "zap")
        run([node, os.path.join(TOOLS, "xnb2png.mjs"), tmp, zapinator], cwd=TOOLS)
        shutil.copy(os.path.join(tmp, os.path.basename(zapinator)[:-4] + ".png"), os.path.join(png, "Item_382.png"))
    return png


def make_paks(png):
    step("Packing pictures for the Wii (terraview.pak, armor.pak, menu.pak)")
    tool("make_pak.py", png, os.path.join(SD, "terraview.pak"), png)
    tool("make_pak.py", "--armor", png, os.path.join(SD, "armor.pak"))
    tool("make_tex_sizes.py", png, SRC)
    tool("make_menu_pack.py", png, png, os.path.join(SD, "menu.pak"),
         os.path.join(SRC, "menu_font_gen.c"), os.path.join(SRC, "menu_pak_gen.c"))
    logo = os.path.join(png, "Logo.png")
    if os.path.exists(logo):
        tool("make_icon.py", logo, os.path.join(SD, "icon.png"))     # the Homebrew Channel's banner


def make_sounds(content, music):
    step("Packing sound effects (sounds.pak)")
    tool("make_sfx.py", os.path.join(content, "Sounds"), os.path.join(SD, "sounds.pak"))
    if not music:
        return
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        print("   ffmpeg not found: skipping the music (get it from https://ffmpeg.org and run setup again)")
        return
    step("Converting the music (8 tracks, takes a minute)")
    wav = os.path.join(WORK, "music")
    os.makedirs(wav, exist_ok=True)
    tool("xwb2wma.py", os.path.join(content, "Wave Bank.xwb"), wav)
    os.makedirs(os.path.join(SD, "music"), exist_ok=True)
    for i in range(8):        # waves 0..7, in the wave bank's order (sound.c knows which track is which); no ID3 tag or Xing frame so it loops cleanly
        run([ffmpeg, "-v", "error", "-y", "-i", os.path.join(wav, f"track{i}.xwma"), "-c:a", "libmp3lame",
             "-b:a", "96k", "-ar", "44100", "-id3v2_version", "0", "-write_xing", "0", "-map_metadata", "-1",
             os.path.join(SD, "music", f"music_{i + 1}.mp3")])


def find_console(folder):
    """The files the console look is made from: under folder, or in the TerrariaOGC folder around it
    (the folder with TerrariaOGC.exe has the pictures, but the .cs files are a few folders up)."""
    if not folder:
        return {}
    names = ["_sheetSprites.cs", "FontSmall.cs", "Recipe.cs", "_sheetsprites.tga", "cursor.tga", "small.dds", "small2.dds"]
    found = {n: find(folder, n) for n in names}
    at = os.path.abspath(folder)
    for _ in range(6):                               # the project's main folder, if this is a part of it
        if os.path.exists(os.path.join(at, "TerrariaOGC.sln")):
            found = {n: p or find(at, n) for n, p in found.items()}
            break
        at = os.path.dirname(at)
    missing = [n for n, p in found.items() if not p]
    if missing:
        more = f" (and {len(missing) - 1} more)" if len(missing) > 1 else ""
        fail("For the Xbox 360 menus, choose the main TerrariaOGC folder, or leave that box empty. "
             f"The one you chose is missing {missing[0]}{more}.")
    return found


def make_console(found, wiiu_font):
    """The console edition's look: ui_console.pak, its fonts (font_gen.c) and crafting rows."""
    if not found:
        stub_console()
        return
    step("Making the console look (ui_console.pak)")
    pak = os.path.join(SD, "ui_console.pak")
    tool("make_ui_pack.py", found["_sheetSprites.cs"], found["_sheetsprites.tga"], found["cursor.tga"],
         os.path.dirname(found["small.dds"]), found["FontSmall.cs"], pak, os.path.join(SRC, "font_gen.c"))
    tool("make_recipe_cats.py", found["Recipe.cs"], SRC)
    tool("add_kenney_icons.py", pak, pak, os.path.join(TOOLS, "pak_add.py"))
    if wiiu_font:
        tool("add_button_icons.py", wiiu_font, pak, pak, os.path.join(TOOLS, "pak_add.py"))


def stub_console():
    """Without the console files: empty tables, so TerraView builds and uses the PC look only."""
    with open(os.path.join(SRC, "font_gen.c"), "w") as f:
        f.write("// No console files given to setup.py: empty font tables (the PC look is used).\n"
                '#include "font_gen.h"\nconst TVFont font_small, font_small2;\n')
    recipes = open(os.path.join(SRC, "recipes_gen.c")).read().count("\n\t{ ")
    with open(os.path.join(SRC, "recipe_cat_gen.c"), "w") as f:
        f.write("// No console files given to setup.py: every recipe in the first crafting row.\n"
                '#include "craft.h"\n\nconst unsigned char recipe_cat[][2] = {\n' + "\t{ 0, 0 },\n" * max(recipes, 1) + "};\n")


def build(toolchain):
    if toolchain:                                    # the Windows installer brings its own compiler
        step("Building the game for the Wii (this is the longest part)")
        r = subprocess.run([sys.executable, "-I", "-X", "utf8", "-u", os.path.join(TOOLS, "build_dol.py"),
                            toolchain, HERE, os.path.join(SD, "boot.dol")])
        if r.returncode != 0:
            fail("the build failed")
        return
    step("Building boot.dol with devkitPPC")
    make = shutil.which("make")
    if not make or not os.environ.get("DEVKITPPC"):
        fail("devkitPPC isn't set up here (see README: Building). The files are ready; run `make` yourself.")
    out = subprocess.run([make], cwd=HERE)
    if out.returncode != 0:
        fail("make failed")
    shutil.copy(os.path.join(HERE, "TerraView.dol"), os.path.join(SD, "boot.dol"))


def install(folder):
    """Copy the game to an SD card or folder. Worlds, characters and settings there are left alone."""
    folder = os.path.abspath(folder)
    up = os.path.dirname(folder)                     # (someone may pick .../apps or .../apps/TerrariaWii itself)
    if os.path.basename(folder).lower() in ("terrariawii", "terraview") and os.path.basename(up).lower() == "apps":
        folder = up
    if os.path.basename(folder).lower() == "apps":
        folder = os.path.dirname(folder)
    to = os.path.join(folder, "apps", "TerrariaWii")
    old = os.path.join(folder, "apps", "TerraView")  # its name before: renamed, with the saves in it
    step(f"Copying the game to {to}")
    try:
        if os.path.isdir(old) and not os.path.exists(to):
            os.rename(old, to)
        for d in ("worlds", "players", "music"):
            os.makedirs(os.path.join(to, d), exist_ok=True)
        for dirpath, _, files in os.walk(SD):
            rel = os.path.relpath(dirpath, SD)
            if rel.split(os.sep)[0] in ("worlds", "players"):
                continue
            for f in files:
                if f != "settings.txt":
                    shutil.copyfile(os.path.join(dirpath, f), os.path.join(to, rel, f))
    except OSError as e:
        fail(f"The game couldn't be copied to your folder ({e.strerror or e}). Is the card full, locked, or in use by Dolphin?")


def main():
    ap = argparse.ArgumentParser(description="Make TerraView's game files from your own Terraria 1.0.6.1.")
    ap.add_argument("--terraria", required=True, help="folder with Terraria.exe and Content (Terraria 1.0.6.1)")
    ap.add_argument("--console", help="folder with the console edition's files (optional)")
    ap.add_argument("--wiiu-font", help="Wii U bold font texture dump, for button icons (optional)")
    ap.add_argument("--zapinator", help="Item_126.xnb from Terraria 1.0.0.0 (optional)")
    ap.add_argument("--no-music", action="store_true", help="skip the music")
    ap.add_argument("--build", action="store_true", help="also build boot.dol (needs devkitPPC)")
    ap.add_argument("--toolchain", help=argparse.SUPPRESS)
    ap.add_argument("--install", help="SD card or folder to copy the finished game to (into apps/TerrariaWii)")
    ap.add_argument("--strict", action="store_true", help="stop if Terraria.exe isn't version 1.0.6.1")
    a = ap.parse_args()

    exe = find(a.terraria, "Terraria.exe") if os.path.isdir(a.terraria) else None
    if not exe:
        fail(f"no Terraria.exe in {a.terraria}")
    content = os.path.join(os.path.dirname(exe), "Content")
    if not os.path.isdir(content):
        fail(f"no Content folder next to {exe}")
    md5 = hashlib.md5(open(exe, "rb").read()).hexdigest()
    if md5 != EXE_MD5_1061 and a.strict:
        fail("That Terraria.exe isn't version 1.0.6.1. Other versions can't be converted.")
    if md5 != EXE_MD5_1061:
        print(f"Warning: this Terraria.exe ({md5}) isn't the 1.0.6.1 one TerraView was made with.\n"
              "         Other versions won't convert correctly.")

    console = find_console(a.console)                # (first, so a wrong folder is said at once)
    check_python_modules()
    node = node_tools()
    os.makedirs(WORK, exist_ok=True)
    os.makedirs(SD, exist_ok=True)
    make_code(exe)
    png = make_pictures(node, content, a.zapinator)
    make_paks(png)
    make_sounds(content, not a.no_music)
    make_console(console, a.wiiu_font)
    shutil.copy(os.path.join(HERE, "meta.xml"), os.path.join(SD, "meta.xml"))
    if a.build or a.toolchain:
        build(a.toolchain)
    if a.install:
        install(a.install)
    step("Done")
    print(f"Game files are in {os.path.relpath(SD, HERE)}." +
          ("" if a.build or a.toolchain else " Now build boot.dol with `make` (see README), and copy TerraView.dol there as boot.dol."))
    print("These files come from the game: keep them to yourself, don't upload or share them.")


if __name__ == "__main__":
    main()
