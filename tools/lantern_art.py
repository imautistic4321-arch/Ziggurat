"""Builds the art of Lantern (system/Games/Lantern): one atlas picture and a Clay file
with its palette and tile numbers.

The tiles come from Kenney's Tiny Town and Tiny Dungeon (CC0, assets/kenney/); a few
that the packs do not have (water, campfire, radio tower, HUD icons) are drawn here
in the same colors. Every color in the atlas is one of the palette entries listed in
art.cl, so the game can light each one with its own ramp of shades.

    python tools/lantern_art.py
"""
import os
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOWN = os.path.join(ROOT, "assets", "kenney", "tiny-town", "tilemap_packed.png")
DUNG = os.path.join(ROOT, "assets", "kenney", "tiny-dungeon", "tilemap_packed.png")
OUT = os.path.join(ROOT, "system", "Games", "Lantern")

# colors for the hand-drawn tiles, all from the Kenney palette (plus three water blues)
COL = {
    "O": (63, 38, 49), "o": (38, 43, 68),
    "S": (192, 203, 220), "s": (139, 155, 180), "d": (90, 105, 136),
    "W": (234, 165, 108), "w": (189, 108, 74), "v": (118, 59, 54),
    "R": (232, 69, 55), "r": (195, 75, 53), "p": (242, 132, 98),
    "Y": (253, 190, 83), "y": (227, 134, 40),
    "G": (139, 216, 125), "g": (132, 198, 105), "h": (101, 165, 86), "k": (71, 159, 74),
    "X": (255, 255, 255), "C": (117, 227, 255),
    "B": (58, 120, 194), "b": (88, 160, 222),
}


def draw(rows, w=16):
    im = Image.new("RGBA", (w, len(rows)), (0, 0, 0, 0))
    for y, row in enumerate(rows):
        assert len(row) == w, (row, len(row))
        for x, ch in enumerate(row):
            if ch != ".":
                im.putpixel((x, y), COL[ch] + (255,))
    return im


def water(frame):
    im = Image.new("RGBA", (16, 16), COL["B"] + (255,))
    for k in range(6):
        x = (k * 5 + frame * 2 + (k % 2) * 7) % 16
        y = (k * 3 + 1) % 16
        for i in range(4):
            im.putpixel(((x + i) % 16, y), COL["b"] + (255,))
        if k % 3 == frame % 3:
            im.putpixel(((x + 1) % 16, y), COL["C"] + (255,))
    return im


