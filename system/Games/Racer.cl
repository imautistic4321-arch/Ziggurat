// Racer - a 3D road race against the clock. Up speeds up, Down brakes,
// Left/Right steer, P pauses, Esc quits. Reach checkpoints to get more time.
//@ 9999999999999999
//@ 9999999999999999
//@ 9999999999999999
//@ 2222229999222222
//@ 2222222888222222
//@ 22222c888882222a
//@ 2222cf88888f2222
//@ 222cf8888888fc22
//@ 22cf888888888fc2
//@ 2cf88888888888fc
//@ cf888888888888fc
//@ f88884444888888f
//@ 8888444444448888
//@ 8888477777748888
//@ 8888400000048888
//@ 8888444444448888

#define W 360
#define H 220
#define HZ 96

struct Car { float z, lane; int color; };
Car cars[12];
float pos, speed, curv, px, timeLeft, best, hillsOff;
int sky1, sky2, sky3, hill1, hill2, grass1, grass2, road1, road2;
int crashed, paused, checkpoint;

float TrackCurve(float d) { return Sin(d / 1300.0) * 0.9 + Sin(d / 470.0) * 0.5 + Sin(d / 2900.0) * 0.4; }

void PlaceCars() {
    for (int i = 0; i < 12; i++) {
        cars[i].z = 400 + i * 350 + RandInt(0, 200);
        cars[i].lane = RandInt(0, 2) - 1;
        int c[5] = { LTBLUE, YELLOW, PURPLE, LTCYAN, WHITE };
        cars[i].color = c[RandInt(0, 4)];
    }
}

void DrawCar(int cx, int y, float s, int color) {
    int w = (int)(44 * s), h = (int)(22 * s);
    if (w < 3) w = 3;
    if (h < 2) h = 2;
    Rect(cx - w / 2, y - h, w, h, color);
    Rect(cx - w / 2 + w / 6, y - h - h / 2, w * 2 / 3, h / 2 + 1, color);
    Rect(cx - w / 2 + w / 5, y - h - h / 2 + h / 8, w * 3 / 5, h / 3, DKGRAY);
    Rect(cx - w / 2, y - h / 3, w / 5, h / 3, BLACK);
    Rect(cx + w / 2 - w / 5, y - h / 3, w / 5, h / 3, BLACK);
    Rect(cx - w / 2 + 1, y - h + 1, w / 6, h / 5 + 1, LTRED);
    Rect(cx + w / 2 - w / 6 - 1, y - h + 1, w / 6, h / 5 + 1, LTRED);
}

// x of the road's middle (0..1 of the screen) at a perspective depth
float Mid(float persp) { float k = 1 - persp; return 0.5 + curv * k * k * k; }

void Draw() {
    // sky and hills that drift with the bends
    for (int y = 0; y < HZ; y++) Rect(0, y, W, 1, y < 40 ? sky1 : y < 70 ? sky2 : sky3);
    for (int x = 0; x < W; x += 2) {
        float hx = x + hillsOff;
        int hh = (int)(18 + Sin(hx * 0.02) * 10 + Sin(hx * 0.053) * 6);
        Rect(x, HZ - hh, 2, hh, hill1);
        int hm = (int)(8 + Sin(hx * 0.041 + 2) * 5);
        Rect(x, HZ - hm, 2, hm, hill2);
    }
    for (int y = HZ; y < H; y++) {
        float persp = (y - HZ) / (float)(H - HZ);
        float mid = Mid(persp);
        float rw = (0.1 + persp * 0.8) * 0.5, clip = rw * 0.15;
        int lg = (int)((mid - rw - clip) * W), lc = (int)((mid - rw) * W);
        int rc = (int)((mid + rw) * W), rg = (int)((mid + rw + clip) * W);
        float k = 1 - persp;
        int grass = Sin(20 * k * k * k + pos * 0.1) > 0 ? grass1 : grass2;
        int kerb = Sin(80 * k * k + pos * 0.5) > 0 ? RED : WHITE;
        int road = Sin(60 * k * k + pos * 0.3) > 0 ? road1 : road2;
        Rect(0, y, lg, 1, grass);
        Rect(lg, y, lc - lg, 1, kerb);
        Rect(lc, y, rc - lc, 1, road);
        Rect(rc, y, rg - rc, 1, kerb);
        Rect(rg, y, W - rg, 1, grass);
        if (kerb == WHITE) {
            int lw = Max(1, (int)(rw * W * 0.03));
            Rect((int)(mid * W) - lw / 2, y, lw, 1, WHITE);
        }
    }
    // traffic, far to near
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < 12; i++) {
            float d = cars[i].z - pos;
            if (d < 4 || d > 400) continue;
            if ((pass == 0) != (d > 120)) continue;
            float persp = 40.0 / d;
            if (persp > 1) persp = 1;
            int y = HZ + (int)(persp * (H - HZ));
            float rw = (0.1 + persp * 0.8) * 0.5;
            int cx = (int)((Mid(persp) + cars[i].lane * rw * 0.6) * W);
            DrawCar(cx, y, persp * 1.1, cars[i].color);
        }
    // the player's car
    int pcx = (int)((0.5 + px * 0.5) * W);
    DrawCar(pcx, H - 6, 1.3, crashed > 0 && (crashed / 4) % 2 ? WHITE : RED);
    // dashboard
    u8 s[64];
    StrPrint(s, "%3d km/h", (int)(speed * 0.9));
    TextBg(6, 6, s, WHITE, BLACK);
    StrPrint(s, "TIME %d", (int)timeLeft);
    Text(W / 2 - 40, 6, s, timeLeft < 10 ? LTRED : YELLOW, 2);
    StrPrint(s, "%d m", (int)(pos / 10));
    TextBg(W - 80, 6, s, WHITE, BLACK);
    if (paused) Text(W / 2 - 48, 100, "PAUSED", YELLOW, 2);
}

