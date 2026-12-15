// kernel.h - shared types and the interface of every kernel module.
#pragma once

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long long u64;
typedef signed char        i8;
typedef short              i16;
typedef int                i32;
typedef long long          i64;
typedef u64                usize;
typedef _Bool              bool;
#define true  1
#define false 0
#define NULL  ((void *)0)

typedef __builtin_va_list va_list;
#define va_start(v, l) __builtin_va_start(v, l)
#define va_end(v)      __builtin_va_end(v)
#define va_arg(v, t)   __builtin_va_arg(v, t)
#define va_copy(d, s)  __builtin_va_copy(d, s)

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

#define OS_NAME    "Ziggurat"
#define OS_VERSION "1.0"

// ------------------------------------------------------------------ boot

typedef struct __attribute__((packed)) {
    u32 magic, e820_count;
    u64 e820_addr, fb_addr;
    u32 pitch, width, height, bpp;
    u64 kstart, kend;
    u32 drive, pad;
    u64 font8, font16;
    u64 fs_addr, fs_size;            // file system image preloaded by stage 2 (0 if none)
} BootInfo;

typedef struct __attribute__((packed)) {
    u64 base, len;
    u32 type, attr;
} E820Entry;

// ------------------------------------------------------------------ cpu / io

// every port access is logged for the activity screen (activity.c)
typedef struct { u64 tick; u16 port; u8 out, size; u32 val; u32 count; } IoEvent;
#define IO_RING 64
void io_note(u16 port, u32 val, int out, int size);
static inline void outb(u16 p, u8 v)  { __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(p)); io_note(p, v, 1, 1); }
static inline void outw(u16 p, u16 v) { __asm__ volatile("outw %0, %1" :: "a"(v), "Nd"(p)); io_note(p, v, 1, 2); }
static inline void outl(u16 p, u32 v) { __asm__ volatile("outl %0, %1" :: "a"(v), "Nd"(p)); io_note(p, v, 1, 4); }
static inline u8  inb(u16 p) { u8 v;  __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); io_note(p, v, 0, 1); return v; }
static inline u16 inw(u16 p) { u16 v; __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(p)); io_note(p, v, 0, 2); return v; }
static inline u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(p)); io_note(p, v, 0, 4); return v; }
static inline void io_wait(void) { outb(0x80, 0); }
static inline void cpu_cli(void) { __asm__ volatile("cli"); }
static inline void cpu_sti(void) { __asm__ volatile("sti"); }
static inline void cpu_hlt(void) { __asm__ volatile("sti; hlt"); }
static inline u64 irq_save(void) { u64 f; __asm__ volatile("pushfq; pop %0; cli" : "=r"(f) :: "memory"); return f; }
static inline void irq_restore(u64 f) { if (f & 0x200) cpu_sti(); }

typedef struct {
    u64 r15, r14, r13, r12, r11, r10, r9, r8;
    u64 rdi, rsi, rbp, rbx, rdx, rcx, rax;
    u64 vector, error;
    u64 rip, cs, rflags, rsp, ss;
} IntFrame;

typedef struct { int year, month, day, hour, min, sec; } DateTime;

// entry.asm
int  k_setjmp(u64 buf[10]);
void k_longjmp(u64 buf[10], int value) __attribute__((noreturn));
void ctx_switch(u64 *save_rsp, u64 new_rsp);
void task_bootstrap(void);
i64  clay_call(void *fn, i64 *args, int n);
void clay_tick_stub(void);
void clay_overflow_stub(void);
void fault_resume_stub(void);

// arch.c
extern volatile u64 g_ticks;          // milliseconds since boot
extern u64 g_ram_bytes;
void arch_init(void);
void paging_init(void);
void panic(const char *fmt, ...) __attribute__((noreturn));
void rtc_now(DateTime *dt);
u32  dt_to_stamp(const DateTime *dt);
void stamp_to_dt(u32 s, DateTime *dt);
void cpu_brand(char *out, usize cap);
void reboot(void) __attribute__((noreturn));
void poweroff(void) __attribute__((noreturn));
u64  rdtsc(void);

// serial.c
void serial_init(void);
void serial_write(const char *s, usize n);
void serial_poll(void);
void klog(const char *fmt, ...);

// ------------------------------------------------------------------ lib.c