CAMPFIRE = [
    "................",
    "................",
    "................",
    "................",
    "................",
    "....Ow.....wO...",
    ".....OwW.WwO....",
    "......OwWwO.....",
    ".....OWwvwWO....",
    "....OwWO.OWwO...",
    "..OSsO.....OsSO.",
    ".OSsdO.....OdsSO",
    ".OdsSsO...OsSsdO",
    "..OOdssSsSssdOO.",
    "....OOOOOOOOO...",
    "................",
]
TOWER = [
    ".......OO.......",
    "......OrrO......",
    ".......OO.......",
    ".......Os.......",
    ".......Os.......",
    ".......Os.......",
    "......OsSO......",
    "......OsSO......",
    "......OOOO......",
    "......OsSO......",
    ".....OsOOSO.....",
    ".....OsOOSO.....",
    ".....OSOOsO.....",
    "....OsOSsOSO....",
    "....OsSOOsSO....",
    "....OsOSsOSO....",
    "....OOOOOOOO....",
    "....OsOOOOsO....",
    "....OsSOOSsO....",
    "...OsOOSsOOsO...",
    "...OsOSOOSOsO...",
    "...OsSOOOOSsO...",
    "...OsOSOOSOsO...",
    "...OOOOOOOOOO...",
    "...OsOOOOOOsO...",
    "..OsSOOOOOOSsO..",
    "..OsOSOOOOSOsO..",
    "..OsOOSOOSOOsO..",
    "..OsOOOSSOOOsO..",
    "..OsOOSOOSOOsO..",
    "..OsOSOOOOSOsO..",
    "..OOOOOOOOOOOO..",
    ".OsOOOOOOOOOOsO.",
    ".OsSOOOOOOOOSsO.",
    ".OsOSOOOOOOSOsO.",
    ".OsOOSOOOOSOOsO.",
    ".OsOOOSOOSOOOsO.",
    ".OsOOOOSSOOOOsO.",
    ".OsOOOSOOSOOOsO.",
    ".OsOOSOOOOSOOsO.",
    ".OsOSOOOOOOSOsO.",
    "OsSOOOOOOOOOOSsO",
    "OsOOOOOOOOOOOOsO",
    "OdddddddddddddddO"[:16],
    "OSSSSSSSSSSSSSSO",
    "OsssssssssssssO.",
    ".OOOOOOOOOOOOOO.",
    "................",
]
HEART = [
    "................",
    "................",
    "...OOO...OOO....",
    "..ORRRO.OpRRO...",
    ".ORpXRROORRRRO..",
    ".ORXRRRRRRRRRO..",
    ".ORRRRRRRRRRRO..",
    ".ORRRRRRRRRRrO..",
    "..ORRRRRRRRrO...",
    "...ORRRRRRrO....",
    "....ORRRRrO.....",
    ".....ORRrO......",
    "......OrO.......",
    ".......O........",
    "................",
    "................",
]
BOLT = [
    "................",
    ".......OOOO.....",
    "......OYYYO.....",
    "......OYYO......",
    ".....OYYYO......",
    ".....OYYO.......",
    "....OYYYOOOO....",
    "....OYYYYYYO....",
    "....OOOOYYO.....",
    ".......OYYO.....",
    "......OYYO......",
    "......OYO.......",
    ".....OYO........",
    ".....OO.........",
    "................",
    "................",
]
FLAME = [
    "................",
    ".......O........",
    "......OyO.......",
    "......OyO.......",
    ".....OyYyO......",
    ".....OyYyO..O...",
    "....OyYYYyO.Oy..",
    "...OyYYXYYyOyO..",
    "...OyYXXXYyyO...",
    "..OyYYXXXYYyO...",
    "..OyYYXXXYYyO...",
    "..OyyYYXYYyyO...",
    "...OyyYYYyyO....",
    "....OOyyyOO.....",
    "......OOO.......",
    "................",
]
EYE = [
    "................",
    "................",
    "................",
    ".....OOOOOO.....",
    "...OOSSSSSSOO...",
    "..OSSSOOOOSSSO..",
    ".OSSSOCCCCOSSSO.",
    ".OSSOCCOOCCOSSO.",
    ".OSSOCCOOCCOSSO.",
    ".OSSSOCCCCOSSSO.",
    "..OSSSOOOOSSSO..",
    "...OOSSSSSSOO...",
    ".....OOOOOO.....",
    "................",
    "................",
    "................",
]
LANTERN = [
    "................",
    "......OOOO......",
    ".....O....O.....",
    "......OddO......",
    ".....OsSSsO.....",
    "....OdYYYYdO....",
    "....OdYXXYdO....",
    "....OdYXXYdO....",
    "....OdYYYYdO....",
    "....OdyYYydO....",
    ".....OsSSsO.....",
    "......OOOO......",
    "................",
    "................",
    "................",
    "................",
]
FLARE = [
    "................",
    "...........OO...",
    "..........OYXO..",
    "..........ORYO..",
    ".........ORrO...",
    "........ORrO....",
    ".......ORrO.....",
    "......ORrO......",
    ".....ORrO.......",
    "....OvwO........",
    "...OvwO.........",
    "...OvO..........",
    "....O...........",
    "................",
    "................",
    "................",
]

