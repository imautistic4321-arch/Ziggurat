// Glide - one button: Space (or click) flaps. Slip through the gaps in the pillars.
// Esc quits.
//@ 9999999999999999
//@ 9999999999999999
//@ 666999999999666.
//@ 666999999999666.
//@ 666999999999666.
//@ 666999eee999666.
//@ 66699eeeee49666.
//@ 66699eee0e99666.
//@ 66699eeeee99666.
//@ 666999eee999666.
//@ 6669999999996669
//@ 6669999999996669
//@ 6669999999996669
//@ 666999999999666.
//@ 2222222222222222
//@ 2222222222222222

#define W 300
#define H 240
#define NP 4
#define GAP 70

float py, vy, scroll;
float pipeX[4];
int pipeGap[4], passed[4];
int score, best, dead, started;

void Reset() {
    py = H / 2; vy = 0; scroll = 0; score = 0; dead = 0; started = 0;
    for (int i = 0; i < NP; i++) { pipeX[i] = W + 60 + i * 95; pipeGap[i] = RandInt(50, H - 50 - GAP); passed[i] = 0; }
}

void Pillar(int x, int top, int bottom) {
    Rect(x, 0, 36, top, Rgb(150, 110, 60));
    Rect(x + 4, 0, 6, top, Rgb(190, 150, 90));
    Rect(x - 3, top - 10, 42, 10, Rgb(120, 85, 45));
    Rect(x, bottom, 36, H - 20 - bottom, Rgb(150, 110, 60));
    Rect(x + 4, bottom, 6, H - 20 - bottom, Rgb(190, 150, 90));
    Rect(x - 3, bottom, 42, 10, Rgb(120, 85, 45));
}

void Bird(int x, int y, float v) {
    int wing = (Ticks() / 100) % 2 ? -4 : 3;
    Disc(x, y, 8, YELLOW);
    Disc(x + 4, y - 2, 3, WHITE);
    Pixel(x + 5, y - 2, BLACK);
    Tri(x + 7, y, x + 13, y + 2, x + 7, y + 4, ORANGE);
    Tri(x - 6, y, x + 2, y, x - 3, y + wing, LTRED);
}

void Draw() {
    Clear(Rgb(110, 180, 240));
    for (int i = 0; i < 5; i++) {
        int cx = ((i * 97 - (int)(scroll * 0.3)) % (W + 80) + W + 80) % (W + 80) - 40;
        Disc(cx, 40 + (i % 3) * 20, 14, WHITE); Disc(cx + 14, 44 + (i % 3) * 20, 11, WHITE);
    }
    for (int i = 0; i < NP; i++) Pillar((int)pipeX[i], pipeGap[i], pipeGap[i] + GAP);
    Rect(0, H - 20, W, 20, Rgb(80, 160, 60));
    for (int x = -((int)scroll % 16); x < W; x += 16) Rect(x, H - 20, 8, 3, Rgb(60, 130, 40));
    Bird(70, (int)py, vy);
    u8 s[16];
    StrPrint(s, "%d", score);
    Text(W / 2 - TextW(s, 3) / 2, 12, s, WHITE, 3);
    if (!started) Text(W / 2 - TextW("Space to flap", 2) / 2, H / 2 + 30, "Space to flap", WHITE, 2);
}

Window("Glide", W, H);
u8 *hi = FileRead("/Home/glide.hi");
if (hi) best = StrToInt(hi);
Reset();
int last = Ticks();
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    int flap = k == ' ' || k == KEY_UP || MouseClick();
    int now = Ticks();
    float dt = (now - last) / 1000.0;
    last = now;
    if (dt > 0.05) dt = 0.05;
    if (dead) {
        Draw();
        Rect(W / 2 - 80, 80, 160, 70, BLACK);
        Text(W / 2 - TextW("OUCH", 3) / 2, 88, "OUCH", LTRED, 3);
        u8 s[40];
        StrPrint(s, "score %d  best %d", score, best);
        Text(W / 2 - TextW(s, 1) / 2, 118, s, WHITE, 1);
        Text(W / 2 - TextW("Space again", 1) / 2, 134, "Space again", YELLOW, 1);
        Frame();
        if (flap && now - dead > 600) Reset();
        continue;
    }
    if (flap) { vy = -190; started = 1; Beep(700, 20); }
    if (started) {
        vy += 520 * dt;
        py += vy * dt;
        scroll += 90 * dt;
        for (int i = 0; i < NP; i++) {
            pipeX[i] -= 90 * dt;
            if (pipeX[i] < -45) {
                float far = pipeX[0];
                for (int j = 0; j < NP; j++) if (pipeX[j] > far) far = pipeX[j];
                pipeX[i] = far + 95;
                pipeGap[i] = RandInt(40, H - 60 - GAP);
                passed[i] = 0;
            }
            if (!passed[i] && pipeX[i] + 36 < 62) { passed[i] = 1; score++; Beep(1200, 25); }
            if (pipeX[i] < 78 && pipeX[i] + 36 > 62 && (py - 7 < pipeGap[i] || py + 7 > pipeGap[i] + GAP)) dead = now;
        }
        if (py > H - 28 || py < 0) dead = now;
        if (dead) {
            Play("T150 O4 E8 C8 <G4");
            if (score > best) { best = score; u8 *t = StrFmt("%d", best); FileWrite("/Home/glide.hi", t, StrLen(t)); }
        }
    } else py = H / 2 + Sin(now / 200.0) * 6;
    Draw();
    Frame();
}
