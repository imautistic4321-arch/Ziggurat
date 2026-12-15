// Rocks - blast drifting rocks; big ones split into smaller ones.
// Left/Right turn, Up thrusts, Space fires, Esc quits. The screen wraps around.
//@ ................
//@ .....7777.......
//@ ...777777777....
//@ ..77778777777...
//@ ..777777777877..
//@ ...777877777....
//@ ....7777777.....
//@ ................
//@ .........f......
//@ ........fff.....
//@ ........f.f.....
//@ .......f...f....
//@ .......f.e.f....
//@ ......ff...ff...
//@ ................
//@ ................

#define W 360
#define H 260
#define NR 40
#define NB 10

struct Rock { float x, y, vx, vy, r, spin; int alive, sides; };
Rock rocks[40];
float roff[40][10];     // each rock's bumpy outline
float bxs[10], bys[10], bvx[10], bvy[10], blife[10];
float sx, sy, svx, svy, ang;
int lives, score, level, best, safe;

void AddRock(float x, float y, float r) {
    for (int i = 0; i < NR; i++) {
        Rock *k = &rocks[i];
        if (k->alive) continue;
        k->alive = 1; k->x = x; k->y = y; k->r = r;
        float a = RandFloat() * TAU, v = 20 + RandFloat() * (60 - r) + level * 4;
        k->vx = Cos(a) * v; k->vy = Sin(a) * v;
        k->spin = (RandFloat() - 0.5) * 2;
        k->sides = 9;
        for (int j = 0; j < 9; j++) roff[i][j] = 0.75 + RandFloat() * 0.4;
        return;
    }
}

void Level() {
    level++;
    for (int i = 0; i < NR; i++) rocks[i].alive = 0;
    for (int i = 0; i < 3 + level; i++) {
        float x = RandInt(0, W), y = RandInt(0, H);
        if (Dist(x, y, sx, sy) < 80) { x += W / 2; if (x >= W) x -= W; }
        AddRock(x, y, 26);
    }
}

void Wrap(float *x, float *y) {
    if (*x < 0) *x += W;
    if (*x >= W) *x -= W;
    if (*y < 0) *y += H;
    if (*y >= H) *y -= H;
}

void DrawRock(int i, float t) {
    Rock *k = &rocks[i];
    float a0 = t * k->spin;
    for (int j = 0; j < 9; j++) {
        float a1 = a0 + j * TAU / 9, a2 = a0 + (j + 1) * TAU / 9;
        float r1 = k->r * roff[i][j], r2 = k->r * roff[i][(j + 1) % 9];
        Line((int)(k->x + Cos(a1) * r1), (int)(k->y + Sin(a1) * r1), (int)(k->x + Cos(a2) * r2), (int)(k->y + Sin(a2) * r2), LTGRAY);
    }
}

void Split(int i) {
    Rock *k = &rocks[i];
    k->alive = 0;
    score += k->r > 20 ? 20 : k->r > 12 ? 50 : 100;
    Beep(k->r > 20 ? 80 : k->r > 12 ? 140 : 220, 60);
    if (k->r > 12) { AddRock(k->x, k->y, k->r * 0.55); AddRock(k->x, k->y, k->r * 0.55); }
}