void *memset(void *d, int c, usize n);
void *memcpy(void *d, const void *s, usize n);
void *memmove(void *d, const void *s, usize n);
int   memcmp(const void *a, const void *b, usize n);
usize strlen(const char *s);
int   strcmp(const char *a, const char *b);
int   strncmp(const char *a, const char *b, usize n);
int   strcasecmp(const char *a, const char *b);
int   strncasecmp(const char *a, const char *b, usize n);
char *strcpy(char *d, const char *s);
usize strlcpy(char *d, const char *s, usize cap);
usize strlcat(char *d, const char *s, usize cap);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *h, const char *n);
char *kstrdup(const char *s);
char *kstrndup(const char *s, usize n);
int   isdigit(int c);
int   isalpha(int c);
int   isalnum(int c);
int   isspace(int c);
int   isxdigit(int c);
int   isupper(int c);
int   tolower(int c);
int   toupper(int c);
i64   strtoll(const char *s, const char **end, int base);
double strtod(const char *s, const char **end);
bool  str_ends_with(const char *s, const char *suffix);

// formatting: the argument source abstracts va_list vs. arrays of i64 (Clay)
typedef struct {
    va_list *ap;
    const i64 *arr;
    int n, i;
} FmtArgs;
int vsnprintf(char *buf, usize cap, const char *fmt, va_list ap);
int snprintf(char *buf, usize cap, const char *fmt, ...);
int fmt_format(char *buf, usize cap, const char *fmt, FmtArgs *args);
int fmt_double(char *buf, usize cap, double v, int prec, char style);

// math.c
double k_sqrt(double x);
double k_sin(double x);
double k_cos(double x);
double k_tan(double x);
double k_atan(double x);
double k_atan2(double y, double x);
double k_exp(double x);
double k_log(double x);
double k_pow(double x, double y);
double k_floor(double x);
double k_ceil(double x);
double k_fabs(double x);
double k_fmod(double x, double y);
u64    k_rand(void);
void   k_srand(u64 seed);

// ------------------------------------------------------------------ heap.c

void  heap_init(BootInfo *bi);
void *kmalloc(usize n);              // owned by the running task, freed when it exits
void *kcalloc(usize n);
void *krealloc(void *p, usize n);
void  kfree(void *p);
void *kmalloc_sys(usize n);          // owned by the system, never freed automatically
void *kcalloc_sys(usize n);
void *krealloc_sys(void *p, usize n);
void  heap_set_owner(void *p, int owner);
void  heap_free_owner(int owner);
void  heap_stats(u64 *total, u64 *used, u64 *blocks);
bool  heap_valid(const void *p);

// ------------------------------------------------------------------ input.c

enum {
    KEY_BKSP = 8, KEY_TAB = 9, KEY_ENTER = 10, KEY_ESC = 27, KEY_SPACE = 32,
    KEY_UP = 0x101, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_HOME, KEY_END,
    KEY_PGUP, KEY_PGDN, KEY_INS, KEY_DEL,
    KEY_F1 = 0x111, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8,
    KEY_F9, KEY_F10, KEY_F11, KEY_F12,
    KEY_SHIFT = 0x120, KEY_CTRL, KEY_ALT, KEY_PRTSC,
    KEY_COUNT = 0x130,
};
#define MOD_SHIFT 1
#define MOD_CTRL  2
#define MOD_ALT   4

enum { EV_NONE, EV_KEY, EV_KEYUP, EV_MDOWN, EV_MUP, EV_MMOVE, EV_WHEEL, EV_RESIZE, EV_CLOSE };

typedef struct {
    u8  type;
    u8  mods;
    u16 key;            // EV_KEY: key code (character or KEY_*), EV_MDOWN/UP: button bit
    i16 x, y;           // mouse position (screen for the raw queue, client area in windows)
    i16 wheel;
} Event;

extern volatile u8 g_keydown[KEY_COUNT];
extern volatile int g_mouse_x, g_mouse_y, g_mouse_btn;
extern bool g_mouse_absolute;
void input_init(void);
void kbd_irq(void);
void mouse_irq(void);
void input_push(const Event *e);
bool input_poll(Event *e);
u8   input_mods(void);
void key_inject(u16 key, u8 mods);   // used by the serial console

// ------------------------------------------------------------------ gfx.c

