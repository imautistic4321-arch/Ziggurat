// Swarm - hold off waves of bugs that march, then dive at you.
// Left/Right move, Space shoots, P pauses, Esc quits.
//@ ................
//@ ...a........a...
//@ ....a......a....
//@ ...aaaaaaaaaa...
//@ ..aa.aaaaaa.aa..
//@ .aaaaaaaaaaaaaa.
//@ .a.aaaaaaaaaa.a.
//@ .a.a........a.a.
//@ ....aa....aa....
//@ ................
//@ .......ee.......
//@ .......ee.......
//@ ................
//@ ......9999......
//@ ....99999999....
//@ ...9999999999...

#define W 320
#define H 240
#define NB 40
#define NS 8

struct Bug { float x, y, hx, hy; int alive, kind, dive; float t; };
Bug bugs[40];
float shx[8], shy[8];
int shon[8];
float bx[24], by[24], bvy[24];
int bon[24];
float px, march, dir, stepT, diveT;
int lives, score, wave, best, paused;

void Wave() {
    wave++;
    for (int i = 0; i < NB; i++) {
        Bug *b = &bugs[i];
        b->alive = 1;
        b->kind = i / 10;
        b->hx = 40 + (i % 10) * 24;
        b->hy = 30 + (i / 10) * 20;
        b->x = b->hx; b->y = b->hy;
        b->dive = 0; b->t = 0;
    }
    march = 0; dir = 1; diveT = 2;
}

void DrawBug(int x, int y, int kind, int frame) {
    int c = kind == 0 ? LTRED : kind == 1 ? PINK : kind == 2 ? LTGREEN : LTCYAN;
    Rect(x - 6, y - 3, 12, 6, c);
    Rect(x - 4, y - 6, 8, 3, c);
    Pixel(x - 3, y - 5, BLACK); Pixel(x + 2, y - 5, BLACK);
    if (frame) { Line(x - 6, y + 3, x - 8, y + 6, c); Line(x + 5, y + 3, x + 7, y + 6, c); }
    else { Line(x - 6, y + 3, x - 4, y + 6, c); Line(x + 5, y + 3, x + 3, y + 6, c); }
    Line(x - 3, y - 6, x - 5, y - 9, c); Line(x + 2, y - 6, x + 4, y - 9, c);
}

void Ship(int x, int y) {
    Rect(x - 9, y, 19, 5, LTBLUE);
    Rect(x - 5, y - 4, 11, 4, LTBLUE);
    Rect(x - 1, y - 8, 3, 4, WHITE);
}

