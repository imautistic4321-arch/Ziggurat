// WOODLAND: THE LONG WINTER
// A top-down wilderness survival game for Clay / Ziggurat.
// Controls: WASD or arrows = move, E = gather, F = eat berries,
//          C = build campfire, T = craft spear, Space = use spear,
//          V = save, L = load, Esc = quit.

const int SW = 800;
const int SH = 600;
const int WORLD_W = 2200;
const int WORLD_H = 1600;
const int NODE_MAX = 100;
const int WOLF_MAX = 6;
const int FIRE_MAX = 20;

int wood = 0;
int stone = 0;
int berries = 2;
int health = 100;
int hunger = 100;
int thirst = 100;
int hasSpear = 0;

float px = 1080;
float py = 790;

int nx[NODE_MAX];
int ny[NODE_MAX];
int nt[NODE_MAX];
int na[NODE_MAX];
int nodeCount = 0;

float wx[WOLF_MAX];
float wy[WOLF_MAX];
int wolfAlive[WOLF_MAX];

float fx[FIRE_MAX];
float fy[FIRE_MAX];
int fireCount = 0;

int frameCount = 0;
int dayCount = 1;
int gameOver = 0;
int paused = 0;
int messageTime = 0;
u8 *message = "Find supplies. Make it through the night.";
int hitCooldown = 0;

int IsNight() {
    return frameCount % 3600 >= 2300;
}

int NearLake(float x, float y) {
    return Dist(x, y, 1450, 1030) < 105;
}

int Blocked(float x, float y) {
    if (x < 24 || y < 24 || x > WORLD_W - 24 || y > WORLD_H - 24)
        return 1;

    if (Dist(x, y, 1450, 1030) < 112)
        return 1;

    for (int i = 0; i < nodeCount; i++) {
        if (!na[i]) continue;
        if (nt[i] == 0 && Dist(x, y, nx[i], ny[i]) < 27) return 1;
        if (nt[i] == 1 && Dist(x, y, nx[i], ny[i]) < 19) return 1;
    }
    return 0;
}

void Say(u8 *s) {
    message = s;
    messageTime = 180;
}

void MakeWorld() {
    Seed(74129);
    nodeCount = 0;

    for (int i = 0; i < 86; i++) {
        int x = RandInt(70, WORLD_W - 70);
        int y = RandInt(70, WORLD_H - 70);

        if (Dist(x, y, 1080, 790) < 170) continue;
        if (Dist(x, y, 1450, 1030) < 160) continue;

        nx[nodeCount] = x;
        ny[nodeCount] = y;
        nt[nodeCount] = RandInt(0, 2);
        na[nodeCount] = 1;
        nodeCount++;
    }

    for (int i = 0; i < WOLF_MAX; i++) {
        wx[i] = RandInt(180, WORLD_W - 180);
        wy[i] = RandInt(180, WORLD_H - 180);
        wolfAlive[i] = 1;
    }
}

void SaveGame() {
    FileWrite("woodland_wood.sav", StrFmt("%d", wood));
    FileWrite("woodland_stone.sav", StrFmt("%d", stone));
    FileWrite("woodland_berries.sav", StrFmt("%d", berries));
    FileWrite("woodland_health.sav", StrFmt("%d", health));
    FileWrite("woodland_hunger.sav", StrFmt("%d", hunger));
    FileWrite("woodland_thirst.sav", StrFmt("%d", thirst));
    FileWrite("woodland_spear.sav", StrFmt("%d", hasSpear));
    FileWrite("woodland_x.sav", StrFmt("%.1f", px));
    FileWrite("woodland_y.sav", StrFmt("%.1f", py));
    Say("Game saved.");
}

void LoadGame() {
    u8 *s;
    s = FileRead("woodland_wood.sav"); if (s) wood = StrToInt(s);
    s = FileRead("woodland_stone.sav"); if (s) stone = StrToInt(s);
    s = FileRead("woodland_berries.sav"); if (s) berries = StrToInt(s);
    s = FileRead("woodland_health.sav"); if (s) health = StrToInt(s);
    s = FileRead("woodland_hunger.sav"); if (s) hunger = StrToInt(s);
    s = FileRead("woodland_thirst.sav"); if (s) thirst = StrToInt(s);
    s = FileRead("woodland_spear.sav"); if (s) hasSpear = StrToInt(s);
    s = FileRead("woodland_x.sav"); if (s) px = StrToFloat(s);
    s = FileRead("woodland_y.sav"); if (s) py = StrToFloat(s);
    health = Clamp(health, 1, 100);
    hunger = Clamp(hunger, 0, 100);
    thirst = Clamp(thirst, 0, 100);
    px = Clamp((int)px, 24, WORLD_W - 24);
    py = Clamp((int)py, 24, WORLD_H - 24);
    Say("Save loaded. The wilderness awaits.");
}

