"""Builds Ziggurat and (optionally) runs it in QEMU.

    python build.py          build ziggurat.img (keeps your files in /Home)
    python build.py run      build, then boot it in QEMU
    python build.py fresh    rebuild the disk from scratch (erases /Home too)
    python build.py      build, then boot the CD image (ziggurat.iso) in QEMU
    python build.py clean    delete build output

Needs: nasm, gcc + ld (MinGW-w64 / w64devkit), python 3, qemu for `run`.

Disk layout (512-byte sectors):
    0           stage 1 boot sector (boot/mbr.asm)
    1..16       stage 2 loader (boot/stage2.asm)
    17          kernel header: "ZIGGKRNL", load addr, entry, file size, mem size, sectors
    18..        kernel image (flat)
    4096..      ZigFS, 16 MiB (format in kernel/fs.c)

The folders in system/ are copied into the file system. /Apps, /Games, /Demos,
/Docs and /Images are replaced on every build; /Home keeps whatever you made
inside the OS (files from system/Home are only added when missing).
Pictures the kernel has no decoder for (WebP, TIFF, AVIF, HEIC, JPEG 2000, DDS,
JPEG XL) are stored as PNG data under their own names; Pillow does the work.
"""
import os
import shutil
import struct
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.abspath(__file__))
BUILD = os.path.join(ROOT, "build")
IMG = os.path.join(ROOT, "ziggurat.img")
SYSTEM = os.path.join(ROOT, "system")

FS_LBA = 4096
FS_SECTORS = 32768
DISK_SECTORS = 37 * 16 * 63     # whole cylinders of 16 heads x 63 sectors (CD boot reads this geometry)
ISO = os.path.join(ROOT, "ziggurat.iso")
KERNEL_LBA = 17
MAX_KERNEL_SECTORS = FS_LBA - KERNEL_LBA - 1
SYSTEM_DIRS = ("/Apps/", "/Games/", "/Demos/", "/Docs/", "/Images/")
TEXT_EXTS = (".cl", ".txt", ".c", ".cpp", ".h", ".asm", ".s", ".md", ".cfg", ".inc", ".html", ".csv", ".json", "")

CFLAGS = [
    "-std=gnu11", "-O2", "-g0", "-Wall", "-Wextra", "-Wno-unused-parameter",
    "-Wno-unused-function", "-Wno-missing-field-initializers", "-Wno-sign-compare", "-ffreestanding", "-nostdinc", "-fno-stack-protector",
    "-fno-strict-aliasing", "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
    "-fno-ident", "-fno-tree-loop-distribute-patterns", "-fno-builtin", "-mno-red-zone",
    "-mno-stack-arg-probe", "-fno-math-errno", "-msse2",
    "-I", os.path.join(ROOT, "kernel", "libc"),     # the few C headers stb_image needs
]


def run(cmd):
    r = subprocess.run(cmd, cwd=ROOT)
    if r.returncode != 0:
        sys.exit("build failed: " + " ".join(cmd))


def newer(src, dst):
    return not os.path.exists(dst) or os.path.getmtime(src) > os.path.getmtime(dst)


def compile_kernel():
    os.makedirs(BUILD, exist_ok=True)
    kdir = os.path.join(ROOT, "kernel")
    headers = [os.path.join(kdir, f) for f in os.listdir(kdir) if f.endswith(".h") or f.endswith(".inc")]
    newest_h = max(os.path.getmtime(h) for h in headers)
    objs = []
    for f in sorted(os.listdir(kdir)):
        src = os.path.join(kdir, f)
        if f.endswith(".c"):
            obj = os.path.join(BUILD, f[:-2] + ".o")
            if newer(src, obj) or os.path.getmtime(obj) < newest_h:
                print("  cc", f)
                run(["gcc", *CFLAGS, "-c", src, "-o", obj])
            objs.append(obj)
        elif f.endswith(".asm"):
            obj = os.path.join(BUILD, f[:-4] + "_asm.o")
            if newer(src, obj):
                print("  as", f)
                run(["nasm", "-f", "win64", src, "-o", obj])
            objs.append(obj)
    exe = os.path.join(BUILD, "kernel.exe")
    run(["ld", "-nostdlib", "--image-base", "0x100000", "-e", "kentry",
         "--disable-dynamicbase", "--disable-reloc-section", "-o", exe, *objs])
    return exe


