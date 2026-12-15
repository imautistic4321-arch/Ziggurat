// fs.c - ZigFS: the whole file tree lives in memory and is written back to
// its disk region (LBA 4096, 16 MiB) a moment after anything changes.
//
// Disk format: "ZIGFS001" u32 version, u32 count, u32 payload_len, u32 fnv1a(payload)
// then per entry: u8 type (1 file, 2 dir), u16 path_len, u32 data_len, u32 mtime, path, data.
#include "kernel.h"

#define FS_LBA     4096
#define FS_SECTORS 32768
#define FS_BYTES   ((u64)FS_SECTORS * 512)

static FsNode *root;
bool g_fs_dirty;
bool g_fs_disk;
static u64 dirty_since;

u32 fs_now(void) {
    DateTime dt;
    rtc_now(&dt);
    return dt_to_stamp(&dt);
}

static void mark_dirty(void) {
    g_fs_dirty = true;
    dirty_since = g_ticks;
}

static FsNode *node_new(const char *name, bool dir) {
    FsNode *n = kcalloc_sys(sizeof *n);
    strlcpy(n->name, name, sizeof n->name);
    n->dir = dir;
    n->mtime = fs_now();
    return n;
}

static int node_order(FsNode *a, FsNode *b) {
    if (a->dir != b->dir) return a->dir ? -1 : 1;
    return strcasecmp(a->name, b->name);
}

static void attach(FsNode *dir, FsNode *n) {
    n->parent = dir;
    FsNode **pp = &dir->child;
    while (*pp && node_order(*pp, n) < 0) pp = &(*pp)->next;
    n->next = *pp;
    *pp = n;
}

static void detach(FsNode *n) {
    if (!n->parent) return;
    FsNode **pp = &n->parent->child;
    while (*pp && *pp != n) pp = &(*pp)->next;
    if (*pp) *pp = n->next;
    n->parent = NULL;
    n->next = NULL;
}

static void node_free(FsNode *n) {
    FsNode *c = n->child;
    while (c) {
        FsNode *nx = c->next;
        node_free(c);
        c = nx;
    }
    kfree(n->data);
    kfree(n);
}

FsNode *fs_root(void) { return root; }

static FsNode *child_named(FsNode *dir, const char *name, usize len) {
    for (FsNode *c = dir->child; c; c = c->next)
        if (strlen(c->name) == len && !strncasecmp(c->name, name, len)) return c;
    return NULL;
}

// Joins cwd and path, resolving "." and "..". out always starts with '/'.
bool fs_abspath(const char *cwd, const char *path, char *out, usize cap) {
    char tmp[512];
    if (!path) path = "";
    if (path[0] == '/' || !cwd) strlcpy(tmp, path, sizeof tmp);
    else {
        strlcpy(tmp, cwd, sizeof tmp);
        strlcat(tmp, "/", sizeof tmp);
        strlcat(tmp, path, sizeof tmp);
    }
    // split into components
    const char *parts[64];
    int lens[64], n = 0;
    const char *p = tmp;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != '/') p++;
        int len = (int)(p - s);
        if (len == 1 && s[0] == '.') continue;
        if (len == 2 && s[0] == '.' && s[1] == '.') {
            if (n) n--;
            continue;
        }
        if (n == 64) return false;
        parts[n] = s;
        lens[n++] = len;
    }
    usize o = 0;
    if (cap < 2) return false;
    if (n == 0) {
        out[0] = '/';
        out[1] = 0;
        return true;
    }
    for (int i = 0; i < n; i++) {
        if (o + lens[i] + 2 > cap) return false;
        out[o++] = '/';
        memcpy(out + o, parts[i], lens[i]);
        o += lens[i];
    }
    out[o] = 0;
    return true;
}

static FsNode *walk(const char *abs) {
    FsNode *n = root;
    const char *p = abs;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != '/') p++;
        if (!n->dir) return NULL;
        n = child_named(n, s, p - s);
        if (!n) return NULL;
    }
    return n;
}

FsNode *fs_lookup(const char *cwd, const char *path) {
    char abs[512];
    if (!fs_abspath(cwd, path, abs, sizeof abs)) return NULL;
    return walk(abs);
}

