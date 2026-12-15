// sound.c - PC speaker. Beeps and melodies play in the background from the
// timer interrupt. Melodies use Music Macro Language:
//   C D E F G A B (with # or + sharp, - flat, a length like C8, dots for 1.5x)
//   R rest, O4 octave, < > octave down/up, L8 default length, T120 tempo
#include "kernel.h"

#define NQ 512

typedef struct { u16 hz; u16 ms; } Note;

static Note q[NQ];
static volatile int qh, qt;
static volatile u64 note_end;
static volatile bool playing;

static void speaker(u32 hz) {
    ac97_tone(hz);               // the real sound card plays it too
    if (!hz) {
        outb(0x61, inb(0x61) & 0xFC);
        return;
    }
    u32 div = 1193182 / hz;
    if (div < 1) div = 1;
    if (div > 65535) div = 65535;
    outb(0x43, 0xB6);
    outb(0x42, div & 0xFF);
    outb(0x42, div >> 8);
    outb(0x61, inb(0x61) | 3);
}

void sound_init(void) { speaker(0); }

void sound_tone(u32 hz) {
    u64 f = irq_save();
    qh = qt = 0;
    playing = false;
    speaker(hz);
    irq_restore(f);
}

void sound_stop(void) { sound_tone(0); }

bool sound_busy(void) { return playing || qh != qt; }

static void enqueue(u32 hz, u32 ms) {
    u64 f = irq_save();
    int n = (qh + 1) % NQ;
    if (n != qt) {
        q[qh].hz = hz;
        q[qh].ms = ms;
        qh = n;
    }
    irq_restore(f);
}

void sound_beep(u32 hz, u32 ms) { enqueue(hz, ms); }

// called every millisecond
void sound_tick(void) {
    static int pump;
    if (++pump >= 4) { pump = 0; ac97_pump(); }
    if (playing && g_ticks < note_end) return;
    if (qt == qh) {
        if (playing) {
            speaker(0);
            playing = false;
        }
        return;
    }
    Note n = q[qt];
    qt = (qt + 1) % NQ;
    speaker(n.hz);
    note_end = g_ticks + n.ms;
    playing = true;
}

// semitone frequencies of octave 4 (C4 .. B4), times 100
static const u32 oct4[12] = { 26163, 27718, 29366, 31113, 32963, 34923, 36999, 39200, 41530, 44000, 46616, 49388 };

static u32 freq(int semis, int octave) {
    u32 f = oct4[semis];
    while (octave > 4) { f *= 2; octave--; }
    while (octave < 4) { f /= 2; octave++; }
    return f / 100;
}

void sound_play(const char *s) {
    int octave = 4, deflen = 4, tempo = 120;
    static const int base[7] = { 9, 11, 0, 2, 4, 5, 7 };   // A B C D E F G
    while (*s) {
        char c = toupper(*s++);
        if (c == ' ' || c == '|' || c == ',') continue;
        if (c == '<') { if (octave > 1) octave--; continue; }
        if (c == '>') { if (octave < 7) octave++; continue; }
        int num = -1;
        const char *after;
        if (c == 'O' || c == 'L' || c == 'T') {
            num = (int)strtoll(s, &after, 10);
            if (after == s) continue;
            s = after;
            if (c == 'O') octave = CLAMP(num, 1, 7);
            else if (c == 'L') deflen = CLAMP(num, 1, 64);
            else tempo = CLAMP(num, 32, 400);
            continue;
        }
        int semi = -1;
        if (c >= 'A' && c <= 'G') {
            semi = base[c - 'A'];
            if (*s == '#' || *s == '+') { semi++; s++; }
            else if (*s == '-') { semi--; s++; }
        } else if (c != 'R' && c != 'P') {
            continue;
        }
        int len = deflen;
        if (isdigit(*s)) {
            len = (int)strtoll(s, &after, 10);
            s = after;
            if (len < 1) len = 1;
        }
        u32 ms = 240000 / (tempo * len);
        u32 extra = ms / 2;
        while (*s == '.') { ms += extra; extra /= 2; s++; }
        int oct = octave;
        if (semi < 0) { semi += 12; oct--; }
        if (semi > 11) { semi -= 12; oct++; }
        if (c == 'R' || c == 'P') enqueue(0, ms);
        else {
            u32 on = ms * 7 / 8;
            enqueue(freq(semi, oct), on);
            enqueue(0, ms - on);
        }
    }
}
