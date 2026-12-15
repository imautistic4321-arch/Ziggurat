// Music - a jukebox. Melodies are written in Music Macro Language:
// notes C D E F G A B (# sharp, - flat), a number for the length (4 = quarter),
// R rest, O4 octave, < and > octave down/up, T tempo, L default length.
// Press 1-8 or click a song to play, S stops, A plays them all, Esc quits.
// icon for the game menu:
//@ ................
//@ .........1111111
//@ .........1111111
//@ .........1.....1
//@ .........1.....1
//@ .........1.....1
//@ .........1.....1
//@ .........1.....1
//@ .........1.....1
//@ .........1.....1
//@ .......111...111
//@ ......1111..1111
//@ ......1111..1111
//@ .......11....11.
//@ ................
//@ ................

#define NS 8
#define W 320
#define H 230
u8 *names[8] = { "Ode to Joy", "Fur Elise", "Greensleeves", "The Entertainer", "Korobeiniki",
                 "Twinkle Twinkle", "Scale", "Ziggurat Jingle" };
u8 *tunes[8] = {
    "T140 O4 E E F G G F E D C C D E E. D8 D2 E E F G G F E D C C D E D. C8 C2",
    "T130 O5 L16 E D# E D# E <B >D C <A8 R C E A B8 R E G# B >C8 R <E >E D# E D# E <B >D C <A8 R C E A B8 R E >C <B A4",
    "T110 O4 L8 A4 >C4 D E. F16 E4 D4 <B4 G. A16 B4 >C4 <A4 A. G#16 A4 B4 G#4 E4 A4 >C4 D E. F16 E4 D4 <B4 G. A16 B4 >C. <B16 A4 G#4 F#16 G#16 A2.",
    "T150 O4 L16 D D# E >C8 <E >C8 <E >C4. C D D# E C D E8 <B >D8 C4",
    "T140 O5 E4 <B8 >C8 D4 C8 <B8 A4 A8 >C8 E4 D8 C8 <B4. >C8 D4 E4 C4 <A4 A2",
    "T120 O4 C C G G A A G2 F F E E D D C2 G G F F E E D2 G G F F E E D2 C C G G A A G2 F F E E D D C2",
    "T200 O4 C D E F G A B >C <B A G F E D C2",
    "T160 O4 C8 E8 G8 >C8 <G8 E8 C4 R8 D8 F8 A8 >D8 <A8 F8 D4 R8 <G8 B8 >D8 G8 D8 <B8 G2",
};
int playing = -1, all, started;
float bars[24];

void Start(int i) { Silence(); playing = i; Play(tunes[i]); started = Ticks(); }

Window("Music", W, H);
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) { Silence(); Exit(); }
    if (k >= '1' && k <= '8') { all = 0; Start(k - '1'); }
    if (k == 's' || k == 'S') { Silence(); playing = -1; all = 0; }
    if (k == 'a' || k == 'A') { all = 1; Start(0); }
    int mx = MouseX(), my = MouseY();
    if (MouseClick()) for (int i = 0; i < NS; i++) if (my >= 26 + i * 16 && my < 40 + i * 16 && mx < W - 10) { all = 0; Start(i); }
    if (playing >= 0 && !IsPlaying() && Ticks() - started > 300) {
        if (all && playing < NS - 1) Start(playing + 1);
        else { playing = -1; all = 0; }
    }
    Clear(Rgb(20, 20, 40));
    Text(10, 8, "JUKEBOX", YELLOW, 1);
    Text(W - TextW("1-8 play  A all  S stop", 1) - 8, 8, "1-8 play  A all  S stop", GRAY, 1);
    for (int i = 0; i < NS; i++) {
        u8 buf[48];
        StrPrint(buf, "%d  %s", i + 1, names[i]);
        int y = 28 + i * 16;
        int hover = my >= y - 2 && my < y + 12 && mx < W - 10;
        if (i == playing) Rect(6, y - 3, W - 12, 14, BLUE);
        else if (hover) Rect(6, y - 3, W - 12, 14, Rgb(45, 45, 80));
        Text(12, y, buf, i == playing ? YELLOW : LTGRAY, 1);
        if (i == playing) Text(W - 30, y, (Ticks() / 300) % 2 ? ">>" : "> ", LTGREEN, 1);
    }
    // the visualizer: bars jump while music plays and settle when it stops
    for (int i = 0; i < 24; i++) {
        float want = playing >= 0 ? 4 + RandInt(0, 40) * (0.6 + 0.4 * Sin(Ticks() / 150.0 + i * 0.5)) : 2;
        bars[i] += (want - bars[i]) * 0.3;
        int h = (int)bars[i];
        int c = h > 34 ? LTRED : h > 22 ? YELLOW : LTGREEN;
        Rect(10 + i * 12, H - 8 - h, 10, h, playing >= 0 ? c : DKGRAY);
    }
    Frame();
}