int Race() {
    pos = 0; speed = 0; curv = 0; px = 0; timeLeft = 45; crashed = 0; checkpoint = 1; hillsOff = 0;
    PlaceCars();
    int last = Ticks();
    while (timeLeft > 0) {
        int k = ScanKey();
        if (k == KEY_ESC) { Silence(); return 0; }
        if (k == 'p' || k == 'P') { paused = !paused; if (paused) Silence(); }
        int now = Ticks();
        float dt = (now - last) / 1000.0;
        last = now;
        if (dt > 0.05) dt = 0.05;
        if (!paused) {
            if (crashed > 0) crashed--;
            if (KeyDown(KEY_UP) && crashed == 0) speed += 90 * dt;
            else speed -= 35 * dt;
            if (KeyDown(KEY_DOWN)) speed -= 160 * dt;
            if (KeyDown(KEY_LEFT)) px -= 1.1 * dt;
            if (KeyDown(KEY_RIGHT)) px += 1.1 * dt;
            float target = TrackCurve(pos);
            curv += (target - curv) * dt * 0.8;
            px -= curv * speed * dt * 0.0035;        // bends push the car outward
            hillsOff += curv * speed * dt * 0.6;
            if (FAbs(px) > 0.75) { if (speed > 60) speed -= 140 * dt; }   // on the grass
            if (px < -1.1) px = -1.1;
            if (px > 1.1) px = 1.1;
            speed = speed < 0 ? 0 : speed > 260 ? 260 : speed;
            pos += speed * dt * 2;
            timeLeft -= dt;
            for (int i = 0; i < 12; i++) {
                float d = cars[i].z - pos;
                cars[i].z += 70 * dt * 2;               // traffic drives too, slower
                if (d < -20) { cars[i].z = pos + 400 + RandInt(0, 300); cars[i].lane = RandInt(0, 2) - 1; }
                if (d > 0 && d < 9 && FAbs(px - cars[i].lane * 0.42) < 0.3 && crashed == 0) {
                    speed *= 0.25; crashed = 40; Beep(110, 160);
                }
            }
            if (pos > checkpoint * 3000) { checkpoint++; timeLeft += 18; Play("T200 O5 C8 E8 G8"); }
            if (crashed == 0 && speed > 1) Sound(55 + (int)(speed * 0.7)); else Silence();
        }
        Draw();
        Frame();
    }
    Silence();
    if (pos / 10 > best) { best = pos / 10; u8 *t = StrFmt("%d", (int)best); FileWrite("/Home/racer.hi", t, StrLen(t)); }
    return 1;
}

Window("Racer", W, H);
sky1 = Rgb(40, 60, 160); sky2 = Rgb(70, 110, 200); sky3 = Rgb(140, 170, 230);
hill1 = Rgb(40, 90, 60); hill2 = Rgb(30, 70, 40); grass1 = Rgb(40, 170, 40); grass2 = Rgb(20, 120, 20);
road1 = Rgb(100, 100, 105); road2 = Rgb(80, 80, 85);
u8 *hi = FileRead("/Home/racer.hi");
if (hi) best = StrToInt(hi);
while (1) {
    Clear(BLACK);
    Text(W / 2 - TextW("RACER", 5) / 2, 40, "RACER", LTRED, 5);
    Text(W / 2 - TextW("Up gas  Down brake  Left/Right steer", 1) / 2, 110, "Up gas  Down brake  Left/Right steer", WHITE, 1);
    Text(W / 2 - TextW("checkpoints every 300 m add time", 1) / 2, 124, "checkpoints every 300 m add time", LTGRAY, 1);
    u8 s[48];
    StrPrint(s, "best %d m", (int)best);
    Text(W / 2 - TextW(s, 1) / 2, 150, s, YELLOW, 1);
    Text(W / 2 - TextW("Enter to race", 2) / 2, 180, "Enter to race", YELLOW, 2);
    Frame();
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    if (k == KEY_ENTER) {
        if (Race()) {
            Play("T120 O4 G8 E8 C4");
            StrPrint(s, "%d m", (int)(pos / 10));
            for (int i = 0; i < 120; i++) {
                Rect(W / 2 - 90, 70, 180, 60, BLACK);
                Text(W / 2 - TextW("TIME UP", 3) / 2, 78, "TIME UP", LTRED, 3);
                Text(W / 2 - TextW(s, 2) / 2, 106, s, YELLOW, 2);
                Frame();
            }
        }
    }
}