// finds the parent directory of abs and the last component
static FsNode *parent_of(const char *abs, const char **leaf) {
    const char *slash = strrchr(abs, '/');
    *leaf = slash + 1;
    if (!**leaf) return NULL;
    char dir[512];
    usize n = slash - abs;
    memcpy(dir, abs, n);
    dir[n] = 0;
    FsNode *d = walk(n ? dir : "/");
    return d && d->dir ? d : NULL;
}

static bool valid_name(const char *s) {
    if (!*s || strlen(s) >= 64) return false;
    for (; *s; s++)
        if (*s < 32 || *s == '/' || *s == '\\' || *s == ':' || *s == '*' || *s == '?' || *s == '"') return false;
    return true;
}

FsNode *fs_write(const char *cwd, const char *path, const void *data, u32 len) {
    char abs[512];
    if (!fs_abspath(cwd, path, abs, sizeof abs)) return NULL;
    const char *leaf;
    FsNode *dir = parent_of(abs, &leaf);
    if (!dir || !valid_name(leaf)) return NULL;
    FsNode *n = child_named(dir, leaf, strlen(leaf));
    if (n && n->dir) return NULL;
    u8 *buf = kmalloc_sys(len + 1);
    if (!buf) return NULL;
    memcpy(buf, data, len);
    buf[len] = 0;
    if (!n) {
        n = node_new(leaf, false);
        attach(dir, n);
    }
    kfree(n->data);
    n->data = buf;
    n->size = len;
    n->cap = len + 1;
    n->mtime = fs_now();
    mark_dirty();
    return n;
}

FsNode *fs_mkdir(const char *cwd, const char *path) {
    char abs[512];
    if (!fs_abspath(cwd, path, abs, sizeof abs)) return NULL;
    FsNode *n = root;
    const char *p = abs;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != '/') p++;
        FsNode *c = child_named(n, s, p - s);
        if (!c) {
            char name[64];
            usize len = MIN((usize)(p - s), sizeof name - 1);
            memcpy(name, s, len);
            name[len] = 0;
            if (!valid_name(name)) return NULL;
            c = node_new(name, true);
            attach(n, c);
            mark_dirty();
        } else if (!c->dir) {
            return NULL;
        }
        n = c;
    }
    return n;
}

bool fs_remove(const char *cwd, const char *path) {
    FsNode *n = fs_lookup(cwd, path);
    if (!n || n == root) return false;
    detach(n);
    node_free(n);
    mark_dirty();
    return true;
}

static bool is_inside(FsNode *n, FsNode *dir) {
    for (; n; n = n->parent) if (n == dir) return true;
    return false;
}

bool fs_move(const char *cwd, const char *from, const char *to) {
    FsNode *n = fs_lookup(cwd, from);
    if (!n || n == root) return false;
    char abs[512];
    if (!fs_abspath(cwd, to, abs, sizeof abs)) return false;
    FsNode *dest = walk(abs);
    FsNode *dir;
    const char *leaf;
    if (dest && dest->dir) {
        dir = dest;
        leaf = n->name;
    } else {
        dir = parent_of(abs, &leaf);
        if (!dir || !valid_name(leaf)) return false;
    }
    if (is_inside(dir, n)) return false;
    FsNode *clash = child_named(dir, leaf, strlen(leaf));
    if (clash == n) return true;
    if (clash) return false;
    char name[64];
    strlcpy(name, leaf, sizeof name);
    detach(n);
    strlcpy(n->name, name, sizeof n->name);
    attach(dir, n);
    mark_dirty();
    return true;
}

static FsNode *clone(FsNode *n) {
    FsNode *c = node_new(n->name, n->dir);
    c->mtime = n->mtime;
    if (!n->dir) {
        c->data = kmalloc_sys(n->size + 1);
        memcpy(c->data, n->data, n->size);
        c->data[n->size] = 0;
        c->size = n->size;
        c->cap = n->size + 1;
    }
    for (FsNode *k = n->child; k; k = k->next) attach(c, clone(k));
    return c;
}

