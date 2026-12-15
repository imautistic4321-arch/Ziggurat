// Breakout - clear every brick. Mouse or Left/Right moves, click or Space launches.
// icon for the game menu:
//@ cccccccccccccccc
//@ c44cc44cc44cc44c
//@ 6666666666666666
//@ 6ee66ee66ee66ee6
//@ eeeeeeeeeeeeeeee
//@ aaaa.aaaaaaaaaaa
//@ aaa...aaaaaaaaaa
//@ ................
//@ ................
//@ .........ff.....
//@ .........ff.....
//@ ................
//@ ................
//@ ................
//@ .....77777777...
//@ .....88888888...

#define WW 320
#define WH 240
#define COLS 10
#define ROWS 6
#define BRW 30
#define BRH 10
#define PW 44

u8 bricks[ROWS][COLS];
int rowColor[ROWS] = { LTRED, ORANGE, YELLOW, LTGREEN, LTCYAN, LTBLUE };
float bx, by, vx, vy, padx;
bool stuck;
int lives, score, left, level;

void NewLevel() {
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++) bricks[r][c] = 1;
    left = ROWS * COLS;
    stuck = true;
}

void NewGame() {
    lives = 3;
    score = 0;
    level = 1;
    NewLevel();
}

void Launch() {
    stuck = false;
    float sp = 3 + level * 0.4;
    vx = (RandFloat() - 0.5) * 3;
    vy = -sp;
}

bool HitBrick() {
    int c = (int)(bx - 5) / BRW, r = (int)(by - 30) / BRH;
    if (bx < 5 || by < 30 || c < 0 || c >= COLS || r < 0 || r >= ROWS) return false;
    if (!bricks[r][c]) return false;
    bricks[r][c] = 0;
    left--;
    score += (ROWS - r) * 10;
    Beep(400 + (ROWS - r) * 100, 25);
    return true;
}

void Draw() {
    Clear(BLACK);
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++)
            if (bricks[r][c]) {
                int x = 5 + c * BRW, y = 30 + r * BRH;
                Rect(x + 1, y + 1, BRW - 2, BRH - 2, rowColor[r]);
                Line(x + 1, y + BRH - 2, x + BRW - 2, y + BRH - 2, DKGRAY);
            }
    Rect((int)padx - PW / 2, WH - 16, PW, 6, LTGRAY);
    Rect((int)padx - PW / 2 + 2, WH - 16, PW - 4, 2, WHITE);
    Disc((int)bx, (int)by, 3, WHITE);
    u8 buf[48];
    StrPrint(buf, "SCORE %d", score);
    Text(6, 8, buf, WHITE);
    StrPrint(buf, "LEVEL %d", level);
    Text(WW / 2 - TextW(buf) / 2, 8, buf, LTGRAY);
    for (int i = 0; i < lives; i++) Disc(WW - 12 - i * 12, 12, 4, LTRED);
    if (stuck) Text(WW / 2 - TextW("click to launch") / 2, 160, "click to launch", DKGRAY);
}

Window("Breakout", WW, WH);
NewGame();
padx = WW / 2;
int lastMx = MouseX();
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    int mx = MouseX();
    if (mx != lastMx && mx >= 0 && mx < WW) padx = mx;
    lastMx = mx;
    if (KeyDown(KEY_LEFT)) padx -= 5;
    if (KeyDown(KEY_RIGHT)) padx += 5;
    if (padx < PW / 2) padx = PW / 2;
    if (padx > WW - PW / 2) padx = WW - PW / 2;
    if (stuck) {
        bx = padx;
        by = WH - 21;
        if (k == ' ' || MouseClick()) Launch();
    } else {
        // move in two half steps so fast balls do not skip bricks
        for (int s = 0; s < 2; s++) {
            bx += vx / 2;
            if (bx < 3 || bx > WW - 3 || HitBrick()) { vx = -vx; bx += vx / 2; }
            by += vy / 2;
            if (by < 24 || HitBrick()) { vy = -vy; by += vy / 2; }
        }
        if (vy > 0 && by > WH - 19 && by < WH - 10 && FAbs(bx - padx) < PW / 2 + 3) {
            vy = -FAbs(vy);
            vx = (bx - padx) / (PW / 2) * 4;
            Beep(250, 20);
        }
        if (by > WH + 6) {
            lives--;
            Play("T200 O3 E8 C4");
            if (lives == 0) {
                Draw();
                Text(WW / 2 - TextW("GAME OVER", 2) / 2, 120, "GAME OVER", LTRED, 2);
                Frame();
                Sleep(2500);
                NewGame();
            }
            stuck = true;
        }
        if (left == 0) {
            level++;
            Play("T200 O5 C8 E8 G8 >C2");
            NewLevel();
        }
    }
    Draw();
    Frame();
}
