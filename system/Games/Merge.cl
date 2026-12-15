// Merge - slide the tiles with the arrow keys; equal numbers join and double.
// Reach 2048. N new game, U undo one move, Esc quits.
//@ ffffffffffffffff
//@ fee77ee77ee77eef
//@ fee77ee77ee77eef
//@ f77777777777777f
//@ f66779977cc7777f
//@ f66779977cc7777f
//@ f77777777777777f
//@ f777744777777cef
//@ f777744777777cef
//@ f77777777777777f
//@ fcc777755777777f
//@ fcc777755777777f
//@ f77777777777777f
//@ f7777dd77ee7744f
//@ f7777dd77ee7744f
//@ ffffffffffffffff

#define N 4
#define CS 64
#define PAD 8

int b[4][4], undo[4][4];
int score, undoScore, best, won, over, canUndo;

int ColorOf(int v) {
    if (v == 0) return Rgb(200, 190, 175);
    if (v == 2) return Rgb(238, 228, 218);
    if (v == 4) return Rgb(236, 224, 200);
    if (v == 8) return Rgb(242, 177, 121);
    if (v == 16) return Rgb(245, 149, 99);
    if (v == 32) return Rgb(246, 124, 95);
    if (v == 64) return Rgb(246, 94, 59);
    if (v <= 512) return Rgb(237, 204, 97);
    return Rgb(237, 194, 46);
}

void Add() {
    int free = 0;
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) if (!b[y][x]) free++;
    if (!free) return;
    int pick = RandInt(0, free - 1);
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) if (!b[y][x]) { if (pick == 0) { b[y][x] = RandInt(0, 9) ? 2 : 4; } pick--; }
}

void New() {
    MemSet(b, 0, sizeof(b));
    score = 0; won = 0; over = 0; canUndo = 0;
    Add(); Add();
}

// slide one line toward index 0; returns 1 if anything moved
int Slide(int *c0, int *c1, int *c2, int *c3) {
    int v[4] = { *c0, *c1, *c2, *c3 }, o[4] = { 0, 0, 0, 0 }, n = 0, moved = 0;
    for (int i = 0; i < 4; i++) {
        if (!v[i]) continue;
        if (n > 0 && o[n - 1] == v[i] && o[n - 1] > 0) {
            o[n - 1] *= 2; score += o[n - 1];
            if (o[n - 1] == 2048) won = 1;
            o[n - 1] = -o[n - 1];          // merged: can't merge again this move
        } else o[n++] = v[i];
    }
    for (int i = 0; i < 4; i++) { if (o[i] < 0) o[i] = -o[i]; }
    if (o[0] != *c0 || o[1] != *c1 || o[2] != *c2 || o[3] != *c3) moved = 1;
    *c0 = o[0]; *c1 = o[1]; *c2 = o[2]; *c3 = o[3];
    return moved;
}

int Move(int dir) {   // 0 left 1 right 2 up 3 down
    int m = 0;
    for (int i = 0; i < N; i++) {
        if (dir == 0) m |= Slide(&b[i][0], &b[i][1], &b[i][2], &b[i][3]);
        if (dir == 1) m |= Slide(&b[i][3], &b[i][2], &b[i][1], &b[i][0]);
        if (dir == 2) m |= Slide(&b[0][i], &b[1][i], &b[2][i], &b[3][i]);
        if (dir == 3) m |= Slide(&b[3][i], &b[2][i], &b[1][i], &b[0][i]);
    }
    return m;
}

int Stuck() {
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
        if (!b[y][x]) return 0;
        if (x < N - 1 && b[y][x] == b[y][x + 1]) return 0;
        if (y < N - 1 && b[y][x] == b[y + 1][x]) return 0;
    }
    return 1;
}

Window("Merge", N * CS + PAD * 2, N * CS + PAD * 2 + 40);
u8 *hi = FileRead("/Home/merge.hi");
if (hi) best = StrToInt(hi);
New();
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    if (k == 'n' || k == 'N') New();
    if ((k == 'u' || k == 'U') && canUndo) { MemCpy(b, undo, sizeof(b)); score = undoScore; canUndo = 0; over = 0; }
    int dir = k == KEY_LEFT ? 0 : k == KEY_RIGHT ? 1 : k == KEY_UP ? 2 : k == KEY_DOWN ? 3 : -1;
    if (dir >= 0 && !over) {
        int save[4][4];
        MemCpy(save, b, sizeof(b));
        int sc = score;
        if (Move(dir)) {
            MemCpy(undo, save, sizeof(b)); undoScore = sc; canUndo = 1;
            Add();
            Beep(300 + score % 400, 15);
            if (Stuck()) { over = 1; Play("T120 O4 E8 C8 <A4"); }
            if (score > best) { best = score; u8 *t = StrFmt("%d", best); FileWrite("/Home/merge.hi", t, StrLen(t)); }
        }
    }
    Clear(Rgb(250, 248, 239));
    u8 s[40];
    Text(PAD, 8, "MERGE", Rgb(119, 110, 101), 3);
    StrPrint(s, "score %d", score);
    Text(N * CS + PAD - TextW(s, 1), 8, s, Rgb(119, 110, 101), 1);
    StrPrint(s, "best %d", best);
    Text(N * CS + PAD - TextW(s, 1), 22, s, Rgb(119, 110, 101), 1);
    Rect(PAD, 40, N * CS, N * CS, Rgb(187, 173, 160));
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            int v = b[y][x];
            int px = PAD + x * CS + 4, py = 40 + y * CS + 4;
            Rect(px, py, CS - 8, CS - 8, ColorOf(v));
            if (v) {
                StrPrint(s, "%d", v);
                int sc2 = v < 100 ? 3 : v < 1000 ? 2 : 1;
                Text(px + (CS - 8 - TextW(s, sc2)) / 2, py + (CS - 8 - 8 * sc2) / 2, s, v <= 4 ? Rgb(119, 110, 101) : WHITE, sc2);
            }
        }
    if (over) Text(PAD + (N * CS - TextW("no moves - N", 2)) / 2, 40 + N * CS / 2 - 8, "no moves - N", RED, 2);
    else if (won) Text(PAD + (N * CS - TextW("2048!", 3)) / 2, 40 + N * CS / 2 - 12, "2048!", RED, 3);
    Frame();
}
