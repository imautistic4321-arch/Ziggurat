// Life - Conway's Game of Life. Click to draw cells, Space pauses,
// R fills randomly, C clears, Esc quits.
// icon for the game menu:
//@ 0000000000000000
//@ 0aa0000000000000
//@ 0aa0000000a00000
//@ 000000000a0a0000
//@ 0000000000a00000
//@ 0000000000000000
//@ 00000a0000000000
//@ 000000a000000aa0
//@ 0000aaa000000aa0
//@ 0000000000000000
//@ 00000000aaa00000
//@ 0000000000000000
//@ 0a00000000000000
//@ 0a0000000000a000
//@ 0a00000000000aa0
//@ 000000000000aa00

#define GW 80
#define GH 60
#define CS 4

u8 a[GH][GW], b[GH][GW];
bool running = true;
int gen;

void Randomize() {
    for (int y = 0; y < GH; y++)
        for (int x = 0; x < GW; x++) a[y][x] = RandInt(0, 99) < 28;
    gen = 0;
}

void Step() {
    for (int y = 0; y < GH; y++)
        for (int x = 0; x < GW; x++) {
            int n = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    if (dx == 0 && dy == 0) continue;
                    n += a[(y + dy + GH) % GH][(x + dx + GW) % GW];
                }
            b[y][x] = n == 3 || (n == 2 && a[y][x]);
        }
    MemCpy(a, b, GW * GH);
    gen++;
}

Window("Life", GW * CS, GH * CS + 12);
Randomize();
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    if (k == ' ') running = !running;
    if (k == 'r') Randomize();
    if (k == 'c') { MemSet(a, 0, GW * GH); gen = 0; }
    if (MouseBtn() & 1) {
        int x = MouseX() / CS, y = MouseY() / CS;
        if (x >= 0 && y >= 0 && x < GW && y < GH) a[y][x] = 1;
    }
    if (running) Step();
    Clear(BLACK);
    for (int y = 0; y < GH; y++)
        for (int x = 0; x < GW; x++)
            if (a[y][x]) Rect(x * CS, y * CS, CS - 1, CS - 1, LTGREEN);
    u8 buf[64];
    StrPrint(buf, "gen %d  %s  Space R C", gen, running ? "running" : "paused");
    Text(2, GH * CS + 2, buf, LTGRAY);
    Frame();
}
