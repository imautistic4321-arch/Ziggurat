// Mines - find every safe square. Left click digs, right click flags.
// N starts a new game, Esc quits.
// icon for the game menu:
//@ 7777777777777777
//@ 7ff7ff7ff7ff7ff7
//@ 7f87f87f87f87f87
//@ 7777777777777777
//@ 7ff7997997ff7ff7
//@ 7f87997997f87f87
//@ 7777777777777777
//@ 7ff7997000997ff7
//@ 7f879900000997f8
//@ 7777990f00099777
//@ 7ff7990000099ff7
//@ 7f87799000997f87
//@ 7777777999777777
//@ 7ff74f7ff7ff7ff7
//@ 7f874487f87f87f8
//@ 7777477777777777

#define GW 16
#define GH 16
#define CS 14
#define TOP 22
#define MINES 40

u8 mine[GH][GW];
u8 open[GH][GW];
u8 flag[GH][GW];
int numColor[9] = { 0, LTBLUE, LTGREEN, LTRED, PURPLE, ORANGE, CYAN, WHITE, LTGRAY };
bool started, lost, won;
int flags, startTime, endTime;

int Around(int x, int y) {
    int n = 0;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            int nx = x + dx, ny = y + dy;
            if (nx >= 0 && ny >= 0 && nx < GW && ny < GH && mine[ny][nx]) n++;
        }
    return n;
}

void NewGame() {
    MemSet(mine, 0, GW * GH);
    MemSet(open, 0, GW * GH);
    MemSet(flag, 0, GW * GH);
    started = false;
    lost = false;
    won = false;
    flags = 0;
}

// the first click is always safe: mines go in after it
void Plant(int sx, int sy) {
    int placed = 0;
    while (placed < MINES) {
        int x = RandInt(0, GW - 1), y = RandInt(0, GH - 1);
        if (mine[y][x] || (Abs(x - sx) <= 1 && Abs(y - sy) <= 1)) continue;
        mine[y][x] = 1;
        placed++;
    }
    started = true;
    startTime = Ticks();
}

void Dig(int x, int y) {
    if (x < 0 || y < 0 || x >= GW || y >= GH) return;
    if (open[y][x] || flag[y][x]) return;
    open[y][x] = 1;
    if (mine[y][x]) {
        lost = true;
        endTime = Ticks();
        Play("T120 O2 C4 <G2");
        return;
    }
    if (Around(x, y) == 0)
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) Dig(x + dx, y + dy);
}

void CheckWin() {
    int closed = 0;
    for (int y = 0; y < GH; y++)
        for (int x = 0; x < GW; x++)
            if (!open[y][x]) closed++;
    if (closed == MINES && !lost) {
        won = true;
        endTime = Ticks();
        Play("T200 O5 C8 E8 G8 >C4");
    }
}

void Draw() {
    Clear(GRAY);
    Rect(0, 0, Width(), TOP - 2, DKGRAY);
    u8 buf[32];
    StrPrint(buf, "MINES %d", MINES - flags);
    Text(6, 7, buf, LTRED);
    int secs = started ? ((lost || won ? endTime : Ticks()) - startTime) / 1000 : 0;
    StrPrint(buf, "TIME %d", secs);
    Text(Width() - TextW(buf) - 6, 7, buf, YELLOW);
    u8 *face = won ? "8)" : lost ? "X(" : ":)";
    Text(Width() / 2 - 8, 7, face, WHITE);
    for (int y = 0; y < GH; y++)
        for (int x = 0; x < GW; x++) {
            int px = x * CS, py = TOP + y * CS;
            if (open[y][x]) {
                Rect(px, py, CS, CS, 248);
                Box(px, py, CS + 1, CS + 1, 244);
                if (mine[y][x]) {
                    Rect(px + 1, py + 1, CS - 1, CS - 1, RED);
                    Disc(px + 7, py + 7, 4, BLACK);
                } else {
                    int n = Around(x, y);
                    if (n) {
                        StrPrint(buf, "%d", n);
                        Text(px + 3, py + 3, buf, numColor[n]);
                    }
                }
            } else {
                Rect(px, py, CS, CS, LTGRAY);
                Line(px, py, px + CS - 1, py, WHITE);
                Line(px, py, px, py + CS - 1, WHITE);
                Line(px + CS - 1, py, px + CS - 1, py + CS - 1, DKGRAY);
                Line(px, py + CS - 1, px + CS - 1, py + CS - 1, DKGRAY);
                if (flag[y][x]) {
                    Tri(px + 4, py + 3, px + 4, py + 9, px + 10, py + 6, LTRED);
                    Line(px + 4, py + 3, px + 4, py + 11, BLACK);
                } else if (lost && mine[y][x]) {
                    Disc(px + 7, py + 7, 3, BLACK);
                }
            }
        }
    if (won || lost) {
        u8 *msg = won ? "CLEARED!" : "BOOM";
        Rect(Width() / 2 - 60, TOP + 100, 120, 30, BLACK);
        Text(Width() / 2 - TextW(msg, 2) / 2, TOP + 104, msg, won ? LTGREEN : LTRED, 2);
        Text(Width() / 2 - TextW("N: new game") / 2, TOP + 122, "N: new game", LTGRAY);
    }
}

Window("Mines", GW * CS + 1, TOP + GH * CS + 1);
NewGame();
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    if (k == 'n') NewGame();
    int left = MouseClick(), right = MouseClick(1);
    int x = MouseX() / CS, y = (MouseY() - TOP) / CS;
    bool inside = MouseY() >= TOP && x >= 0 && y >= 0 && x < GW && y < GH;
    if (inside && !lost && !won) {
        if (left && !flag[y][x]) {
            if (!started) Plant(x, y);
            Dig(x, y);
            if (!lost) { Beep(800, 10); CheckWin(); }
        }
        if (right && !open[y][x]) {
            flag[y][x] = !flag[y][x];
            flags += flag[y][x] ? 1 : -1;
            Beep(1500, 10);
        }
    }
    Draw();
    Frame();
}
