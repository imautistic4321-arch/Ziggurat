// Mandel - the Mandelbrot set. Left click zooms in, right click zooms out,
// R resets, Esc quits.
// icon for the game menu:
//@ 1111111111111111
//@ 1111111111911111
//@ 1111111119991111
//@ 1111111199999111
//@ 1111191100000111
//@ 1111999000000011
//@ 1119990000000001
//@ 1990000000000001
//@ 1119990000000001
//@ 1111999000000011
//@ 1111191100000111
//@ 1111111199999111
//@ 1111111119991111
//@ 1111111111911111
//@ 1111111111111111
//@ 1111111111111111

#define WW 320
#define WH 240
#define ITER 96

float cx = -0.6, cy = 0, scale = 3.2;
int colors[ITER + 1];

for (int i = 0; i < ITER; i++) {
    float t = i / (ITER * 1.0);
    colors[i] = Rgb((int)(9 * (1 - t) * t * t * t * 255), (int)(15 * (1 - t) * (1 - t) * t * t * 255), (int)(8.5 * (1 - t) * (1 - t) * (1 - t) * t * 255));
}
colors[ITER] = BLACK;

Window("Mandel", WW, WH);
int row = 0;
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    if (k == 'r') { cx = -0.6; cy = 0; scale = 3.2; row = 0; }
    int zin = MouseClick(), zout = MouseClick(1);
    if (zin || zout) {
        cx += (MouseX() - WW / 2) * scale / WW;
        cy += (MouseY() - WH / 2) * scale / WW;
        scale = zin ? scale / 3 : scale * 3;
        row = 0;
    }
    // draw a few rows per frame so the window stays responsive
    for (int n = 0; n < 6 && row < WH; n++, row++) {
        float y0 = cy + (row - WH / 2) * scale / WW;
        for (int x = 0; x < WW; x++) {
            float x0 = cx + (x - WW / 2) * scale / WW;
            float zx = 0, zy = 0;
            int i = 0;
            while (i < ITER && zx * zx + zy * zy < 4) {
                float t = zx * zx - zy * zy + x0;
                zy = 2 * zx * zy + y0;
                zx = t;
                i++;
            }
            Pixel(x, row, colors[i]);
        }
    }
    if (row >= WH) {
        u8 buf[48];
        StrPrint(buf, "zoom x%d", (int)(3.2 / scale));
        TextBg(4, WH - 11, buf, WHITE, BLACK);
    }
    Frame();
}