def pe_to_flat(path):
    """Lays the PE sections out at their addresses -> (load, entry, image, memsize)."""
    data = open(path, "rb").read()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    assert data[pe:pe + 4] == b"PE\0\0", "kernel is not a PE file"
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    optsz = struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    entry_rva = struct.unpack_from("<I", data, opt + 16)[0]
    base = struct.unpack_from("<Q", data, opt + 24)[0]
    secs = []
    for i in range(nsec):
        off = opt + optsz + i * 40
        name = data[off:off + 8].rstrip(b"\0").decode()
        vsize, va, rawsize, rawptr = struct.unpack_from("<IIII", data, off + 8)
        flags = struct.unpack_from("<I", data, off + 36)[0]
        if flags & 0x02000000 or name == ".idata":   # discardable / empty import table
            continue
        secs.append((name, va, vsize, rawsize, rawptr, flags))
    lo = min(s[1] for s in secs)
    mem_end = max(s[1] + max(s[2], s[3]) for s in secs)
    file_end = max(s[1] + min(s[2], s[3]) for s in secs if s[3] and not s[5] & 0x80)
    img = bytearray(file_end - lo)
    for name, va, vsize, rawsize, rawptr, flags in secs:
        if flags & 0x80 or not rawsize:
            continue
        n = min(vsize, rawsize)
        img[va - lo:va - lo + n] = data[rawptr:rawptr + n]
    return base + lo, base + entry_rva, bytes(img), mem_end - lo


def fnv1a(b):
    h = 2166136261
    for x in b:
        h = ((h ^ x) * 16777619) & 0xFFFFFFFF
    return h


def stamp_now():
    t = time.localtime()
    return int(time.mktime(t) - time.mktime((2000, 1, 1, 0, 0, 0, 0, 0, t.tm_isdst)))


def parse_fs(blob):
    if blob[:8] != b"ZIGFS001":
        return None
    count, payload, _ = struct.unpack_from("<III", blob, 12)
    p, entries = 24, []
    for _ in range(count):
        t, plen, dlen, mtime = struct.unpack_from("<BHII", blob, p)
        p += 11
        path = blob[p:p + plen].decode("utf-8", "replace")
        p += plen
        entries.append((t, path, blob[p:p + dlen], mtime))
        p += dlen
    return entries


def system_entries():
    out, now = [], stamp_now()
    for dirpath, dirnames, filenames in os.walk(SYSTEM):
        dirnames.sort()
        rel = os.path.relpath(dirpath, SYSTEM).replace("\\", "/")
        base = "" if rel == "." else "/" + rel
        if base:
            out.append((2, base, b"", now))
        for f in sorted(filenames):
            data = open(os.path.join(dirpath, f), "rb").read()
            if os.path.splitext(f)[1].lower() in TEXT_EXTS:
                data = data.replace(b"\r\n", b"\n")     # only text: pictures must stay byte for byte
            else:
                data = native_picture(f, data)
            out.append((1, base + "/" + f, data, now))
    return out


def native_picture(name, data):
    """Formats without a decoder in the kernel become PNG data (the name stays)."""
    exotic = (data[:4] == b"RIFF" and data[8:12] == b"WEBP") or data[:4] in (b"II*\0", b"MM\0*") \
        or data[4:8] == b"ftyp" or data[:4] == b"DDS " or data[:2] == b"\xff\x0a" \
        or data[:12] == b"\0\0\0\x0cJXL \r\n\x87\n" or data[:12] == b"\0\0\0\x0cjP  \r\n\x87\n" \
        or data[:4] == b"\xff\x4f\xff\x51"
    if not exotic:
        return data
    try:
        import io
        from PIL import Image
        try:
            import pillow_heif  # optional, for HEIC
            pillow_heif.register_heif_opener()
        except ImportError:
            pass
        im = Image.open(io.BytesIO(data))
        im.seek(0)
        buf = io.BytesIO()
        im.convert("RGBA").save(buf, "PNG")
        print("  converted %s (%s) to PNG data" % (name, im.format))
        return buf.getvalue()
    except Exception as e:
        print("  warning: could not convert %s: %s" % (name, e))
        return data


def build_fs(entries):
    entries = sorted(entries, key=lambda e: (e[1].count("/"), e[1].lower()))
    payload = bytearray()
    for t, path, data, mtime in entries:
        p = path.encode()
        payload += struct.pack("<BHII", t, len(p), len(data), mtime) + p + data
    head = b"ZIGFS001" + struct.pack("<IIII", 1, len(entries), len(payload), fnv1a(payload))
    blob = head + payload
    if len(blob) > FS_SECTORS * 512:
        sys.exit("system/ is larger than the 16 MiB file system")
    return blob