int Game() {
    lives = 3; score = 0; level = 0;
    sx = W / 2; sy = H / 2; svx = 0; svy = 0; ang = -PI / 2; safe = 120;
    for (int i = 0; i < NB; i++) blife[i] = 0;
    Level();
    int last = Ticks(), cool = 0;
    while (lives > 0) {
        int k = ScanKey();
        if (k == KEY_ESC) { Silence(); return 0; }
        int now = Ticks();
        float dt = (now - last) / 1000.0;
        last = now;
        if (dt > 0.05) dt = 0.05;
        if (KeyDown(KEY_LEFT)) ang -= 4 * dt;
        if (KeyDown(KEY_RIGHT)) ang += 4 * dt;
        int thrust = KeyDown(KEY_UP);
        if (thrust) { svx += Cos(ang) * 160 * dt; svy += Sin(ang) * 160 * dt; Sound(70); } else Silence();
        svx *= 0.995; svy *= 0.995;
        sx += svx * dt; sy += svy * dt;
        Wrap(&sx, &sy);
        if (cool > 0) cool--;
        if ((KeyDown(' ') || k == ' ') && cool == 0)
            for (int i = 0; i < NB; i++) if (blife[i] <= 0) {
                bxs[i] = sx + Cos(ang) * 8; bys[i] = sy + Sin(ang) * 8;
                bvx[i] = svx + Cos(ang) * 260; bvy[i] = svy + Sin(ang) * 260;
                blife[i] = 0.9; cool = 10; Beep(1200, 10);
                break;
            }
        if (safe > 0) safe--;
        int alive = 0;
        for (int i = 0; i < NR; i++) {
            Rock *r = &rocks[i];
            if (!r->alive) continue;
            alive++;
            r->x += r->vx * dt; r->y += r->vy * dt;
            Wrap(&r->x, &r->y);
            if (safe == 0 && Dist(r->x, r->y, sx, sy) < r->r * 0.85 + 5) {
                lives--; safe = 150; Play("T120 O3 C8 <G8 E4");
                sx = W / 2; sy = H / 2; svx = 0; svy = 0;
            }
        }
        for (int b = 0; b < NB; b++) {
            if (blife[b] <= 0) continue;
            blife[b] -= dt;
            bxs[b] += bvx[b] * dt; bys[b] += bvy[b] * dt;
            Wrap(&bxs[b], &bys[b]);
            for (int i = 0; i < NR; i++)
                if (rocks[i].alive && Dist(rocks[i].x, rocks[i].y, bxs[b], bys[b]) < rocks[i].r * 0.9) { Split(i); blife[b] = 0; break; }
        }
        if (!alive) { Play("T180 O5 C8 G8 >C4"); Level(); safe = 90; }
        Clear(BLACK);
        float t = now / 1000.0;
        for (int i = 0; i < NR; i++) if (rocks[i].alive) DrawRock(i, t);
        for (int b = 0; b < NB; b++) if (blife[b] > 0) Rect((int)bxs[b], (int)bys[b], 2, 2, YELLOW);
        if (safe == 0 || (safe / 5) % 2) {
            float c = Cos(ang), s = Sin(ang);
            int x1 = (int)(sx + c * 10), y1 = (int)(sy + s * 10);
            int x2 = (int)(sx - c * 7 - s * 6), y2 = (int)(sy - s * 7 + c * 6);
            int x3 = (int)(sx - c * 7 + s * 6), y3 = (int)(sy - s * 7 - c * 6);
            Line(x1, y1, x2, y2, WHITE); Line(x2, y2, x3, y3, WHITE); Line(x3, y3, x1, y1, WHITE);
            if (thrust && (now / 50) % 2) Line((int)(sx - c * 8), (int)(sy - s * 8), (int)(sx - c * 14), (int)(sy - s * 14), ORANGE);
        }
        u8 str[48];
        StrPrint(str, "%d", score);
        Text(6, 6, str, WHITE, 2);
        StrPrint(str, "level %d", level);
        Text(W - 70, 6, str, LTGRAY, 1);
        for (int i = 0; i < lives; i++) Tri(W / 2 - 20 + i * 14, 6, W / 2 - 25 + i * 14, 16, W / 2 - 15 + i * 14, 16, WHITE);
        Frame();
    }
    Silence();
    if (score > best) { best = score; u8 *t2 = StrFmt("%d", best); FileWrite("/Home/rocks.hi", t2, StrLen(t2)); }
    return 1;
}

Window("Rocks", W, H);
u8 *hi = FileRead("/Home/rocks.hi");
if (hi) best = StrToInt(hi);
level = 0;
for (int i = 0; i < 6; i++) AddRock(RandInt(0, W), RandInt(0, H), 10 + RandInt(0, 16));
while (1) {
    int now = Ticks();
    Clear(BLACK);
    for (int i = 0; i < NR; i++) if (rocks[i].alive) {
        rocks[i].x += rocks[i].vx / 60; rocks[i].y += rocks[i].vy / 60;
        Wrap(&rocks[i].x, &rocks[i].y);
        DrawRock(i, now / 1000.0);
    }
    Text(W / 2 - TextW("ROCKS", 5) / 2, 60, "ROCKS", WHITE, 5);
    u8 s[40];
    StrPrint(s, "best %d", best);
    Text(W / 2 - TextW(s, 1) / 2, 130, s, YELLOW, 1);
    Text(W / 2 - TextW("Left/Right turn  Up thrust  Space fire", 1) / 2, 150, "Left/Right turn  Up thrust  Space fire", LTGRAY, 1);
    Text(W / 2 - TextW("Enter to start", 2) / 2, 190, "Enter to start", YELLOW, 2);
    Frame();
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    if (k == KEY_ENTER && Game()) {
        for (int i = 0; i < 120; i++) { Text(W / 2 - TextW("GAME OVER", 3) / 2, 110, "GAME OVER", LTRED, 3); Frame(); }
    }
}