bool fs_copy(const char *cwd, const char *from, const char *to) {
    FsNode *n = fs_lookup(cwd, from);
    if (!n || n == root) return false;
    char abs[512];
    if (!fs_abspath(cwd, to, abs, sizeof abs)) return false;
    FsNode *dest = walk(abs);
    FsNode *dir;
    const char *leaf;
    if (dest && dest->dir) {
        dir = dest;
        leaf = n->name;
    } else {
        dir = parent_of(abs, &leaf);
        if (!dir || !valid_name(leaf)) return false;
    }
    if (n->dir && is_inside(dir, n)) return false;
    FsNode *old = child_named(dir, leaf, strlen(leaf));
    if (old == n) return false;
    if (old) {
        if (old->dir != n->dir) return false;
        detach(old);
        node_free(old);
    }
    FsNode *c = clone(n);
    strlcpy(c->name, leaf, sizeof c->name);
    attach(dir, c);
    mark_dirty();
    return true;
}

void fs_path_of(FsNode *n, char *out, usize cap) {
    if (!n || n == root) {
        strlcpy(out, "/", cap);
        return;
    }
    char tmp[512];
    tmp[0] = 0;
    for (; n && n != root; n = n->parent) {
        char part[600];
        snprintf(part, sizeof part, "/%s%s", n->name, tmp);
        strlcpy(tmp, part, sizeof tmp);
    }
    strlcpy(out, tmp, cap);
}

int fs_count(FsNode *dir) {
    int n = 0;
    for (FsNode *c = dir ? dir->child : NULL; c; c = c->next) n++;
    return n;
}

// ------------------------------------------------------------------ disk