#define SCR_W 640
#define SCR_H 480

enum {
    C_BLACK, C_BLUE, C_GREEN, C_CYAN, C_RED, C_PURPLE, C_ORANGE, C_LTGRAY,
    C_DKGRAY, C_LTBLUE, C_LTGREEN, C_LTCYAN, C_LTRED, C_PINK, C_YELLOW, C_WHITE,
};
#define C_TRANSPARENT (-1)
#define GRAY(n) (232 + (n))           // n = 0..23, dark to light

typedef struct {
    u8 *px;
    int w, h;
    int cx0, cy0, cx1, cy1;           // clip rectangle (inclusive start, exclusive end)
    volatile bool dirty;
} Canvas;

extern u32 g_palette[256];
extern u8 g_font8[256 * 8];
extern u8 g_font16[256 * 16];
void gfx_init(BootInfo *bi);
void gfx_present(const u8 *frame);   // 640x480 indexed -> screen
void gfx_set_palette(int i, int r, int g, int b);
void gfx_default_palette(void);
extern int g_palette_task;
int  gfx_rgb(int r, int g, int b);   // nearest palette index
bool canvas_init(Canvas *c, int w, int h, bool sys);
void canvas_free(Canvas *c);
void canvas_unclip(Canvas *c);
void canvas_clip(Canvas *c, int x, int y, int w, int h);
void g_clear(Canvas *c, int color);
void g_pixel(Canvas *c, int x, int y, int color);
int  g_get(Canvas *c, int x, int y);
void g_hline(Canvas *c, int x0, int x1, int y, int color);
void g_vline(Canvas *c, int x, int y0, int y1, int color);
void g_line(Canvas *c, int x0, int y0, int x1, int y1, int color);
void g_rect(Canvas *c, int x, int y, int w, int h, int color);
void g_box(Canvas *c, int x, int y, int w, int h, int color);
void g_circle(Canvas *c, int cx, int cy, int r, int color);
void g_disc(Canvas *c, int cx, int cy, int r, int color);
void g_tri(Canvas *c, int x0, int y0, int x1, int y1, int x2, int y2, int color);
void g_char(Canvas *c, int x, int y, u8 ch, int fg, int bg);
int  g_text(Canvas *c, int x, int y, const char *s, int fg, int bg);
int  g_textn(Canvas *c, int x, int y, const char *s, int n, int fg, int bg);
void g_char_big(Canvas *c, int x, int y, u8 ch, int fg, int scale);
int  g_text_big(Canvas *c, int x, int y, const char *s, int fg, int scale);
void g_char16(Canvas *c, int x, int y, u8 ch, int fg, int bg);
int  g_text16(Canvas *c, int x, int y, const char *s, int fg, int bg);
void g_sprite(Canvas *c, int x, int y, const u8 *data, int w, int h, int scale);
void g_blit(Canvas *dst, int x, int y, const Canvas *src);
void g_logo(Canvas *c, int x, int y, int scale);

// ------------------------------------------------------------------ task.c

#define MAX_TASKS 64
enum { TS_FREE, TS_READY, TS_SLEEP, TS_DEAD };

struct Window;
struct Term;
struct ClayCtx;

typedef struct Task {
    int id;
    char name[32];
    int state;
    u64 rsp;
    u8 *stack;
    usize stack_size;
    u8 *fx;                          // 512-byte FXSAVE area, 16-aligned
    u8 *fx_raw;
    u64 wake;
    struct Task *parent;
    int parent_id;
    struct Window *win;              // main window (terminal or canvas)
    struct Window *gwin;             // canvas Clay code draws on
    bool is_shell;
    struct Term *term;               // terminal this task prints into (may belong to a parent)
    bool own_term;
    struct ClayCtx *clay;
    char cwd[192];
    void (*entry)(void *);
    void *arg;
    volatile bool kill;
    volatile bool brk;               // Ctrl+C
    u64 *catch_buf;                  // k_setjmp buffer for recoverable faults
    char fault[160];
    bool system;                     // cannot be killed
    u64 cpu_ms;                      // timer ticks spent running (activity screen)
    u64 last_frame;
    int mouse_wheel;
    int clicks, rclicks;
    u16 keys[32];
    int kh, kt;
    char argline[160];
    bool used_gfx;
} Task;

