// Snake - eat apples, grow, and do not bite yourself.
// Arrows or WASD steer, P pauses, Esc quits.
// icon for the game menu:
//@ ................
//@ ................
//@ ..aaaaaaaaaa....
//@ ..a22222222a....
//@ ..a2aaaaaa2a....
//@ ..a2a....a2a....
//@ ..a2a....a2a....
//@ ..a2a....a2a....
//@ ..a2a....a2aa...
//@ ..aaa....a2f0a..
//@ .........a222a..
//@ ..44.....aaaa...
//@ .4cc4...........
//@ .4cc4...........
//@ ..44.......2....
//@ ................

#define W 32
#define H 22
#define CELL 10
#define TOP 20

int sx[W * H], sy[W * H];
int len, dir, ndir, ax, ay, score, best, speed;
bool dead, paused;
int dx[4] = { 0, 1, 0, -1 };
int dy[4] = { -1, 0, 1, 0 };

void PlaceApple() {
    while (1) {
        ax = RandInt(0, W - 1);
        ay = RandInt(0, H - 1);
        bool hit = false;
        for (int i = 0; i < len; i++)
            if (sx[i] == ax && sy[i] == ay) hit = true;
        if (!hit) return;
    }
}

void Reset() {
    len = 4;
    dir = 1;
    ndir = 1;
    score = 0;
    speed = 8;
    dead = false;
    for (int i = 0; i < len; i++) {
        sx[i] = 10 - i;
        sy[i] = H / 2;
    }
    PlaceApple();
}

void Step() {
    dir = ndir;
    int nx = sx[0] + dx[dir], ny = sy[0] + dy[dir];
    if (nx < 0 || ny < 0 || nx >= W || ny >= H) { dead = true; }
    for (int i = 0; i < len - 1; i++)
        if (sx[i] == nx && sy[i] == ny) dead = true;
    if (dead) {
        Play("T200 O3 C8 <G8 E4");
        if (score > best) best = score;
        return;
    }
    bool grow = nx == ax && ny == ay;
    if (grow && len < W * H) len++;
    for (int i = len - 1; i > 0; i--) {
        sx[i] = sx[i - 1];
        sy[i] = sy[i - 1];
    }
    sx[0] = nx;
    sy[0] = ny;
    if (grow) {
        score += 10;
        Beep(1200, 40);
        if (speed > 3 && score % 50 == 0) speed--;
        PlaceApple();
    }
}

void Draw() {
    Clear(BLACK);
    Rect(0, 0, Width(), TOP - 2, DKGRAY);
    u8 buf[64];
    StrPrint(buf, "SCORE %d", score);
    Text(6, 5, buf, WHITE);
    StrPrint(buf, "BEST %d", best);
    Text(Width() - TextW(buf) - 6, 5, buf, YELLOW);
    // board with a faint checker
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if ((x + y) % 2) Rect(x * CELL, TOP + y * CELL, CELL, CELL, 233);
    // apple
    Disc(ax * CELL + 5, TOP + ay * CELL + 5, 4, LTRED);
    Pixel(ax * CELL + 6, TOP + ay * CELL + 1, LTGREEN);
    // snake, head brightest
    for (int i = len - 1; i >= 0; i--) {
        int c = i == 0 ? LTGREEN : (i % 2 ? GREEN : 34);
        Rect(sx[i] * CELL + 1, TOP + sy[i] * CELL + 1, CELL - 2, CELL - 2, c);
    }
    int hx = sx[0] * CELL, hy = TOP + sy[0] * CELL;
    Pixel(hx + 3, hy + 3, BLACK);
    Pixel(hx + 6, hy + 3, BLACK);
    if (dead) {
        Rect(60, 100, 200, 56, BLACK);
        Box(60, 100, 200, 56, LTRED);
        Text(160 - TextW("GAME OVER", 2) / 2, 110, "GAME OVER", LTRED, 2);
        Text(160 - TextW("Space to play again") / 2, 138, "Space to play again", LTGRAY);
    } else if (paused) {
        Text(160 - TextW("PAUSED", 2) / 2, 120, "PAUSED", YELLOW, 2);
    }
}

Window("Snake", W * CELL, TOP + H * CELL);
Reset();
int tick = 0;
while (1) {
    int k;
    while ((k = ScanKey())) {
        if (k == KEY_ESC) Exit();
        if (k == 'p' || k == 'P') paused = !paused;
        if (dead && k == ' ') Reset();
        int want = -1;
        if (k == KEY_UP || k == 'w') want = 0;
        if (k == KEY_RIGHT || k == 'd') want = 1;
        if (k == KEY_DOWN || k == 's') want = 2;
        if (k == KEY_LEFT || k == 'a') want = 3;
        if (want >= 0 && want != (dir + 2) % 4) ndir = want;
    }
    if (!dead && !paused && ++tick >= speed) {
        tick = 0;
        Step();
    }
    Draw();
    Frame();
}
