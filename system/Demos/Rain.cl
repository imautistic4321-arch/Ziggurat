// Rain - streams of glowing glyphs pour down the screen. Up/Down change speed,
// Space freezes it, Esc quits.
//@ 0000000000000000
//@ 0a000a0000a00000
//@ 0a000a0200a00a00
//@ 02000a0200200a00
//@ 02002a0200200a00
//@ 02002f0a00200a00
//@ 00002a0a00200200
//@ 0a002020002f0200
//@ 0a00202000220200
//@ 02002000002a0200
//@ 0200a0000020f000
//@ 0f00a00000200000
//@ 0000200000200000
//@ 0000200000a00000
//@ 0000f00000000000
//@ 0000000000000000

#define W 360
#define H 256
#define COLS 45
#define ROWS 32

u8 glyph[32][45];
int bright[32][45];
float head[45], speed[45];
int frozen, rate = 3;
int shades[6];

Window("Rain", W, H);
shades[0] = BLACK; shades[1] = Rgb(0, 60, 0); shades[2] = Rgb(0, 110, 0);
shades[3] = Rgb(0, 170, 30); shades[4] = LTGREEN; shades[5] = Rgb(220, 255, 220);
for (int c = 0; c < COLS; c++) { head[c] = -RandInt(0, ROWS * 2); speed[c] = 0.3 + RandFloat() * 0.7; }
for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) glyph[r][c] = RandInt(33, 126);
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    if (k == ' ') frozen = !frozen;
    if (k == KEY_UP && rate < 8) rate++;
    if (k == KEY_DOWN && rate > 1) rate--;
    if (!frozen) {
        for (int c = 0; c < COLS; c++) {
            int before = (int)head[c];
            head[c] += speed[c] * rate * 0.35;
            int now = (int)head[c];
            for (int r = before + 1; r <= now; r++)
                if (r >= 0 && r < ROWS) { bright[r][c] = 100; glyph[r][c] = RandInt(33, 126); }
            if (head[c] > ROWS + 20) { head[c] = -RandInt(0, 20); speed[c] = 0.3 + RandFloat() * 0.7; }
        }
        for (int r = 0; r < ROWS; r++)
            for (int c = 0; c < COLS; c++) {
                if (bright[r][c] > 0) bright[r][c] -= 3;
                if (RandInt(0, 300) == 0) glyph[r][c] = RandInt(33, 126);
            }
    }
    Clear(BLACK);
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++) {
            int b = bright[r][c];
            if (b <= 0) continue;
            int s = (int)head[c] == r ? 5 : b > 80 ? 4 : b > 55 ? 3 : b > 30 ? 2 : 1;
            u8 g[2] = { glyph[r][c], 0 };
            Text(c * 8, r * 8, g, shades[s], 1);
        }
    Frame();
}