int Play1() {
    lives = 3; score = 0; wave = 0; px = W / 2;
    for (int i = 0; i < NS; i++) shon[i] = 0;
    for (int i = 0; i < 24; i++) bon[i] = 0;
    Wave();
    int last = Ticks(), cool = 0, hurt = 0;
    while (lives > 0) {
        int k = ScanKey();
        if (k == KEY_ESC) return 0;
        if (k == 'p' || k == 'P') paused = !paused;
        int now = Ticks();
        float dt = (now - last) / 1000.0;
        last = now;
        if (dt > 0.05) dt = 0.05;
        if (!paused) {
            if (KeyDown(KEY_LEFT)) px -= 150 * dt;
            if (KeyDown(KEY_RIGHT)) px += 150 * dt;
            px = px < 12 ? 12 : px > W - 12 ? W - 12 : px;
            if (cool > 0) cool--;
            if ((KeyDown(' ') || k == ' ') && cool == 0)
                for (int i = 0; i < NS; i++) if (!shon[i]) { shon[i] = 1; shx[i] = px; shy[i] = H - 28; cool = 14; Beep(1400, 12); break; }
            if (hurt > 0) hurt--;
            // the formation sways side to side
            march += dir * (14 + wave * 3) * dt;
            if (march > 30) dir = -1;
            if (march < -30) dir = 1;
            diveT -= dt;
            int alive = 0;
            for (int i = 0; i < NB; i++) {
                Bug *b = &bugs[i];
                if (!b->alive) continue;
                alive++;
                if (b->dive) {
                    b->t += dt;
                    b->y += (70 + wave * 8) * dt;
                    b->x += Sin(b->t * 3) * 90 * dt + (px - b->x) * 0.6 * dt;
                    if (RandInt(0, 200) == 0)
                        for (int j = 0; j < 24; j++) if (!bon[j]) { bon[j] = 1; bx[j] = b->x; by[j] = b->y; bvy[j] = 120; break; }
                    if (b->y > H + 10) { b->dive = 0; b->y = -10; }
                    if (hurt == 0 && FAbs(b->x - px) < 10 && FAbs(b->y - (H - 22)) < 8) { b->alive = 0; lives--; hurt = 90; Beep(90, 200); }
                } else {
                    b->x += (b->hx + march - b->x) * 4 * dt;
                    b->y += (b->hy - b->y) * 4 * dt;
                }
            }
            if (diveT <= 0 && alive) {
                int pick = RandInt(0, NB - 1);
                for (int n = 0; n < NB; n++) {
                    Bug *b = &bugs[(pick + n) % NB];
                    if (b->alive && !b->dive) { b->dive = 1; b->t = 0; Beep(500, 30); break; }
                }
                diveT = 1.8 - wave * 0.12;
                if (diveT < 0.5) diveT = 0.5;
            }
            for (int i = 0; i < NS; i++) {
                if (!shon[i]) continue;
                shy[i] -= 260 * dt;
                if (shy[i] < 0) shon[i] = 0;
                for (int j = 0; j < NB && shon[i]; j++) {
                    Bug *b = &bugs[j];
                    if (b->alive && FAbs(b->x - shx[i]) < 7 && FAbs(b->y - shy[i]) < 6) {
                        b->alive = 0; shon[i] = 0;
                        score += b->dive ? 50 : 10 * (4 - b->kind);
                        Beep(200 + b->kind * 80, 40);
                    }
                }
            }
            for (int j = 0; j < 24; j++) {
                if (!bon[j]) continue;
                by[j] += bvy[j] * dt;
                if (by[j] > H) bon[j] = 0;
                if (hurt == 0 && FAbs(bx[j] - px) < 8 && FAbs(by[j] - (H - 20)) < 6) { bon[j] = 0; lives--; hurt = 90; Beep(90, 200); }
            }
            if (!alive) { Play("T180 O5 C8 E8 G8 >C4"); Wave(); }
        }
        Clear(BLACK);
        for (int i = 0; i < 40; i++) Pixel((i * 73 + now / 40) % W, (i * 151 + now / 25) % H, i % 3 ? DKGRAY : GRAY);
        int frame = (now / 300) % 2;
        for (int i = 0; i < NB; i++) if (bugs[i].alive) DrawBug((int)bugs[i].x, (int)bugs[i].y, bugs[i].kind, frame);
        for (int i = 0; i < NS; i++) if (shon[i]) Rect((int)shx[i] - 1, (int)shy[i] - 4, 2, 6, YELLOW);
        for (int j = 0; j < 24; j++) if (bon[j]) Rect((int)bx[j] - 1, (int)by[j] - 3, 3, 5, LTRED);
        if (hurt == 0 || (hurt / 6) % 2) Ship((int)px, H - 22);
        u8 s[48];
        StrPrint(s, "SCORE %d   WAVE %d", score, wave);
        Text(4, 4, s, WHITE, 1);
        for (int i = 0; i < lives; i++) Rect(W - 14 - i * 14, 4, 10, 6, LTBLUE);
        if (paused) Text(W / 2 - 48, H / 2, "PAUSED", YELLOW, 2);
        Frame();
    }
    if (score > best) { best = score; u8 *t = StrFmt("%d", best); FileWrite("/Home/swarm.hi", t, StrLen(t)); }
    return 1;
}

Window("Swarm", W, H);
u8 *hi = FileRead("/Home/swarm.hi");
if (hi) best = StrToInt(hi);
while (1) {
    Clear(BLACK);
    Text(W / 2 - TextW("SWARM", 5) / 2, 40, "SWARM", LTGREEN, 5);
    for (int i = 0; i < 4; i++) DrawBug(100 + i * 40, 120, i, (Ticks() / 300) % 2);
    u8 s[40];
    StrPrint(s, "best %d", best);
    Text(W / 2 - TextW(s, 1) / 2, 150, s, YELLOW, 1);
    Text(W / 2 - TextW("Left/Right move   Space fire", 1) / 2, 168, "Left/Right move   Space fire", LTGRAY, 1);
    Text(W / 2 - TextW("Enter to start", 2) / 2, 196, "Enter to start", YELLOW, 2);
    Frame();
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    if (k == KEY_ENTER && Play1()) {
        Play("T100 O3 E4 C4 <A2");
        for (int i = 0; i < 120; i++) { Text(W / 2 - TextW("GAME OVER", 3) / 2, 100, "GAME OVER", LTRED, 3); Frame(); }
    }
}
