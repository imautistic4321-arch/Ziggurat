"""Generates kernel/kbd_layouts.inc: the keyboard layouts, as tables of CP437 bytes.

Each layout lists its keys row by row, in the order of the physical keys:
    num   `  1 2 3 4 5 6 7 8 9 0 - =            (13 keys)
    top   q w e r t y u i o p [ ]               (12 keys)
    home  a s d f g h j k l ; ' \\  (the key by Enter on ISO boards)   (12 keys)
    bot   the key left of Z, then z x c v b n m , . /            (11 keys)
with four strings per row: plain, Shift, AltGr, Shift+AltGr. A space means the key
types nothing on that level. Dead keys (they wait for the next letter: ^ then e
gives e with a circumflex) are written with the names below.

    python kbdgen.py      (build.py does not run it: the .inc is checked in)
"""
import os

A, G, C, D, T = "\u0301", "\u0300", "\u0302", "\u0308", "\u0303"   # dead acute, grave, circumflex, diaeresis, tilde
DEAD = {A: 1, G: 2, C: 3, D: 4, T: 5}
SUBST = {"ø": 0xED, "Ø": 0xED}            # CP437 has no o-slash; phi looks the same

NUM = [0x29] + list(range(0x02, 0x0E))
TOP = list(range(0x10, 0x1C))
HOME = list(range(0x1E, 0x29)) + [0x2B]
BOT = [0x56] + list(range(0x2C, 0x36))
ROWS = [NUM, TOP, HOME, BOT]

US_BOT = ("\\zxcvbnm,./", "|ZXCVBNM<>?")
LAYOUTS = []


def layout(code, name, num, top, home, bot):
    LAYOUTS.append((code, name, [num, top, home, bot]))


def pad(levels, n):
    out = list(levels) + [None] * (4 - len(levels))
    return [(s if s is not None else " " * n) for s in out]


layout("us", "English (US)",
       ("`1234567890-=", "~!@#$%^&*()_+"),
       ("qwertyuiop[]", "QWERTYUIOP{}"),
       ("asdfghjkl;'\\", 'ASDFGHJKL:"|'),
       US_BOT)
layout("uk", "English (UK)",
       ("`1234567890-=", "¬!\"£$%^&*()_+"),
       ("qwertyuiop[]", "QWERTYUIOP{}", "  é  ú í ó  "),
       ("asdfghjkl;'#", "ASDFGHJKL:@~", "á           "),
       ("\\zxcvbnm,./", "|ZXCVBNM<>?"))
layout("de", "Deutsch",
       (C + "1234567890ß" + A, "°!\"§$%&/()=?" + G, "  ²    {[]}\\ "),
       ("qwertzuiopü+", "QWERTZUIOPÜ*", "@          ~"),
       ("asdfghjklöä#", "ASDFGHJKLÖÄ'"),
       ("<yxcvbnm,.-", ">YXCVBNM;:_", "|      µ   "))
layout("fr", "Français",
       ("²&é\"'(-è_çà)=", " 1234567890°+", "  ~#{[|`\\^@]}"),
       ("azertyuiop" + C + "$", "AZERTYUIOP" + D + "£"),
       ("qsdfghjklmù*", "QSDFGHJKLM%µ"),
       ("<wxcvbn,;:!", ">WXCVBN?./§"))
layout("es", "Español",
       ("º1234567890'¡", "ª!\"·$%&/()=?¿", "\\|@#~ ¬      "),
       ("qwertyuiop" + G + "+", "QWERTYUIOP" + C + "*", "          []"),
       ("asdfghjklñ" + A + "ç", "ASDFGHJKLÑ" + D + "Ç", "          {}"),
       ("<zxcvbnm,.-", ">ZXCVBNM;:_"))
layout("it", "Italiano",
       ("\\1234567890'ì", "|!\"£$%&/()=?^"),
       ("qwertyuiopè+", "QWERTYUIOPé*", "          []", "          {}"),
       ("asdfghjklòàù", "ASDFGHJKLç°§", "         @# "),
       ("<zxcvbnm,.-", ">ZXCVBNM;:_"))
layout("pt", "Português",
       ("\\1234567890'«", "|!\"#$%&/()=?»", "  @£§ {[]}   "),
       ("qwertyuiop+" + A, "QWERTYUIOP*" + G, "          " + D + " "),
       ("asdfghjklçº" + T, "ASDFGHJKLÇª" + C),
       ("<zxcvbnm,.-", ">ZXCVBNM;:_"))
layout("se", "Svenska / Suomi",
       ("§1234567890+" + A, "½!\"#¤%&/()=?" + G, "  @£$  {[]}\\ "),
       ("qwertyuiopå" + D, "QWERTYUIOPÅ" + C, "           " + T),
       ("asdfghjklöä'", "ASDFGHJKLÖÄ*"),
       ("<zxcvbnm,.-", ">ZXCVBNM;:_", "|      µ   "))