void Gather() {
    int best = -1;
    float bestDist = 48;

    for (int i = 0; i < nodeCount; i++) {
        if (!na[i]) continue;
        float d = Dist(px, py, nx[i], ny[i]);
        if (d < bestDist) {
            bestDist = d;
            best = i;
        }
    }

    if (best < 0) {
        if (NearLake(px, py)) {
            thirst = Min(100, thirst + 38);
            Say("Fresh water. Thirst restored.");
        } else {
            Say("Nothing nearby to gather.");
        }
        return;
    }

    if (nt[best] == 0) {
        wood += 3;
        Say("Collected 3 wood.");
    } else if (nt[best] == 1) {
        stone += 2;
        Say("Collected 2 stone.");
    } else {
        berries += 3;
        Say("Picked 3 wild berries.");
    }
    na[best] = 0;
}

void EatBerries() {
    if (berries <= 0) {
        Say("No berries. Find a berry bush.");
        return;
    }
    berries--;
    hunger = Min(100, hunger + 28);
    Say("You ate some berries.");
}

void BuildFire() {
    if (wood < 5 || stone < 3) {
        Say("Campfire needs 5 wood and 3 stone.");
        return;
    }
    if (fireCount >= FIRE_MAX) {
        Say("No room for another campfire.");
        return;
    }
    wood -= 5;
    stone -= 3;
    fx[fireCount] = px + 26;
    fy[fireCount] = py + 12;
    fireCount++;
    Say("Campfire built. Stay close at night!");
}

void CraftSpear() {
    if (hasSpear) {
        Say("You already have a spear.");
        return;
    }
    if (wood < 3 || stone < 2) {
        Say("Spear needs 3 wood and 2 stone.");
        return;
    }
    wood -= 3;
    stone -= 2;
    hasSpear = 1;
    Say("Spear crafted. Space to defend yourself.");
}

int SafeByFire(float x, float y) {
    for (int i = 0; i < fireCount; i++)
        if (Dist(x, y, fx[i], fy[i]) < 115) return 1;
    return 0;
}

void UseSpear() {
    if (!hasSpear) {
        Say("Craft a spear first (T).");
        return;
    }

    int target = -1;
    float best = 78;
    for (int i = 0; i < WOLF_MAX; i++) {
        if (!wolfAlive[i]) continue;
        float d = Dist(px, py, wx[i], wy[i]);
        if (d < best) {
            best = d;
            target = i;
        }
    }

    if (target >= 0) {
        wolfAlive[target] = 0;
        Say("The wolf retreats into the woods.");
        Beep(520, 65);
    } else {
        Say("No wildlife close enough.");
    }
}

void UpdateWolves() {
    for (int i = 0; i < WOLF_MAX; i++) {
        if (!wolfAlive[i]) continue;

        float d = Dist(px, py, wx[i], wy[i]);
        if (IsNight() && d < 310 && !SafeByFire(wx[i], wy[i])) {
            float dx = px - wx[i];
            float dy = py - wy[i];
            float len = Sqrt(dx * dx + dy * dy);
            if (len > 1) {
                wx[i] += dx / len * 0.72;
                wy[i] += dy / len * 0.72;
            }
        } else {
            if (frameCount % 90 == i * 13) {
                wx[i] += RandInt(-18, 18);
                wy[i] += RandInt(-18, 18);
                wx[i] = Clamp((int)wx[i], 35, WORLD_W - 35);
                wy[i] = Clamp((int)wy[i], 35, WORLD_H - 35);
            }
        }

        if (d < 27 && !SafeByFire(px, py) && hitCooldown <= 0) {
            health -= 12;
            hitCooldown = 75;
            Say("A wolf caught you! Get away!");
            Beep(180, 120);
        }
    }
}

void DrawTree(int x, int y) {
    Disc(x + 2, y + 8, 17, Rgb(25, 67, 38));
    Disc(x, y, 16, Rgb(38, 112, 55));
    Disc(x - 7, y - 5, 9, Rgb(54, 135, 65));
    Rect(x - 3, y + 10, 6, 10, BROWN);
}