extern Task *g_cur;
extern volatile u8 g_resched;
extern volatile u64 g_idle_tsc;
extern u64 g_stack_limit;
void  task_init(void);
Task *task_create(const char *name, void (*entry)(void *), void *arg, Task *parent, usize stack);
void  task_yield(void);
void  task_sleep(u64 ms);
void  task_exit(void) __attribute__((noreturn));
void  task_kill(int id);
Task *task_get(int id);
Task *task_at(int i);
int   task_count(void);
void  task_check(void);              // called from Clay loops
void  task_fault_resume(void);       // after a CPU fault in a task
void  task_raise(const char *msg) __attribute__((noreturn));
void  task_wait_frame(void);

// ------------------------------------------------------------------ wm.c

#define WF_TERMINAL  1               // client is drawn by a Term
#define WF_RESIZABLE 2
#define WF_FLIPPED   4               // owner calls Frame(): show the front buffer
#define WF_CLOSE_EV  8               // close button sends EV_CLOSE instead of killing
#define WF_HIDDEN    16

#define WIN_QSIZE 128

typedef struct Window {
    int id;
    char title[64];
    int x, y, w, h;                  // client area in screen coordinates
    int flags;
    Canvas canvas;                   // drawn by the owner
    Canvas front;                    // shown when WF_FLIPPED
    Task *owner;
    Event q[WIN_QSIZE];
    int qh, qt;
    int mx, my, mbtn;                // mouse inside the client area
    int min_w, min_h;
    bool maximized;
    bool fullscreen;                 // covers the whole screen, bars and all
    int rx, ry, rw, rh;              // size before maximizing
    struct Term *term;
    int ws;                          // desktop tab (workspace) it lives on
    int group;                       // windows sharing a frame as tabs (0 = none)
    bool tab_hidden;                 // a tab that is not the selected one
    char tab_name[16];
} Window;

#define FRAME   8                    // border width (one 8x8 character)
#define TITLE_H 8                    // the top border holds the title / tabs
#define BAR_H   16                   // two status lines at the top
#define TICK_H  8                    // ticker line at the bottom
#define NUM_WS  4

void    wm_init(void);
void    wm_main(void) __attribute__((noreturn));
Window *win_create(Task *owner, const char *title, int x, int y, int w, int h, int flags);
void    win_close(Window *w);
void    win_resize(Window *w, int cw, int ch);
void    win_set_title(Window *w, const char *title);
void    win_focus(Window *w);
bool    win_poll(Window *w, Event *e);
void    win_push(Window *w, const Event *e);
void    win_flip(Window *w);
Window *win_focused(void);
void    win_tab_join(Window *base, Window *w);
Window *win_find_named(const char *task_name);
bool    win_valid(Window *w);   // a visible window whose task has this name
void    wm_dirty(void);
extern int g_cur_ws;
void    wm_center(int *x, int *y, int w, int h);

// ------------------------------------------------------------------ term.c

#define TERM_MAXCOLS 160
#define TERM_LINES   600

typedef struct { u8 ch, fg, bg; } Cell;

typedef struct Term {
    Window *win;
    int cols, rows;
    Cell *buf;                       // TERM_LINES x TERM_MAXCOLS ring
    int top;                         // ring index of line 0
    int nlines;                      // lines in use
    int cx, cy;                      // cursor (cy relative to the newest screenful)
    int fg, bg;
    int scroll;                      // lines scrolled back
    bool cursor_on;
    bool dirty;
    char **history;
    int hist_n;
    int prompt_fg;                   // color for readline prompts (-1: current color)
    bool char_wrap;                  // wrap by character instead of by word
    char *cap;                       // capture terminal (no window): output collects here
    u32 cap_len, cap_size;
    const char *feed;                // capture terminal: typed input, one line per readline
    struct TermImg *imgs;            // pictures printed with PrintImg
    int nimg;
    u64 base;                        // number of lines that have scrolled out of the ring
} Term;

typedef struct TermImg { u8 *px; int w, h; u64 line; } TermImg;
#define TERM_MAXIMG 24
void  term_image(Term *t, const u8 *px, int w, int h);   // puts a picture at the cursor

