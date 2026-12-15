// Crates - push every crate onto a target. You can push, never pull.
// Arrows move, U undoes, R restarts the level, N / B next / back level, Esc quits.
//@ 8888888888888888
//@ 8666666666666668
//@ 8644444444444468
//@ 8646666666666468
//@ 8646444444446468
//@ 8646466666646468
//@ 8646464444646468
//@ 8646464ee4646468
//@ 8646464ee4646468
//@ 8646464444646468
//@ 8646466666646468
//@ 8646444444446468
//@ 8646666666666468
//@ 8644444444444468
//@ 8666666666666668
//@ 8888888888888888

// # wall  . target  $ crate  * crate on target  @ you  + you on target
#define LV 6
#define MW 12
#define MH 10
u8 *levels[] = {
    "            ", " #######    ", " #     #    ", " # @$ .#    ", " #     #    ", " #######    ", "            ", "            ", "            ", "            ",
    "            ", " #######    ", " #  .  #    ", " # $$$ #    ", " #. @ .#    ", " #######    ", "            ", "            ", "            ", "            ",
    "########    ", "#  .   #    ", "# $$$  #    ", "#. @ . #    ", "#  $   #    ", "#   .  #    ", "########    ", "            ", "            ", "            ",
    "  #####     ", "###   #     ", "#.@$  #     ", "### $.#     ", "#.##$ #     ", "# # . ##    ", "#$ *$$.#    ", "#   .  #    ", "########    ", "            ",
    "  ####      ", "###  ####   ", "#     $ #   ", "# #  #$ #   ", "# . .#@ #   ", "#########   ", "            ", "            ", "            ", "            ",
    " ########   ", " #   #  #   ", " # $   $#   ", " #  ## .#   ", "##@ ##$.#   ", "#  .   ##   ", "#      #    ", "########    ", "            ", "            " };

u8 wall[10][12], goal[10][12], box[10][12];
u8 uwall[10][12], ubox[10][12];
int px, py, upx, upy, level, moves, umoves, done, canUndo;
#define CS 26

void Load(int n) {
    MemSet(wall, 0, sizeof(wall)); MemSet(goal, 0, sizeof(goal)); MemSet(box, 0, sizeof(box));
    for (int y = 0; y < MH; y++) {
        u8 *row = levels[n * MH + y];
        for (int x = 0; x < MW; x++) {
            int c = row[x];
            if (c == '#') wall[y][x] = 1;
            if (c == '.' || c == '*' || c == '+') goal[y][x] = 1;
            if (c == '$' || c == '*') box[y][x] = 1;
            if (c == '@' || c == '+') { px = x; py = y; }
        }
    }
    moves = 0; done = 0; canUndo = 0;
}

int Solved() {
    for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) if (box[y][x] && !goal[y][x]) return 0;
    return 1;
}

void Step(int dx, int dy) {
    int nx = px + dx, ny = py + dy;
    if (wall[ny][nx]) return;
    MemCpy(ubox, box, sizeof(box)); upx = px; upy = py; umoves = moves;
    if (box[ny][nx]) {
        int bx = nx + dx, by = ny + dy;
        if (wall[by][bx] || box[by][bx]) return;
        box[ny][nx] = 0; box[by][bx] = 1;
        Beep(goal[by][bx] ? 900 : 180, 25);
    }
    px = nx; py = ny; moves++; canUndo = 1;
    if (Solved()) { done = 1; Play("T180 O5 C8 E8 G8 >C4"); }
}

void Draw() {
    Clear(Rgb(40, 35, 30));
    int ox = 8, oy = 30;
    for (int y = 0; y < MH; y++)
        for (int x = 0; x < MW; x++) {
            int X = ox + x * CS, Y = oy + y * CS;
            if (wall[y][x]) { Rect(X, Y, CS, CS, Rgb(120, 70, 40)); Rect(X + 1, Y + 1, CS - 2, CS / 2 - 2, Rgb(150, 90, 55)); Rect(X + 1, Y + CS / 2, CS - 2, CS / 2 - 1, Rgb(140, 85, 50)); continue; }
            if (goal[y][x]) Disc(X + CS / 2, Y + CS / 2, 5, LTRED);
            if (box[y][x]) {
                int c = goal[y][x] ? Rgb(80, 180, 80) : Rgb(200, 150, 70);
                Rect(X + 2, Y + 2, CS - 4, CS - 4, c);
                Box(X + 2, Y + 2, CS - 4, CS - 4, Rgb(90, 60, 30));
                Line(X + 3, Y + 3, X + CS - 4, Y + CS - 4, Rgb(90, 60, 30));
                Line(X + CS - 4, Y + 3, X + 3, Y + CS - 4, Rgb(90, 60, 30));
            }
        }
    int X = ox + px * CS, Y = oy + py * CS;
    Disc(X + CS / 2, Y + 8, 5, Rgb(250, 210, 170));
    Rect(X + 7, Y + 13, CS - 14, 9, LTBLUE);
    Rect(X + 8, Y + 22, 3, 3, BLUE); Rect(X + CS - 11, Y + 22, 3, 3, BLUE);
    u8 s[64];
    StrPrint(s, "LEVEL %d/%d   moves %d", level + 1, LV, moves);
    Text(8, 8, s, WHITE, 1);
    Text(8, oy + MH * CS + 6, "arrows move  U undo  R restart  N/B level", LTGRAY, 1);
    if (done) {
        Rect(60, 110, 200, 50, BLACK);
        Text(160 - TextW("SOLVED!", 3) / 2, 118, "SOLVED!", LTGREEN, 3);
        Text(160 - TextW("Enter: next level", 1) / 2, 146, "Enter: next level", WHITE, 1);
    }
}

Window("Crates", MW * CS + 16, MH * CS + 50);
Load(0);
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    if (!done) {
        if (k == KEY_UP) Step(0, -1);
        if (k == KEY_DOWN) Step(0, 1);
        if (k == KEY_LEFT) Step(-1, 0);
        if (k == KEY_RIGHT) Step(1, 0);
        if ((k == 'u' || k == 'U') && canUndo) { MemCpy(box, ubox, sizeof(box)); px = upx; py = upy; moves = umoves; canUndo = 0; }
    }
    if (k == 'r' || k == 'R') Load(level);
    if ((k == 'n' || k == 'N' || (done && k == KEY_ENTER)) && level < LV - 1) { level++; Load(level); }
    if ((k == 'b' || k == 'B') && level > 0) { level--; Load(level); }
    Draw();
    Frame();
}
