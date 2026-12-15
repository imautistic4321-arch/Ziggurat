// Pong - first to 7 wins. Move with the mouse, W/S or the arrow keys. Esc quits.
// icon for the game menu:
//@ ................
//@ ................
//@ ..........8.....
//@ .b............c.
//@ .b........8...c.
//@ .b............c.
//@ .b........8...c.
//@ .b.....ff.....c.
//@ .b.....ff.8...c.
//@ ..............c.
//@ ..........8.....
//@ ................
//@ ..........8.....
//@ ................
//@ ..........8.....
//@ ................

#define WW 320
#define WH 200
#define PH 32

float bx, by, bvx, bvy;
float py, cy;
int ps, cs;
int serveWait;

void Serve(int toward) {
    bx = WW / 2;
    by = WH / 2;
    float ang = RandFloat() * 0.8 - 0.4;
    bvx = 2.6 * toward;
    bvy = Sin(ang) * 3;
    serveWait = 60;
}

void Draw() {
    Clear(BLACK);
    for (int y = 4; y < WH; y += 12) Rect(WW / 2 - 1, y, 2, 6, DKGRAY);
    u8 buf[8];
    StrPrint(buf, "%d", ps);
    Text(WW / 2 - 40 - TextW(buf, 3) / 2, 10, buf, LTGRAY, 3);
    StrPrint(buf, "%d", cs);
    Text(WW / 2 + 40 - TextW(buf, 3) / 2, 10, buf, LTGRAY, 3);
    Rect(8, (int)py - PH / 2, 5, PH, LTCYAN);
    Rect(WW - 13, (int)cy - PH / 2, 5, PH, LTRED);
    if (serveWait == 0 || serveWait % 20 < 10) Rect((int)bx - 3, (int)by - 3, 6, 6, WHITE);
}

void Winner(u8 *msg, int c) {
    Draw();
    Rect(60, 80, 200, 40, BLACK);
    Box(60, 80, 200, 40, c);
    Text(160 - TextW(msg, 2) / 2, 88, msg, c, 2);
    Frame();
    Play("T180 O4 C8 E8 G8 >C4");
    Sleep(2500);
    ps = 0;
    cs = 0;
}

Window("Pong", WW, WH);
py = WH / 2;
cy = WH / 2;
Serve(1);
int lastMy = MouseY();
while (1) {
    if (ScanKey() == KEY_ESC) Exit();
    // player: keys, or the mouse when it moves
    if (KeyDown('w') || KeyDown(KEY_UP)) py -= 4;
    if (KeyDown('s') || KeyDown(KEY_DOWN)) py += 4;
    int my = MouseY();
    if (my != lastMy && my >= 0 && my < WH) py = my;
    lastMy = my;
    if (py < PH / 2) py = PH / 2;
    if (py > WH - PH / 2) py = WH - PH / 2;
    // computer: follows the ball, but not perfectly
    float target = bvx > 0 ? by : WH / 2;
    float d = target - cy;
    float maxs = 2.4 + cs * 0.1;
    if (d > maxs) d = maxs;
    if (d < -maxs) d = -maxs;
    cy += d;
    if (serveWait > 0) {
        serveWait--;
    } else {
        bx += bvx;
        by += bvy;
        if (by < 3) { by = 3; bvy = -bvy; Beep(300, 20); }
        if (by > WH - 3) { by = WH - 3; bvy = -bvy; Beep(300, 20); }
        if (bvx < 0 && bx < 16 && bx > 6 && FAbs(by - py) < PH / 2 + 3) {
            bvx = -bvx * 1.06;
            bvy = (by - py) / (PH / 2) * 3.2;
            bx = 16;
            Beep(660, 25);
        }
        if (bvx > 0 && bx > WW - 16 && bx < WW - 6 && FAbs(by - cy) < PH / 2 + 3) {
            bvx = -bvx * 1.06;
            bvy = (by - cy) / (PH / 2) * 3.2;
            bx = WW - 16;
            Beep(520, 25);
        }
        if (bvx > 7) bvx = 7;
        if (bvx < -7) bvx = -7;
        if (bx < -10) { cs++; Beep(150, 200); Serve(1); }
        if (bx > WW + 10) { ps++; Beep(990, 120); Serve(-1); }
    }
    if (ps == 7) Winner("YOU WIN", LTGREEN);
    if (cs == 7) Winner("CPU WINS", LTRED);
    Draw();
    Frame();
}
