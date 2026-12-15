// Fireworks - rockets climb, burst into sparks and fall with a bang.
// Click to launch one where you point, Space for a big volley, Esc quits.
//@ ................
//@ .......e........
//@ ...e...e...e....
//@ ....e..e..e.....
//@ .....e.e.e......
//@ .eeeeeeeeeeeee..
//@ .....e.e.e......
//@ ....e..e..e.....
//@ ...e...e...e....
//@ .......e....d...
//@ ..b........ddd..
//@ .bbb........d...
//@ ..b.............
//@ .......8........
//@ .......8........
//@ .......8........

#define W 360
#define H 260
#define NP 600
#define NR 12

float px[600], py[600], pvx[600], pvy[600], life[600];
int pc[600];
float rx[12], ry[12], rvy[12], rtx[12];
int ron[12], rcol[12];
int palette[7] = { LTRED, YELLOW, LTGREEN, LTCYAN, PINK, ORANGE, WHITE };

void Launch(float x, float target) {
    for (int i = 0; i < NR; i++) if (!ron[i]) {
        ron[i] = 1; rx[i] = x; ry[i] = H; rvy[i] = -(150 + RandInt(0, 60)); rtx[i] = target;
        rcol[i] = palette[RandInt(0, 6)];
        Beep(300 + RandInt(0, 200), 30);
        return;
    }
}

void Burst(float x, float y, int col) {
    int n = 70, ring = RandInt(0, 2) == 0;
    for (int i = 0; i < NP && n > 0; i++) {
        if (life[i] > 0) continue;
        float a = RandFloat() * TAU, s = ring ? 70 : RandFloat() * 90 + 10;
        px[i] = x; py[i] = y; pvx[i] = Cos(a) * s; pvy[i] = Sin(a) * s;
        life[i] = 1.4 + RandFloat(); pc[i] = RandInt(0, 4) == 0 ? WHITE : col;
        n--;
    }
    Beep(60 + RandInt(0, 40), 120);
}

Window("Fireworks", W, H);
int last = Ticks(), nextAuto = 0;
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) { Silence(); Exit(); }
    if (k == ' ') for (int i = 0; i < 6; i++) Launch(40 + i * 56, 60 + RandInt(0, 40));
    if (MouseClick()) Launch(MouseX(), MouseY());
    int now = Ticks();
    float dt = (now - last) / 1000.0;
    last = now;
    if (dt > 0.05) dt = 0.05;
    if (--nextAuto <= 0) { Launch(RandInt(40, W - 40), RandInt(40, 120)); nextAuto = RandInt(40, 110); }
    for (int i = 0; i < NR; i++) {
        if (!ron[i]) continue;
        ry[i] += rvy[i] * dt;
        rvy[i] += 40 * dt;
        if (ry[i] <= rtx[i] || rvy[i] >= -20) { ron[i] = 0; Burst(rx[i], ry[i], rcol[i]); }
    }
    for (int i = 0; i < NP; i++) {
        if (life[i] <= 0) continue;
        life[i] -= dt;
        pvy[i] += 50 * dt;
        pvx[i] *= 0.99; pvy[i] *= 0.99;
        px[i] += pvx[i] * dt; py[i] += pvy[i] * dt;
    }
    Clear(Rgb(5, 5, 25));
    for (int i = 0; i < 30; i++) Pixel((i * 97) % W, (i * 53) % (H - 60), GRAY);
    Rect(0, H - 18, W, 18, Rgb(15, 15, 30));
    for (int x = 0; x < W; x += 30) Rect(x + 4, H - 18 - (x * 7 % 23) - 10, 22, (x * 7 % 23) + 10, Rgb(25, 25, 45));
    for (int i = 0; i < NR; i++) if (ron[i]) { Rect((int)rx[i], (int)ry[i], 2, 4, YELLOW); Pixel((int)rx[i], (int)ry[i] + 6, ORANGE); }
    for (int i = 0; i < NP; i++) {
        if (life[i] <= 0) continue;
        int c = life[i] < 0.4 ? ((now / 60 + i) % 2 ? pc[i] : DKGRAY) : pc[i];
        Pixel((int)px[i], (int)py[i], c);
        if (life[i] > 1.0) Pixel((int)px[i] + 1, (int)py[i], c);
    }
    Text(4, 4, "click: launch   Space: volley", GRAY, 1);
    Frame();
}
