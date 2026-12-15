// Blocks - stack the falling pieces and clear full rows.
// Left/Right move, Up rotates, Down drops faster, Space drops, P pauses, Esc quits.
// icon for the game menu:
//@ ................
//@ .......99.......
//@ .......99.......
//@ .....999999.....
//@ .....999999.....
//@ ................
//@ dd............bb
//@ dd............bb
//@ ddddee....bbbbbb
//@ ddddee....bbbbbb
//@ aaeeeeccccbb66aa
//@ aaeeeeccccbb66aa
//@ aaaa55cccc6666aa
//@ aaaa55cccc6666aa
//@ 5555556666ee66aa
//@ 5555556666ee66aa

#define BW 10
#define BH 20
#define CS 12
#define BX 10
#define BY 10

u8 board[BH][BW];
int shapes[7][8] = {
    { 0, 1, 1, 1, 2, 1, 3, 1 },   // I
    { 0, 0, 0, 1, 1, 1, 2, 1 },   // J
    { 2, 0, 0, 1, 1, 1, 2, 1 },   // L
    { 1, 0, 2, 0, 1, 1, 2, 1 },   // O
    { 1, 0, 2, 0, 0, 1, 1, 1 },   // S
    { 1, 0, 0, 1, 1, 1, 2, 1 },   // T
    { 0, 0, 1, 0, 1, 1, 2, 1 },   // Z
};
int colors[7] = { LTCYAN, LTBLUE, ORANGE, YELLOW, LTGREEN, PINK, LTRED };
int lineScore[5] = { 0, 100, 300, 500, 800 };
int px[4], py[4];
int cur, nxt, ox, oy, score, lines, level, best;
bool over, paused;

void Load(int t) {
    for (int i = 0; i < 4; i++) {
        px[i] = shapes[t][i * 2];
        py[i] = shapes[t][i * 2 + 1];
    }
}

bool Fits(int *cx, int *cy, int x, int y) {
    for (int i = 0; i < 4; i++) {
        int bx = x + cx[i], by = y + cy[i];
        if (bx < 0 || bx >= BW || by >= BH) return false;
        if (by >= 0 && board[by][bx]) return false;
    }
    return true;
}

void Spawn() {
    cur = nxt;
    nxt = RandInt(0, 6);
    Load(cur);
    ox = 3;
    oy = -1;
    if (!Fits(px, py, ox, oy)) {
        over = true;
        if (score > best) best = score;
        Play("T160 O4 E8 D8 C8 <B8 A2");
    }
}

void Reset() {
    MemSet(board, 0, BW * BH);
    score = 0;
    lines = 0;
    level = 1;
    over = false;
    nxt = RandInt(0, 6);
    Spawn();
}

void Rotate() {
    if (cur == 3) return;
    int nx[4], ny[4];
    for (int i = 0; i < 4; i++) {
        nx[i] = 2 - py[i];
        ny[i] = px[i];
    }
    int kicks[5] = { 0, -1, 1, -2, 2 };
    for (int k = 0; k < 5; k++) {
        if (Fits(nx, ny, ox + kicks[k], oy)) {
            for (int i = 0; i < 4; i++) {
                px[i] = nx[i];
                py[i] = ny[i];
            }
            ox += kicks[k];
            Beep(600, 15);
            return;
        }
    }
}

void Lock() {
    for (int i = 0; i < 4; i++) {
        int by = oy + py[i];
        if (by < 0) { over = true; return; }
        board[by][ox + px[i]] = cur + 1;
    }
    int cleared = 0;
    for (int y = BH - 1; y >= 0; y--) {
        bool full = true;
        for (int x = 0; x < BW; x++) if (!board[y][x]) full = false;
        if (full) {
            for (int yy = y; yy > 0; yy--)
                for (int x = 0; x < BW; x++) board[yy][x] = board[yy - 1][x];
            for (int x = 0; x < BW; x++) board[0][x] = 0;
            cleared++;
            y++;
        }
    }
    if (cleared) {
        lines += cleared;
        score += lineScore[cleared] * level;
        level = 1 + lines / 10;
        Play(cleared == 4 ? "T240 O5 C8 E8 G8 >C4" : "T240 O5 C16 E16");
    } else {
        Beep(220, 20);
    }
    Spawn();
}