def is_system(path):
    return any(path.startswith(d) or path + "/" == d for d in SYSTEM_DIRS)


def merge(existing, seed):
    """System folders come from system/; everything else made inside the OS is kept."""
    by_path = {e[1].lower(): e for e in existing if not is_system(e[1])}
    for e in seed:
        key = e[1].lower()
        if key not in by_path or is_system(e[1]):
            by_path[key] = e
    return list(by_path.values())


# ------------------------------------------------------------------ ISO 9660 + El Torito

def both16(v):
    return struct.pack("<H", v) + struct.pack(">H", v)


def both32(v):
    return struct.pack("<I", v) + struct.pack(">I", v)


def iso_date7(t):
    return bytes([t.tm_year - 1900, t.tm_mon, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, 0])


def iso_date17(t):
    return ("%04d%02d%02d%02d%02d%02d00" % (t.tm_year, t.tm_mon, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec)).encode() + b"\0"


def dir_record(lba, size, flags, name, t):
    rec = struct.pack("<BB", 0, 0) + both32(lba) + both32(size) + iso_date7(t) + bytes([flags, 0, 0]) + both16(1)
    rec += bytes([len(name)]) + name
    if len(rec) % 2:
        rec += b"\0"
    return bytes([len(rec)]) + rec[1:]