void DrawWorld(int camX, int camY) {
    Clear(Rgb(44, 91, 53));

    // Subtle repeating grass marks.
    for (int y = -32; y < SH + 32; y += 48) {
        for (int x = -32; x < SW + 32; x += 48) {
            int gx = x + ((camX / 48 + y / 48) % 3) * 7;
            int gy = y + ((camY / 48 + x / 48) % 3) * 5;
            Pixel(gx, gy, Rgb(59, 108, 63));
            Pixel(gx + 11, gy + 17, Rgb(37, 80, 47));
        }
    }

    // Lake.
    Disc(1450 - camX, 1030 - camY, 104, Rgb(42, 112, 145));
    Disc(1450 - camX, 1030 - camY, 88, Rgb(57, 143, 174));
    Line(1390 - camX, 1000 - camY, 1435 - camX, 990 - camY, LTCYAN);
    Line(1470 - camX, 1060 - camY, 1510 - camX, 1050 - camY, LTCYAN);

    // Resource nodes.
    for (int i = 0; i < nodeCount; i++) {
        if (!na[i]) continue;
        int x = nx[i] - camX;
        int y = ny[i] - camY;
        if (x < -40 || y < -40 || x > SW + 40 || y > SH + 40) continue;

        if (nt[i] == 0) {
            DrawTree(x, y);
        } else if (nt[i] == 1) {
            Disc(x + 2, y + 3, 12, DKGRAY);
            Disc(x - 3, y - 2, 10, LTGRAY);
            Pixel(x - 5, y - 5, WHITE);
        } else {
            Disc(x, y, 10, Rgb(45, 118, 53));
            Disc(x - 5, y - 3, 3, RED);
            Disc(x + 5, y - 2, 3, RED);
            Disc(x + 1, y + 5, 3, RED);
        }
    }

    // Campfires.
    for (int i = 0; i < fireCount; i++) {
        int x = (int)fx[i] - camX;
        int y = (int)fy[i] - camY;
        Disc(x, y + 5, 15, Rgb(95, 65, 42));
        Line(x - 9, y + 7, x + 9, y - 3, BROWN);
        Line(x - 8, y - 3, x + 9, y + 7, BROWN);
        Tri(x, y - 16, x - 8, y + 2, x + 8, y + 2, ORANGE);
        Tri(x, y - 9, x - 4, y + 1, x + 5, y + 1, YELLOW);
    }

    // Wildlife.
    for (int i = 0; i < WOLF_MAX; i++) {
        if (!wolfAlive[i]) continue;
        int x = (int)wx[i] - camX;
        int y = (int)wy[i] - camY;
        if (x < -30 || y < -30 || x > SW + 30 || y > SH + 30) continue;
        Disc(x, y, 11, Rgb(91, 87, 82));
        Disc(x + 7, y - 5, 6, Rgb(112, 105, 96));
        Tri(x + 4, y - 12, x + 3, y - 21, x + 11, y - 14, DKGRAY);
        Disc(x + 9, y - 6, 2, RED);
    }

    // Player.
    int sx = (int)px - camX;
    int sy = (int)py - camY;
    Disc(sx, sy + 3, 11, Rgb(31, 51, 43));
    Disc(sx, sy, 9, Rgb(225, 184, 139));
    Rect(sx - 7, sy + 5, 14, 10, Rgb(63, 91, 137));
    Disc(sx, sy - 7, 8, Rgb(82, 57, 39));
    Pixel(sx - 3, sy, BLACK);
    Pixel(sx + 3, sy, BLACK);

    // Map edge.
    Box(-camX, -camY, WORLD_W, WORLD_H, Rgb(23, 51, 34));
}

void DrawBar(int x, int y, int w, int value, int color) {
    Rect(x, y, w, 8, DKGRAY);
    Rect(x, y, w * value / 100, 8, color);
    Box(x, y, w, 8, BLACK);
}