Term *term_create(Window *w);
Term *term_capture_new(u32 size);    // a windowless terminal that records what is printed
void  term_capture_reset(Term *t, const char *feed);
void  term_free(Term *t);
void  term_write(Term *t, const char *s, usize n);
void  term_puts(Term *t, const char *s);
void  term_printf(Term *t, const char *fmt, ...);
void  term_color(Term *t, int fg, int bg);
void  term_clear(Term *t);
void  term_render(Term *t);
void  term_resized(Term *t);
bool  term_readline(Term *t, const char *prompt, char *buf, usize cap, bool history);
int   term_getkey(Term *t);
void  term_handle_scroll(Term *t, const Event *e);

// printing from the running task (goes to its terminal, or its parent's)
extern bool (*term_complete)(Term *t, char *buf, usize cap, int *len, int *pos);
extern void (*term_on_ctrl_t)(Term *t);
void kputs(const char *s);
void kprintf(const char *fmt, ...);
void kputc(char c);
Term *task_term(Task *t, bool create);

// shell.c
void shell_task(void *arg);
void shell_open(const char *cwd);
void shell_open_tab(const char *cwd, Window *join);
bool shell_command(Term *t, const char *line);

// edit.c
void edit_open(const char *path);
void edit_open_new_window(const char *path);

// menu.c - the game menu with icons
void games_open(int tab);
bool icon_from_source(const char *src, u32 len, u8 out[256]);
void g_icon(Canvas *c, int x, int y, const u8 *pix, int scale);
extern const char *sys_icons[][16];
void icon_from_art(const char *const art[16], u8 out[256]);

// image.c - pictures (PNG, JPEG, GIF, BMP, TGA, PSD, HDR, PIC, PNM, QOI, ICO, CUR, PCX)
typedef struct {
    int w, h;
    u8 *rgba;                        // w * h * 4 bytes per frame
    int frames;                      // more than 1 for animated GIFs
    int *delays;                     // ms per frame (GIF)
    char type[12];
} Image;
bool  img_is_image_name(const char *name);
bool  img_find(const char *cwd, const char *name, char *out, usize cap);
bool  img_decode(const u8 *data, u32 len, Image *im, char *err, int errcap);
bool  img_load(const char *cwd, const char *name, Image *im, char *path, usize pathcap, char *err, int errcap);
void  img_free(Image *im);
void  img_fit(int w, int h, int maxw, int maxh, int *ow, int *oh);
u8   *img_render(const Image *im, int frame, int ow, int oh, u32 bg_rgb);
char *img_bareword_fix(const char *src);
void  image_open(const char *path);  // imgview.c: the picture viewer

// kbd.c - keyboard layouts
extern volatile int g_kbd_switch;    // Alt+Shift was pressed: the window manager switches
int  kbd_count(void);
const char *kbd_code(int i);
const char *kbd_name(int i);
int  kbd_find(const char *code);
int  kbd_current(void);
bool kbd_altgr_layout(void);
void kbd_select(int i);
void kbd_toggle(void);
u8   kbd_plain(u8 sc);
int  kbd_translate(u8 sc, bool shift, bool altgr, bool caps, u8 *out);
int  kbd_dead_space(u8 *out);
void kbd_dead_clear(void);
void wm_toast(const char *msg);      // a short message at the top of the screen

// kiln.c - the interactive Clay course
void kiln_open(int mode);            // 0 normal, 1 self-test (runs every solution, logs to serial)

// viewer.c - word-wrapped text viewer
void viewer_open(const char *path);
int  wrap_text(const char *s, int n, int cols, int *starts, int *lens, int max);

// net.c - e1000 network card, ARP, IPv4, UDP, DHCP, DNS, TCP
extern bool g_net_up;
extern u32 g_net_ip, g_net_gw, g_net_dns, g_net_mask;
extern char g_net_status[64];
void net_init(void);
void net_poll(void);
bool net_resolve(const char *host, u32 *ip);
int  tcp_connect(u32 ip, u16 port, int timeout_ms);
int  tcp_send(int s, const void *data, int len);
int  tcp_recv(int s, void *buf, int cap, int timeout_ms);   // >0 bytes, 0 closed, -1 timeout, -2 error
void tcp_close(int s);

// tls.c - TLS 1.3 client (X25519, ChaCha20-Poly1305, SHA-256)
typedef struct Tls Tls;
Tls *tls_connect(int sock, const char *host, char *err, int errcap);
int  tls_send(Tls *t, const void *data, int len);
int  tls_recv(Tls *t, void *buf, int cap, int timeout_ms);
void tls_close(Tls *t);