static u32 fnv1a(const u8 *p, u64 n) {
    u32 h = 2166136261u;
    for (u64 i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

typedef struct {
    u8 *buf;
    u64 len, cap;
    u32 count;
} Ser;

static void ser_put(Ser *s, const void *p, u64 n) {
    if (s->len + n > s->cap) {
        u64 nc = MAX(s->cap * 2, s->len + n + 4096);
        u8 *nb = kmalloc_sys(nc);
        if (!nb) return;
        memcpy(nb, s->buf, s->len);
        kfree(s->buf);
        s->buf = nb;
        s->cap = nc;
    }
    memcpy(s->buf + s->len, p, n);
    s->len += n;
}

static void ser_node(Ser *s, FsNode *n, const char *path) {
    for (FsNode *c = n->child; c; c = c->next) {
        char p[512];
        snprintf(p, sizeof p, "%s/%s", path, c->name);
        u8 type = c->dir ? 2 : 1;
        u16 plen = (u16)strlen(p);
        u32 dlen = c->dir ? 0 : c->size;
        ser_put(s, &type, 1);
        ser_put(s, &plen, 2);
        ser_put(s, &dlen, 4);
        ser_put(s, &c->mtime, 4);
        ser_put(s, p, plen);
        if (dlen) ser_put(s, c->data, dlen);
        s->count++;
        if (c->dir) ser_node(s, c, p);
    }
}

bool fs_sync(void) {
    if (!g_fs_disk) {
        g_fs_dirty = false;
        return false;
    }
    Ser s = { NULL, 0, 0, 0 };
    u8 head[24] = { 0 };
    ser_put(&s, head, 24);
    ser_node(&s, root, "");
    if (!s.buf || s.len > FS_BYTES) {
        klog("fs: image too large (%llu bytes), not saved", s.len);
        kfree(s.buf);
        return false;
    }
    memcpy(s.buf, "ZIGFS001", 8);
    u32 ver = 1, payload = (u32)(s.len - 24), sum = fnv1a(s.buf + 24, s.len - 24);
    memcpy(s.buf + 8, &ver, 4);
    memcpy(s.buf + 12, &s.count, 4);
    memcpy(s.buf + 16, &payload, 4);
    memcpy(s.buf + 20, &sum, 4);
    u64 sectors = (s.len + 511) / 512;
    static const u8 zeros[512];
    u64 body = s.len;
    ser_put(&s, zeros, sectors * 512 - body);
    bool ok = ata_write(FS_LBA, (u32)sectors, s.buf);
    kfree(s.buf);
    g_fs_dirty = false;
    klog("fs: saved %u entries (%llu KB)%s", s.count, (sectors * 512) >> 10, ok ? "" : " - WRITE FAILED");
    return ok;
}

void fs_maybe_sync(void) {
    if (g_fs_dirty && g_ticks - dirty_since > 400) fs_sync();
}

static void make_defaults(void) {
    const char *dirs[] = { "/Home", "/Apps", "/Games", "/Demos", "/Docs" };
    for (int i = 0; i < COUNT(dirs); i++) fs_mkdir("/", dirs[i]);
}

void fs_init(void) {
    root = node_new("", true);
}

static u64 boot_addr, boot_size;
bool g_fs_live;

void fs_set_boot_copy(u64 addr, u64 size) {
    boot_addr = addr;
    boot_size = size;
}

static const char *system_dirs[] = { "/Apps", "/Games", "/Demos", "/Docs" };
static bool system_only;          // parse_image keeps only the system folders

static bool in_system_dir(const char *path) {
    for (int i = 0; i < COUNT(system_dirs); i++) {
        usize n = strlen(system_dirs[i]);
        if (!strncasecmp(path, system_dirs[i], n) && (path[n] == '/' || !path[n])) return true;
    }
    return false;
}

// builds the tree from an image ("ZIGFS001" header + entries)
static bool parse_image(const u8 *buf, u64 avail) {
    if (avail < 24 || memcmp(buf, "ZIGFS001", 8)) return false;
    u32 count, payload, sum;
    memcpy(&count, buf + 12, 4);
    memcpy(&payload, buf + 16, 4);
    memcpy(&sum, buf + 20, 4);
    if (24 + (u64)payload > avail || fnv1a(buf + 24, payload) != sum) return false;
    const u8 *p = buf + 24, *end = buf + 24 + payload;
    for (u32 i = 0; i < count && p + 11 <= end; i++) {
        u8 type = p[0];
        u16 plen;
        u32 dlen, mtime;
        memcpy(&plen, p + 1, 2);
        memcpy(&dlen, p + 3, 4);
        memcpy(&mtime, p + 7, 4);
        p += 11;
        if (p + plen + dlen > end) break;
        char path[512];
        memcpy(path, p, MIN(plen, 511));
        path[MIN(plen, 511)] = 0;
        p += plen;
        if (system_only && !in_system_dir(path)) {
            p += dlen;
            continue;
        }
        FsNode *n = type == 2 ? fs_mkdir("/", path) : fs_write("/", path, p, dlen);
        if (n) n->mtime = mtime;
        p += dlen;
    }
    klog("fs: loaded %u entries", count);
    return true;
}

static bool load_from_disk(void) {
    u8 *first = kmalloc_sys(512);
    bool ok = ata_read(FS_LBA, 1, first) && !memcmp(first, "ZIGFS001", 8);
    u32 payload = 0;
    if (ok) memcpy(&payload, first + 16, 4);
    kfree(first);
    if (!ok || 24 + (u64)payload > FS_BYTES) return false;
    u64 sectors = (24 + (u64)payload + 511) / 512;
    u8 *buf = kmalloc_sys(sectors * 512);
    ok = buf && ata_read(FS_LBA, (u32)sectors, buf) && parse_image(buf, sectors * 512);
    kfree(buf);
    return ok;
}

void fs_load(void) {
    bool disk = ata_init();
    bool have_copy = boot_addr && boot_size;
    if (disk && load_from_disk()) {
        g_fs_disk = true;
        if (have_copy) {
            // the system folders always come from what we booted (a newer CD
            // refreshes them); /Home and /Sys stay as they are on the disk
            u32 before = 0;
            for (int i = 0; i < COUNT(system_dirs); i++) fs_remove("/", system_dirs[i]);
            system_only = true;
            parse_image((const u8 *)boot_addr, boot_size);
            system_only = false;
            (void)before;
        }
    } else if (have_copy && parse_image((const u8 *)boot_addr, boot_size)) {
        if (disk && ata_blank()) {
            // an empty hard disk next to the CD: keep files there from now on
            g_fs_disk = true;
            klog("fs: using the empty hard disk for saving");
        } else {
            g_fs_disk = false;
            g_fs_live = true;
            klog("fs: live mode, changes are not saved");
        }
    } else {
        g_fs_disk = disk;
        klog("fs: no file system found, starting empty");
    }
    bool was_dirty = g_fs_dirty;
    make_defaults();
    fs_mkdir("/", "/Sys");
    // a freshly adopted disk gets written right away
    g_fs_dirty = g_fs_disk && (was_dirty || !disk || g_fs_dirty);
    if (g_fs_disk) {
        u8 *first = kmalloc_sys(512);
        bool has = ata_read(FS_LBA, 1, first) && !memcmp(first, "ZIGFS001", 8);
        kfree(first);
        g_fs_dirty = !has;
    }
}