# (name, source, index): source "t" Tiny Town, "d" Tiny Dungeon, "c" drawn above
TILES = [
    ("GRASS0", "t", 0), ("GRASS1", "t", 1), ("GRASS2", "t", 2),
    ("PATH_TL", "t", 12), ("PATH_T", "t", 13), ("PATH_TR", "t", 14),
    ("PATH_L", "t", 24), ("PATH_C", "t", 25), ("PATH_R", "t", 26),
    ("PATH_BL", "t", 36), ("PATH_B", "t", 37), ("PATH_BR", "t", 38),
    ("TREE_G", "t", 16), ("TREE_O", "t", 15), ("TREE_GS", "t", 28), ("TREE_OS", "t", 27),
    ("TREE_GT", "t", 4), ("TREE_OT", "t", 3), ("BUSH", "t", 5), ("SPROUT", "t", 17),
    ("SHROOMS", "t", 29), ("GRAVEL", "t", 43),
    ("ROOFR_L", "t", 52), ("ROOFR_M", "t", 53), ("ROOFR_R", "t", 54),
    ("ROOFR_BL", "t", 64), ("ROOFR_BM", "t", 65), ("ROOFR_BR", "t", 66),
    ("ROOFG_L", "t", 48), ("ROOFG_M", "t", 49), ("ROOFG_R", "t", 50),
    ("ROOFG_BL", "t", 60), ("ROOFG_BM", "t", 61), ("ROOFG_BR", "t", 62),
    ("WALL_WOOD", "t", 73), ("DOOR_WOOD", "t", 74), ("WIN_WOOD", "t", 84),
    ("WALL_STONE", "t", 77), ("DOOR_STONE", "t", 78), ("WIN_STONE", "t", 88),
    ("FLOOR_STONE", "t", 109), ("FLOOR_CABIN", "d", 0), ("FLOOR_RUBBLE", "d", 12),
    ("LOG", "t", 106), ("BARREL", "t", 107), ("SACK", "t", 92), ("AXE", "t", 127),
    ("SALVE", "d", 115), ("TORCH", "d", 130), ("ROD", "d", 131), ("DIAL", "d", 101),
    ("GEM", "d", 102), ("NOTE", "d", 66),
    ("PLAYER", "d", 85), ("SHADE", "d", 111), ("SPIDER", "d", 122), ("GHOST", "d", 121),
    ("GRAVE", "d", 65), ("CHEST", "d", 89),
    ("WATER0", "w", 0), ("WATER1", "w", 1), ("WATER2", "w", 2), ("WATER3", "w", 3),
    ("CAMPFIRE", "c", CAMPFIRE), ("HEART", "c", HEART), ("BOLT", "c", BOLT), ("FLAME", "c", FLAME),
    ("EYE", "c", EYE), ("LANTERN", "c", LANTERN), ("FLARE", "c", FLARE),
    ("TOWER0", "x", 0), ("TOWER1", "x", 1), ("TOWER2", "x", 2),
]


def main():
    town = Image.open(TOWN).convert("RGBA")
    dung = Image.open(DUNG).convert("RGBA")
    tower = draw(TOWER[:48])

    def cut(sheet, i):
        return sheet.crop(((i % 12) * 16, (i // 12) * 16, (i % 12) * 16 + 16, (i // 12) * 16 + 16))

    cols = 16
    rows = (len(TILES) + cols - 1) // cols
    atlas = Image.new("RGBA", (cols * 16, rows * 16), (0, 0, 0, 0))
    for n, (name, src, idx) in enumerate(TILES):
        if src == "t":
            t = cut(town, idx)
        elif src == "d":
            t = cut(dung, idx)
        elif src == "w":
            t = water(idx)
        elif src == "c":
            t = draw(idx)
        else:
            t = tower.crop((0, idx * 16, 16, idx * 16 + 16))
        atlas.paste(t, ((n % cols) * 16, (n // cols) * 16))
    # the palette: every color that appears, darkest first
    pal = sorted({p[:3] for p in atlas.getdata() if p[3] >= 128}, key=lambda c: sum(c))
    assert len(pal) <= 32, "too many colors: %d" % len(pal)
    # make every pixel fully opaque or fully clear
    px = atlas.load()
    for y in range(atlas.height):
        for x in range(atlas.width):
            r, g, b, a = px[x, y]
            px[x, y] = (r, g, b, 255) if a >= 128 else (0, 0, 0, 0)
    os.makedirs(OUT, exist_ok=True)
    atlas.save(os.path.join(OUT, "art.png"))
    lines = ["// art.cl - made by tools/lantern_art.py: the atlas tiles and the palette of art.png",
             "// Tiles: Kenney (www.kenney.nl), Tiny Town and Tiny Dungeon, CC0. Water, campfire,",
             "// tower and icons drawn for Lantern in the same colors.",
             "#define ATLAS_W %d" % atlas.width, "#define ATLAS_H %d" % atlas.height,
             "#define NPAL %d" % len(pal)]
    for n, (name, src, idx) in enumerate(TILES):
        lines.append("#define A_%s %d" % (name, n))
    lines.append("int palR[%d] = { %s };" % (len(pal), ", ".join(str(c[0]) for c in pal)))
    lines.append("int palG[%d] = { %s };" % (len(pal), ", ".join(str(c[1]) for c in pal)))
    lines.append("int palB[%d] = { %s };" % (len(pal), ", ".join(str(c[2]) for c in pal)))
    open(os.path.join(OUT, "art.cl"), "w", newline="\n").write("\n".join(lines) + "\n")
    print("atlas %dx%d, %d tiles, %d colors" % (atlas.width, atlas.height, len(TILES), len(pal)))
    big = atlas.resize((atlas.width * 4, atlas.height * 4), Image.NEAREST)
    bg = Image.new("RGBA", big.size, (40, 40, 60, 255))
    bg.alpha_composite(big)
    bg.save(os.path.join(ROOT, "build", "lantern_atlas_preview.png"))


if __name__ == "__main__":
    main()