// browser.c
void browser_open(const char *url);

// bios.c - power-on screen, setup and settings
typedef struct {
    bool fast_boot;
    bool boot_beep;
    bool ticker;
    bool clock24;
    int startup;                     // 0 terminal, 1 game menu, 2 both
    int mouse_speed;                 // 1..4 (PS/2 mouse only)
    int desk_color;                  // 0 white, 1 teal, 2 gray, 3 black
    int kbd, kbd_prev;               // keyboard layout (kbd.c), and the one before it
} Settings;
extern Settings g_settings;
void bios_post(BootInfo *bi);
void settings_load(void);
bool settings_save(void);

// ------------------------------------------------------------------ fs.c

typedef struct FsNode {
    char name[64];
    bool dir;
    u8 *data;
    u32 size, cap;
    u32 mtime;
    struct FsNode *parent, *child, *next;
} FsNode;

void    fs_init(void);
void    fs_load(void);
bool    fs_sync(void);
void    fs_maybe_sync(void);
FsNode *fs_root(void);
bool    fs_abspath(const char *cwd, const char *path, char *out, usize cap);
FsNode *fs_lookup(const char *cwd, const char *path);
FsNode *fs_write(const char *cwd, const char *path, const void *data, u32 len);
FsNode *fs_mkdir(const char *cwd, const char *path);
bool    fs_remove(const char *cwd, const char *path);
bool    fs_move(const char *cwd, const char *from, const char *to);
bool    fs_copy(const char *cwd, const char *from, const char *to);
void    fs_path_of(FsNode *n, char *out, usize cap);
int     fs_count(FsNode *dir);
u32     fs_now(void);
extern bool g_fs_dirty;
extern bool g_fs_disk;
extern bool g_fs_live;                // running from the CD copy, nothing is saved
void    fs_set_boot_copy(u64 addr, u64 size);

// ata.c
bool ata_init(void);
int  ata_probe(int channel, int slave, char *model, int cap, u32 *sectors);   // 0 none, 1 disk, 2 cd
bool ata_blank(void);
bool ata_read(u32 lba, u32 count, void *buf);
bool ata_write(u32 lba, u32 count, const void *buf);

// sound.c
void sound_init(void);
void ac97_init(void);
void ac97_tone(u32 hz);
void ac97_pump(void);
extern bool g_ac97;
void sound_tick(void);
void sound_tone(u32 hz);
void sound_beep(u32 hz, u32 ms);
void sound_play(const char *mml);
void sound_stop(void);
bool sound_busy(void);

// ------------------------------------------------------------------ clay

typedef struct ClayCtx ClayCtx;
ClayCtx *clay_new(void);
void     clay_free(ClayCtx *c);
// compiles and runs source text. Returns false on a compile error (message in err).
bool     clay_run(ClayCtx *c, const char *src, const char *file, bool repl, char *err, usize errcap);
bool     clay_run_file(ClayCtx *c, const char *path, char *err, usize errcap);
bool     clay_check(const char *src, const char *file, char *err, usize errcap, int *line);
void     clay_init(void);
bool     clay_is_known(ClayCtx *c, const char *name);
int      clay_builtin_kind(const char *name, int len);   // for syntax highlighting
const char *clay_builtin_name(int i);
void     clay_uf(ClayCtx *c, const char *name);           // disassemble a function
void     clay_who(ClayCtx *c, const char *filter);        // list what a program defined

// disasm.c
int disasm_one(const u8 *code, u64 addr, char *out, int cap, u64 *note);
int      run_program(const char *path, const char *args, Task *parent);
bool     find_program(const char *cwd, const char *name, char *out, usize cap);

// ------------------------------------------------------------------ activity.c (the no-tabs screen)
#define KLOG_LINES 32
extern IoEvent g_io_ring[IO_RING];
extern u32 g_io_head, g_io_count[4096];
extern u64 g_io_total, g_irq_count[16], g_exc_count, g_disk_reads, g_disk_writes, g_switches;
extern u32 g_disk_last_lba;
void activity_init(void);
void activity_draw(Canvas *c, int y0, int h);
void klog_keep(const char *line);
