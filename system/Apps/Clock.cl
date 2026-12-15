// Clock - an analog clock. Esc quits.
// icon for the game menu:
//@ .....888888.....
//@ ...88ffffff88...
//@ ..8ffff0ffff8...
//@ .8fffff0fffff8..
//@ .8fffff0fffff8..
//@ 8ffffff0ffffff8.
//@ 8ffffff0ffffff8.
//@ 8ffffff00000ff8.
//@ 8ffffffffffff.f8
//@ 8ffffffffffffff8
//@ .8ffffffffffff8.
//@ .8ffffffffffff8.
//@ ..8ffffffffff8..
//@ ...88ffffff88...
//@ .....888888.....
//@ ................

#define R 80

void Hand(float turn, int len, int width, int color) {
    float a = turn * TAU - PI / 2;
    int x = 100 + (int)(Cos(a) * len), y = 100 + (int)(Sin(a) * len);
    for (int w = -width; w <= width; w++) {
        Line(100 + w, 100, x + w, y, color);
        Line(100, 100 + w, x, y + w, color);
    }
}

Window("Clock", 200, 222);
while (1) {
    if (ScanKey() == KEY_ESC) Exit();
    int h = Hour(), m = Minute(), s = Second();
    Clear(235);
    Disc(100, 100, R + 6, DKGRAY);
    Disc(100, 100, R, WHITE);
    for (int i = 0; i < 60; i++) {
        float a = i * TAU / 60;
        int r0 = i % 5 ? R - 4 : R - 10;
        Line(100 + (int)(Cos(a) * r0), 100 + (int)(Sin(a) * r0), 100 + (int)(Cos(a) * (R - 2)), 100 + (int)(Sin(a) * (R - 2)), i % 5 ? LTGRAY : BLACK);
    }
    Hand(((h % 12) + m / 60.0) / 12, 44, 1, BLACK);
    Hand((m + s / 60.0) / 60, 64, 1, DKGRAY);
    Hand(s / 60.0, 70, 0, RED);
    Disc(100, 100, 4, RED);
    u8 buf[32];
    StrPrint(buf, "%02d:%02d:%02d", h, m, s);
    Text(100 - TextW(buf, 2) / 2, 198, buf, WHITE, 2);
    Frame();
    Sleep(200);
}