def make_iso(disk, readme):
    """A bootable CD: El Torito hard-disk emulation of the Ziggurat disk image."""
    S = 2048
    t = time.localtime()
    files = [(b"ZIGGURAT.IMG;1", disk), (b"README.TXT;1", readme)]
    root_lba, boot_cat = 22, 19
    lba = 23
    layout = []
    for name, data in files:
        layout.append((name, lba, data))
        lba += (len(data) + S - 1) // S
    total = lba
    img = bytearray(total * S)

    def put(sector, data, off=0):
        img[sector * S + off:sector * S + off + len(data)] = data

    # root directory
    root = dir_record(root_lba, S, 2, b"\0", t) + dir_record(root_lba, S, 2, b"\1", t)
    for name, l, data in layout:
        root += dir_record(l, len(data), 0, name, t)
    put(root_lba, root)
    # path tables (just the root)
    put(20, bytes([1, 0]) + struct.pack("<I", root_lba) + struct.pack("<H", 1) + b"\0\0")
    put(21, bytes([1, 0]) + struct.pack(">I", root_lba) + struct.pack(">H", 1) + b"\0\0")
    # primary volume descriptor
    pvd = bytearray(S)
    pvd[0] = 1
    pvd[1:6] = b"CD001"
    pvd[6] = 1
    pvd[8:40] = b"ZIGGURAT".ljust(32)
    pvd[40:72] = b"ZIGGURAT".ljust(32)
    pvd[80:88] = both32(total)
    pvd[120:124] = both16(1)
    pvd[124:128] = both16(1)
    pvd[128:132] = both16(S)
    pvd[132:140] = both32(10)
    pvd[140:144] = struct.pack("<I", 20)
    pvd[148:152] = struct.pack(">I", 21)
    pvd[156:190] = dir_record(root_lba, S, 2, b"\0", t)
    pvd[190:318] = b"ZIGGURAT".ljust(128)
    pvd[318:446] = b"THE ZIGGURAT PROJECT".ljust(128)
    pvd[446:574] = b"BUILD.PY".ljust(128)
    pvd[574:702] = b"".ljust(128)
    pvd[702:813] = b"".ljust(111)
    pvd[813:830] = iso_date17(t)
    pvd[830:847] = iso_date17(t)
    pvd[847:864] = b"0" * 16 + b"\0"
    pvd[864:881] = b"0" * 16 + b"\0"
    pvd[881] = 1
    put(16, pvd)
    # El Torito boot record
    br = bytearray(S)
    br[0] = 0
    br[1:6] = b"CD001"
    br[6] = 1
    br[7:39] = b"EL TORITO SPECIFICATION".ljust(32, b"\0")
    br[71:75] = struct.pack("<I", boot_cat)
    put(17, br)
    # terminator
    term = bytearray(S)
    term[0] = 255
    term[1:6] = b"CD001"
    term[6] = 1
    put(18, term)
    # boot catalog: validation entry + default entry (hard disk emulation)
    val = bytearray(32)
    val[0] = 1
    val[4:28] = b"ZIGGURAT".ljust(24, b"\0")
    val[30] = 0x55
    val[31] = 0xAA
    csum = sum(struct.unpack("<16H", bytes(val))) & 0xFFFF
    val[28:30] = struct.pack("<H", (-csum) & 0xFFFF)
    ent = bytearray(32)
    ent[0] = 0x88                       # bootable
    ent[1] = 4                          # hard disk emulation
    ent[2:4] = struct.pack("<H", 0)     # default load segment
    ent[4] = 0xDA                       # partition type in the MBR
    ent[6:8] = struct.pack("<H", 1)
    ent[8:12] = struct.pack("<I", layout[0][1])
    put(boot_cat, bytes(val) + bytes(ent))
    for name, l, data in layout:
        put(l, data)
    with open(ISO, "wb") as f:
        f.write(img)
    return len(img)


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else "build"
    if mode == "clean":
        shutil.rmtree(BUILD, ignore_errors=True)
        print("removed build/")
        return

    os.makedirs(BUILD, exist_ok=True)
    print("building Ziggurat")
    mbr = os.path.join(BUILD, "mbr.bin")
    stage2 = os.path.join(BUILD, "stage2.bin")
    run(["nasm", "-f", "bin", "boot/mbr.asm", "-o", mbr])
    run(["nasm", "-f", "bin", "boot/stage2.asm", "-o", stage2])
    exe = compile_kernel()
    load, entry, image, memsize = pe_to_flat(exe)
    sectors = (len(image) + 511) // 512
    if sectors > MAX_KERNEL_SECTORS:
        sys.exit("kernel image is %d KB, more than fits before the file system" % (len(image) // 1024))
    header = b"ZIGGKRNL" + struct.pack("<QQQQI", load, entry, len(image), memsize, sectors)
    header = header.ljust(512, b"\0")

    existing = []
    if mode != "fresh" and os.path.exists(IMG):
        with open(IMG, "rb") as f:
            f.seek(FS_LBA * 512)
            existing = parse_fs(f.read(FS_SECTORS * 512)) or []
    entries = merge(existing, system_entries())
    fs_blob = build_fs(entries)

    disk = bytearray(DISK_SECTORS * 512)
    mbr_b = open(mbr, "rb").read()
    st2_b = open(stage2, "rb").read()
    assert len(mbr_b) == 512 and len(st2_b) == 8192
    disk[0:512] = mbr_b
    disk[512:512 + 8192] = st2_b
    k = KERNEL_LBA * 512
    disk[k:k + 512] = header
    disk[k + 512:k + 512 + len(image)] = image
    disk[FS_LBA * 512:FS_LBA * 512 + len(fs_blob)] = fs_blob
    with open(IMG, "wb") as f:
        f.write(disk)
    readme = (b"Ziggurat - a TempleOS-style 64-bit operating system." + bytes([13, 10]) +
              b"Boot this CD in a VM (VirtualBox: type Other / Unknown 64-bit, 512 MB RAM)." + bytes([13, 10]) +
              b"Without a hard disk it runs live: your files stay in memory." + bytes([13, 10]) +
              b"Attach an empty IDE hard disk and Ziggurat keeps your files on it." + bytes([13, 10]))
    iso_size = make_iso(bytes(disk), readme)
    kept = len([e for e in existing if e[0] == 1 and not is_system(e[1])])
    print("wrote ziggurat.img: kernel %d KB (load %#x, entry %#x, %d KB in memory), %d files%s"
          % (len(image) // 1024, load, entry, memsize // 1024, len([e for e in entries if e[0] == 1]),
             ", kept %d of yours" % kept if kept else ""))
    print("wrote ziggurat.iso: %d MB (bootable CD for VMs)" % (iso_size >> 20))

    if mode in ("run", "iso"):
        qemu = shutil.which("qemu-system-x86_64") or r"C:\Program Files\qemu\qemu-system-x86_64.exe"
        media = ["-cdrom", ISO, "-boot", "d"] if mode == "iso" else ["-drive", "file=%s,format=raw,if=ide" % IMG]
        cmd = [qemu, *media, "-m", "512M",
               "-rtc", "base=localtime", "-name", "Ziggurat",
               "-serial", "file:" + os.path.join(BUILD, "serial.log"),
               "-audiodev", "dsound,id=snd0", "-machine", "pc,pcspk-audiodev=snd0",
               "-device", "AC97,audiodev=snd0"]
        accel = os.environ.get("ZIG_ACCEL")
        cmd += ["-accel", accel] if accel else ["-accel", "whpx,kernel-irqchip=off", "-accel", "tcg"]
        subprocess.Popen(cmd, cwd=ROOT)


if __name__ == "__main__":
    main()