bool Down() {
    if (Fits(px, py, ox, oy + 1)) {
        oy++;
        return true;
    }
    Lock();
    return false;
}

void Cell(int x, int y, int c) {
    Rect(x + 1, y + 1, CS - 2, CS - 2, c);
    Line(x + 1, y + 1, x + CS - 2, y + 1, WHITE);
    Line(x + 1, y + 1, x + 1, y + CS - 2, WHITE);
}

void Draw() {
    Clear(234);
    Rect(BX - 2, BY - 2, BW * CS + 4, BH * CS + 4, DKGRAY);
    Rect(BX, BY, BW * CS, BH * CS, BLACK);
    for (int y = 0; y < BH; y++)
        for (int x = 0; x < BW; x++)
            if (board[y][x]) Cell(BX + x * CS, BY + y * CS, colors[board[y][x] - 1]);
    if (!over) {
        // ghost piece
        int gy = oy;
        while (Fits(px, py, ox, gy + 1)) gy++;
        for (int i = 0; i < 4; i++)
            if (gy + py[i] >= 0) Box(BX + (ox + px[i]) * CS + 1, BY + (gy + py[i]) * CS + 1, CS - 2, CS - 2, DKGRAY);
        for (int i = 0; i < 4; i++)
            if (oy + py[i] >= 0) Cell(BX + (ox + px[i]) * CS, BY + (oy + py[i]) * CS, colors[cur]);
    }
    int sx = BX + BW * CS + 16;
    Text(sx, BY, "NEXT", LTGRAY);
    for (int i = 0; i < 4; i++)
        Cell(sx + shapes[nxt][i * 2] * CS, BY + 14 + shapes[nxt][i * 2 + 1] * CS, colors[nxt]);
    u8 buf[32];
    Text(sx, BY + 60, "SCORE", LTGRAY);
    StrPrint(buf, "%d", score);
    Text(sx, BY + 72, buf, WHITE, 2);
    Text(sx, BY + 100, "LINES", LTGRAY);
    StrPrint(buf, "%d", lines);
    Text(sx, BY + 112, buf, WHITE);
    Text(sx, BY + 130, "LEVEL", LTGRAY);
    StrPrint(buf, "%d", level);
    Text(sx, BY + 142, buf, WHITE);
    Text(sx, BY + 160, "BEST", LTGRAY);
    StrPrint(buf, "%d", best);
    Text(sx, BY + 172, buf, YELLOW);
    if (over) {
        Rect(BX, BY + 100, BW * CS, 40, BLACK);
        Text(BX + 14, BY + 106, "GAME OVER", LTRED);
        Text(BX + 8, BY + 122, "Space: again", LTGRAY);
    } else if (paused) {
        Text(BX + 36, BY + 110, "PAUSED", YELLOW);
    }
}

Window("Blocks", 240, BH * CS + 20);
Reset();
int t = 0;
while (1) {
    int k;
    while ((k = ScanKey())) {
        if (k == KEY_ESC) Exit();
        if (over) {
            if (k == ' ') Reset();
            continue;
        }
        if (k == 'p') paused = !paused;
        if (paused) continue;
        if (k == KEY_LEFT && Fits(px, py, ox - 1, oy)) ox--;
        if (k == KEY_RIGHT && Fits(px, py, ox + 1, oy)) ox++;
        if (k == KEY_UP) Rotate();
        if (k == KEY_DOWN) { Down(); score++; t = 0; }
        if (k == ' ') { while (Down()) score += 2; t = 0; }
    }
    int delay = Max(3, 32 - level * 3);
    if (!over && !paused && ++t >= delay) {
        t = 0;
        Down();
    }
    Draw();
    Frame();
}
