// Stars - fly through space. Up/Down change speed, Esc quits.
// icon for the game menu:
//@ 0000000000000000
//@ 0f00000000007000
//@ 0000000f00000000
//@ 0000000000000000
//@ 0070000000000f00
//@ 000000ff00000000
//@ 000000ff00000700
//@ 0000000000000000
//@ 0f00000000000000
//@ 0000000070000000
//@ 00000f00000000f0
//@ 0000000000000000
//@ 0700000000f00000
//@ 000000000ff00000
//@ 0000f00000000070
//@ 0000000000000000

#define WW 320
#define WH 200
#define N 300

float sx[N], sy[N], sz[N];
float speed = 0.02;

void Place(int i, bool far) {
    sx[i] = RandFloat() * 2 - 1;
    sy[i] = RandFloat() * 2 - 1;
    sz[i] = far ? 1 : RandFloat();
}

for (int i = 0; i < N; i++) Place(i, false);
Window("Stars", WW, WH);
while (1) {
    if (ScanKey() == KEY_ESC) Exit();
    if (KeyDown(KEY_UP) && speed < 0.08) speed += 0.001;
    if (KeyDown(KEY_DOWN) && speed > 0.002) speed -= 0.001;
    Clear(BLACK);
    for (int i = 0; i < N; i++) {
        sz[i] -= speed;
        if (sz[i] <= 0.01) Place(i, true);
        int x = WW / 2 + (int)(sx[i] / sz[i] * 120);
        int y = WH / 2 + (int)(sy[i] / sz[i] * 120);
        if (x < 0 || y < 0 || x >= WW || y >= WH) { Place(i, true); continue; }
        int b = (int)((1 - sz[i]) * 23);
        if (b < 0) b = 0;
        int c = 232 + b;
        if (sz[i] < 0.25) Rect(x, y, 2, 2, c);
        else Pixel(x, y, c);
    }
    Frame();
}