void DrawHUD() {
    Rect(10, 10, 235, 104, Rgb(24, 34, 29));
    Box(10, 10, 235, 104, Rgb(142, 153, 125));

    Text(20, 17, "WOODLAND", YELLOW, 2);
    Text(20, 43, "HEALTH", WHITE, 1);
    DrawBar(82, 44, 145, health, RED);
    Text(20, 58, "HUNGER", WHITE, 1);
    DrawBar(82, 59, 145, hunger, ORANGE);
    Text(20, 73, "THIRST", WHITE, 1);
    DrawBar(82, 74, 145, thirst, LTCYAN);

    u8 line[80];
    StrPrint(line, "WOOD %d   STONE %d", wood, stone);
    Text(20, 91, line, LTGREEN, 1);

    Rect(565, 10, 225, 70, Rgb(24, 34, 29));
    Box(565, 10, 225, 70, Rgb(142, 153, 125));
    StrPrint(line, "BERRIES %d", berries);
    Text(578, 20, line, PINK, 1);
    Text(578, 38, hasSpear ? "SPEAR: READY" : "SPEAR: NONE", YELLOW, 1);
    StrPrint(line, "DAY %d  %s", dayCount, IsNight() ? "NIGHT" : "DAYLIGHT");
    Text(578, 56, line, WHITE, 1);

    Rect(10, 525, 780, 65, Rgb(24, 34, 29));
    Box(10, 525, 780, 65, Rgb(142, 153, 125));
    Text(20, 535, "WASD / ARROWS MOVE   E GATHER / DRINK   F EAT", WHITE, 1);
    Text(20, 552, "C CAMPFIRE   T SPEAR   SPACE DEFEND   V SAVE   L LOAD", LTGREEN, 1);
    if (messageTime > 0) {
        Rect(235, 485, 330, 27, Rgb(24, 34, 29));
        Text(245, 492, message, YELLOW, 1);
    }
}

Window("WOODLAND: THE LONG WINTER", SW, SH);
MakeWorld();
Seed(Ticks());

while (1) {
    if (gameOver) {
        Clear(Rgb(20, 29, 25));
        Text(250, 175, "YOU DID NOT SURVIVE", LTRED, 2);
        Text(260, 225, "The wilderness was unforgiving.", WHITE, 1);
        Text(270, 280, "Press R to try again", YELLOW, 2);
        Text(285, 325, "ESC to quit", LTGRAY, 1);
        int k = ScanKey();
        if (k == KEY_ESC) Exit();
        if (k == 'r' || k == 'R') {
            wood = 0; stone = 0; berries = 2;
            health = 100; hunger = 100; thirst = 100;
            hasSpear = 0; px = 1080; py = 790;
            fireCount = 0; frameCount = 0; dayCount = 1;
            hitCooldown = 0; gameOver = 0;
            MakeWorld();
        }
        Frame();
        continue;
    }

    if (paused) {
        int k = ScanKey();
        if (k == 'p' || k == 'P' || k == KEY_ESC) paused = 0;
        Clear(Rgb(20, 29, 25));
        Text(335, 235, "PAUSED", YELLOW, 2);
        Text(255, 285, "Press P or ESC to continue", WHITE, 1);
        Frame();
        continue;
    }

    float speed = 2.35;
    if (KeyDown(KEY_SHIFT)) speed = 3.45;

    float tx = px;
    float ty = py;
    if (KeyDown('w') || KeyDown(KEY_UP)) ty -= speed;
    if (KeyDown('s') || KeyDown(KEY_DOWN)) ty += speed;
    if (KeyDown('a') || KeyDown(KEY_LEFT)) tx -= speed;
    if (KeyDown('d') || KeyDown(KEY_RIGHT)) tx += speed;

    if (!Blocked(tx, py)) px = tx;
    if (!Blocked(px, ty)) py = ty;

    int key = ScanKey();
    if (key == KEY_ESC) Exit();
    if (key == 'p' || key == 'P') paused = 1;
    if (key == 'e' || key == 'E') Gather();
    if (key == 'f' || key == 'F') EatBerries();
    if (key == 'c' || key == 'C') BuildFire();
    if (key == 't' || key == 'T') CraftSpear();
    if (key == KEY_SPACE) UseSpear();
    if (key == 'v' || key == 'V') SaveGame();
    if (key == 'l' || key == 'L') LoadGame();

    frameCount++;
    if (frameCount % 3600 == 0) dayCount++;
    if (frameCount % 520 == 0) hunger = Max(0, hunger - 1);
    if (frameCount % 430 == 0) thirst = Max(0, thirst - 1);
    if (frameCount % 1200 == 0 && hunger == 0) health = Max(0, health - 4);
    if (frameCount % 900 == 0 && thirst == 0) health = Max(0, health - 6);
    if (frameCount % 360 == 0 && hunger > 70 && thirst > 70 && health < 100)
        health = Min(100, health + 1);

    if (hitCooldown > 0) hitCooldown--;
    if (messageTime > 0) messageTime--;

    UpdateWolves();

    if (health <= 0) gameOver = 1;

    int camX = Clamp((int)px - SW / 2, 0, WORLD_W - SW);
    int camY = Clamp((int)py - SH / 2, 0, WORLD_H - SH);

    DrawWorld(camX, camY);
    DrawHUD();

    if (IsNight()) {
        Rect(0, 0, SW, 5, Rgb(34, 42, 71));
        Text(350, 90, "NIGHT", LTBLUE, 1);
    }

    Frame();
}