layout("no", "Norsk",
       ("|1234567890+\\", "§!\"#¤%&/()=?" + G, "  @£$  {[]} " + A),
       ("qwertyuiopå" + D, "QWERTYUIOPÅ" + C, "           " + T),
       ("asdfghjkløæ'", "ASDFGHJKLØÆ*"),
       ("<zxcvbnm,.-", ">ZXCVBNM;:_", "       µ   "))
layout("dk", "Dansk",
       ("½1234567890+" + A, "§!\"#¤%&/()=?" + G, "  @£$  {[]} |"),
       ("qwertyuiopå" + D, "QWERTYUIOPÅ" + C, "           " + T),
       ("asdfghjklæø'", "ASDFGHJKLÆØ*"),
       ("<zxcvbnm,.-", ">ZXCVBNM;:_", "\\      µ   "))
layout("ch", "Schweiz",
       ("§1234567890'" + C, "°+\"*ç%&/()=?" + G, " ¦@#  ¬|¢   " + T),
       ("qwertzuiopü" + D, "QWERTZUIOPè!", "          []"),
       ("asdfghjklöä$", "ASDFGHJKLéà£", "          {}"),
       ("<yxcvbnm,.-", ">YXCVBNM;:_", "\\          "))
layout("dvorak", "Dvorak",
       ("`1234567890[]", "~!@#$%^&*(){}"),
       ("',.pyfgcrl/=", "\"<>PYFGCRL?+"),
       ("aoeuidhtns-\\", "AOEUIDHTNS_|"),
       ("\\;qjkxbmwvz", "|:QJKXBMWVZ"))
layout("colemak", "Colemak",
       ("`1234567890-=", "~!@#$%^&*()_+"),
       ("qwfpgjluy;[]", "QWFPGJLUY:{}"),
       ("arstdhneio'\\", 'ARSTDHNEIO"|'),
       US_BOT)


def byte(ch, missing, where):
    if ch == " ":
        return 0
    if ch in DEAD:
        return DEAD[ch]
    if ch in SUBST:
        return SUBST[ch]
    try:
        b = ch.encode("cp437")
    except UnicodeEncodeError:
        missing.add((ch, where))
        return 0
    return b[0] if b[0] >= 32 else 0


def main():
    out = ["// kbd_layouts.inc - made by kbdgen.py: do not edit, edit kbdgen.py and run it",
           "// map[level][scancode]: 0 plain, 1 Shift, 2 AltGr, 3 Shift+AltGr; bytes are CP437,",
           "// 1..5 are dead keys (acute, grave, circumflex, diaeresis, tilde), 0 types nothing."]
    missing = set()
    for code, name, rows in LAYOUTS:
        maps = [[0] * 128 for _ in range(4)]
        caps = [0] * 128
        altgr = False
        for row, keys in zip(rows, ROWS):
            levels = pad(row, len(keys))
            for lv, s in enumerate(levels):
                assert len(s) == len(keys), (code, lv, s, len(s), len(keys))
                for sc, ch in zip(keys, s):
                    maps[lv][sc] = byte(ch, missing, code)
                    if lv >= 2 and ch != " ":
                        altgr = True
            for sc, n, s in zip(keys, levels[0], levels[1]):
                if n.isalpha() and s == n.upper() and n != s:
                    caps[sc] = 1
        out.append('static const u8 kbd_%s_map[4][128] = {' % code)
        for lv in range(4):
            out.append("    { " + ", ".join(str(v) for v in maps[lv]) + " },")
        out.append("};")
        out.append('static const u8 kbd_%s_caps[128] = { %s };' % (code, ", ".join(str(v) for v in caps)))
    out.append("static const KbdLayout layouts[] = {")
    for code, name, rows in LAYOUTS:
        altgr = any(c != " " for row in rows for s in pad(row, 13)[2:] for c in s)
        enc = name.encode("cp437", "replace")
        cname = "".join('\\x%02X""' % b if b >= 128 else chr(b) for b in enc)   # "" ends the hex escape
        out.append('    { "%s", "%s", kbd_%s_map, kbd_%s_caps, %s },' % (code, cname, code, code, "true" if altgr else "false"))
    out.append("};")
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "kernel", "kbd_layouts.inc")
    open(path, "w", newline="\n").write("\n".join(out) + "\n")
    print("wrote", path, len(LAYOUTS), "layouts")
    for ch, where in sorted(missing):
        print("  not in CP437, left out: %r (%s)" % (ch, where))


if __name__ == "__main__":
    main()
