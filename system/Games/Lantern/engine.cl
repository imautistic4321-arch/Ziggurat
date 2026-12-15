// engine.cl - palette, atlas, drawing tiles and sprites, light and shadow
//
// Palette: entries 16 + c * 7 + l hold art color c at light level l (0 dark .. 6 full),
// so lighting a pixel is one add. Dark levels lean blue like moonlight. 240..255 are
// colors that glow. 0..15 stay the system's colors. The system puts its own palette
// back when Lantern ends.

// ------------------------------------------------------------------ small helpers

void SFX(int f, int ms) { Beep(f, ms); }

void Msg(u8 *s) {
    for (int k = 3; k > 0; k--) {
        StrCpy(msgs + k * 64, msgs + (k - 1) * 64);
        msgT[k] = msgT[k - 1];
    }
    StrCpy(msgs, s);
    msgT[0] = 360;
}

float AngDiff(float a, float b) {
    float d = a - b;
    while (d > PI) d = d - TAU;
    while (d < -PI) d = d + TAU;
    return FAbs(d);
}

int TileAt(float x, float y) {
    if (x < 0 || y < 0 || x >= WPX || y >= WPX) return T_TREE;
    return map[((int)y >> 4) * MW + ((int)x >> 4)];
}

int Solid(float x, float y, int ghost) {
    int t = TileAt(x, y);
    if (ghost == 2) return x < 16 || y < 16 || x >= WPX - 16 || y >= WPX - 16;
    if (ghost == 1 && (t == T_TREE || t == T_GRAVE)) return 0;
    return sol[t];
}

int Blocked(float x, float y, int r, int ghost) {
    if (Solid(x - r, y, ghost)) return 1;
    if (Solid(x + r, y, ghost)) return 1;
    if (Solid(x - r, y - r, ghost)) return 1;
    if (Solid(x + r, y - r, ghost)) return 1;
    return 0;
}

void TryMove(float x, float y, float dx, float dy, int r, int ghost) {
    rx = x;
    ry = y;
    if (!Blocked(x + dx, y, r, ghost)) rx = x + dx;
    if (!Blocked(rx, y + dy, r, ghost)) ry = y + dy;
}

int LOS(float x0, float y0, float x1, float y1) {
    float dx = x1 - x0;
    float dy = y1 - y0;
    float d = Sqrt(dx * dx + dy * dy);
    int n = (int)(d / 6);
    for (int i = 1; i < n; i++) {
        int t = TileAt(x0 + dx * i / n, y0 + dy * i / n);
        if (opq[t]) return 0;
    }
    return 1;
}

int IsNight() { return gmin >= 1200 || gmin < 300; }

int Ambient() {
    float t = gmin;
    if (t >= 420 && t < 1020) return 255;
    if (t >= 1020 && t < 1200) return 255 - (int)((t - 1020) * 238 / 180);
    if (t >= 300 && t < 420) return 17 + (int)((t - 300) * 238 / 120);
    return 17;
}

float LanternR() {
    float r = 100;
    if (fuel < 25) r = 42 + fuel * 58 / 25;
    return r;
}

float HandX() { return px + Cos(face) * 6; }
float HandY() { return py - 7 + Sin(face) * 4; }

void Spark(float x, float y, float vx, float vy, int life, int col) {
    if (np >= MAXP) return;
    pX[np] = x; pY[np] = y; pVX[np] = vx; pVY[np] = vy; pLife[np] = life; pCol[np] = col;
    np++;
}

void Burst(float x, float y, int n, int col, float sp) {
    for (int i = 0; i < n; i++) {
        int a = RandInt(0, 359);
        float s = sp * RandInt(30, 100) / 100;
        Spark(x, y, cosT[a] * s, sinT[a] * s, RandInt(15, 40), col);
    }
}

// ------------------------------------------------------------------ palette

int FindPal(int r, int g, int b) {
    int best = 0;
    int bd = 1000000;
    for (int c = 0; c < NPAL; c++) {
        int dr = r - palR[c];
        int dg = g - palG[c];
        int db = b - palB[c];
        int d = dr * dr + dg * dg + db * db;
        if (d < bd) { bd = d; best = c; }
    }
    return best;
}

int Full(int c) { return 16 + c * LEVELS + LEVELS - 1; }
int Lit(int c, int l) { return 16 + c * LEVELS + l; }

void SetRamps(int hurt) {
    for (int c = 0; c < NPAL; c++)
        for (int l = 0; l < LEVELS; l++) {
            float t = l / 6.0;
            float f = 0.05 + 0.35 * t + 0.60 * t * t;
            float r = palR[c] * f * (0.70 + 0.30 * t);
            float g = palG[c] * f * (0.84 + 0.16 * t);
            float b = palB[c] * f * (1.30 - 0.30 * t);
            if (hurt) { r = r * 1.2 + 50 * f + 12; g = g * 0.4; b = b * 0.4; }
            Palette(16 + c * LEVELS + l, Clamp((int)r, 0, 255), Clamp((int)g, 0, 255), Clamp((int)b, 0, 255));
        }
    rampHurt = hurt;
}

void SetGlows() {
    Palette(E_FIRE, 255, 214, 92);
    Palette(E_ORANGE, 255, 142, 48);
    Palette(E_EMBER, 210, 64, 40);
    Palette(E_EYE, 236, 236, 224);
    Palette(E_REDEYE, 255, 60, 60);
    Palette(E_BEAM, 255, 236, 176);
    Palette(E_SMOKE, 88, 88, 100);
    Palette(E_BLOOD, 150, 22, 26);
    Palette(E_SPARK, 255, 255, 220);
    Palette(E_LAMP, 255, 200, 90);
    Palette(E_YELEYE, 230, 220, 70);
    Palette(E_TOWER, 255, 40, 40);
    Palette(E_PALE, 200, 220, 255);
    Palette(E_STATIC1, 36, 36, 46);
    Palette(E_STATIC2, 104, 104, 116);
    Palette(E_SHADOW, 12, 10, 16);
}

void LoadArt() {
    int w = 0;
    int h = 0;
    u8 *rgba = ImgLoad("/Games/Lantern/art.png", &w, &h);
    atlasM = MAlloc(w * h);
    for (int i = 0; i < w * h; i++) {
        if (rgba[i * 4 + 3] < 128) { atlasM[i] = 255; continue; }
        atlasM[i] = FindPal(rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2]);
    }
    Free(rgba);
    cOutline = FindPal(63, 38, 49);
    cDark = FindPal(38, 43, 68);
    cWhite = FindPal(255, 255, 255);
    cRed = FindPal(232, 69, 55);
    cYellow = FindPal(253, 190, 83);
    cOrange = FindPal(227, 134, 40);
    cGreen = FindPal(132, 198, 105);
    cCyan = FindPal(117, 227, 255);
    cWood = FindPal(234, 165, 108);
    cWoodD = FindPal(118, 59, 54);
    cStone = FindPal(192, 203, 220);
    cStoneD = FindPal(90, 105, 136);
    cBlue = FindPal(58, 120, 194);
}

// ------------------------------------------------------------------ tiles and sprites, into the view

// a whole tile, no see-through parts (ground)
void DrawBase(int t, int sx, int sy) {
    int ax = (t % 16) * 16;
    int ay = (t / 16) * 16;
    int x0 = sx < 0 ? -sx : 0;
    int x1 = sx + 16 > VW ? VW - sx : 16;
    if (x1 <= x0) return;
    for (int j = 0; j < 16; j++) {
        int yy = sy + j;
        if (yy < 0 || yy >= VH) continue;
        MemCpy(matbuf + yy * VW + sx + x0, atlasM + (ay + j) * ATLAS_W + ax + x0, x1 - x0);
    }
}

// mode 0 normal, 1 white flash, 2 see-through ghost, 3 a shadow with no detail
void DrawSpr(int t, int sx, int sy, int flip, int mode) {
    int ax = (t % 16) * 16;
    int ay = (t / 16) * 16;
    for (int j = 0; j < 16; j++) {
        int yy = sy + j;
        if (yy < 0 || yy >= VH) continue;
        u8 *row = matbuf + yy * VW;
        u8 *src = atlasM + (ay + j) * ATLAS_W + ax;
        for (int i = 0; i < 16; i++) {
            int xx = sx + i;
            if (xx < 0 || xx >= VW) continue;
            int m = src[flip ? 15 - i : i];
            if (m == 255) continue;
            if (mode == 1) m = cWhite;
            else if (mode == 2) { if ((i + j + frameN) & 1) continue; m = cStone; }
            else if (mode == 3) m = cOutline;
            row[xx] = m;
        }
    }
}

int IsPath(int x, int y) {
    if (x < 0 || y < 0 || x >= MW || y >= MH) return 1;
    int t = map[y * MW + x];
    return t == T_PATH || t == T_DOOR || t == T_DOOR2 || t == T_TOWER || t == T_FLOOR || t == T_FLOOR2 || t == T_WALL || t == T_WALL2;
}

// a dirt path tile with grass edges where the path ends
int PathTile(int x, int y) {
    int n = !IsPath(x, y - 1);
    int s = !IsPath(x, y + 1);
    int w = !IsPath(x - 1, y);
    int e = !IsPath(x + 1, y);
    if (n && w) return A_PATH_TL;
    if (n && e) return A_PATH_TR;
    if (s && w) return A_PATH_BL;
    if (s && e) return A_PATH_BR;
    if (n) return A_PATH_T;
    if (s) return A_PATH_B;
    if (w) return A_PATH_L;
    if (e) return A_PATH_R;
    return A_PATH_C;
}

int TreeTile(int v) {
    if (v == 0) return A_TREE_G;
    if (v == 1) return A_TREE_GS;
    if (v == 2) return A_TREE_GT;
    if (v == 3) return A_TREE_O;
    if (v == 4) return A_TREE_OS;
    return A_TREE_OT;
}

void DrawGround() {
    int tx0 = camX >> 4;
    int ty0 = camY >> 4;
    for (int ty = ty0; ty <= ty0 + 15; ty++) {
        if (ty >= MH) break;
        for (int tx = tx0; tx <= tx0 + 20; tx++) {
            if (tx >= MW) break;
            int c = ty * MW + tx;
            int t = map[c];
            int v = tvar[c];
            int sx = tx * 16 - camX;
            int sy = ty * 16 - camY;
            if (t == T_PATH) DrawBase(PathTile(tx, ty), sx, sy);
            else if (t == T_WATER) DrawBase(A_WATER0 + ((v + frameN / 20) & 3), sx, sy);
            else if (t == T_GRAVEL) DrawBase(A_GRAVEL, sx, sy);
            else if (t == T_FLOOR) DrawBase(v % 7 == 0 ? A_FLOOR_RUBBLE : A_FLOOR_CABIN, sx, sy);
            else if (t == T_FLOOR2) DrawBase(A_FLOOR_STONE, sx, sy);
            else if (t == T_WALL) { DrawBase(A_WALL_WOOD, sx, sy); if (v == 1) DrawSpr(A_WIN_WOOD, sx, sy, 0, 0); }
            else if (t == T_WALL2) { DrawBase(A_WALL_STONE, sx, sy); if (v == 1) DrawSpr(A_WIN_STONE, sx, sy, 0, 0); }
            else if (t == T_DOOR) { DrawBase(A_FLOOR_CABIN, sx, sy); DrawSpr(A_DOOR_WOOD, sx, sy, 0, 0); }
            else if (t == T_DOOR2) { DrawBase(A_FLOOR_STONE, sx, sy); DrawSpr(A_DOOR_STONE, sx, sy, 0, 0); }
            else if (t == T_TOWER) DrawBase(A_PATH_C, sx, sy);
            else DrawBase(v % 5 == 1 ? A_GRASS1 : (v % 11 == 2 ? A_GRASS2 : A_GRASS0), sx, sy);
        }
    }
}

// ------------------------------------------------------------------ light

void CastLight(float lx, float ly, int rad, int inten, int a0, int span) {
    int nr = rad * 3 / 2 * span / 360 + 10;
    if (nr > 300) nr = 300;
    for (int r = 0; r < nr; r++) {
        int ang = a0 - span / 2 + r * span / nr;
        while (ang < 0) ang = ang + 360;
        while (ang >= 360) ang = ang - 360;
        float dx = cosT[ang];
        float dy = sinT[ang];
        for (int s = 0; s < rad; s = s + 3) {
            int wx = (int)(lx + dx * s);
            int wy = (int)(ly + dy * s);
            if (wx < 0 || wy < 0 || wx >= WPX || wy >= WPX) break;
            int cx = (wx - camX) >> 2;
            int cy = (wy - camY) >> 2;
            if (cx >= 0 && cy >= 0 && cx < LGW && cy < LGH) {
                int f = rad - s;
                int v = inten * f * (rad + f) / (2 * rad * rad);
                int ci = cy * LGW + cx;
                if (v > lsrc[ci]) lsrc[ci] = v;
            }
            if (opq[map[(wy >> 4) * MW + (wx >> 4)]]) break;
        }
    }
}

int OnScreen(float x, float y, int pad) {
    return x > camX - pad && x < camX + VW + pad && y > camY - pad && y < camY + VH + pad;
}

int PlayerHome() { return bid[((int)(py - 2) >> 4) * MW + ((int)px >> 4)]; }

void Lighting(int titleMode) {
    for (int i = 0; i < NCELL; i++) lsrc[i] = 0;
    int amb = Ambient();
    if (!titleMode) {
        float hx = HandX();
        float hy = HandY();
        int deg = (int)(face * 180 / PI);
        if (lanternOn) {
            int fl = RandInt(-3, 3);
            if (fuel < 15) fl = RandInt(-14, 6);
            if (focus) {
                CastLight(hx, hy, 210, 255, deg, 44);
                CastLight(hx, hy, 46 + fl, 160, deg, 360);
            } else CastLight(hx, hy, (int)LanternR() + fl, 235, deg, 360);
        }
        CastLight(px, py - 8, 24, 60, 0, 360);
    }
    for (int i = 0; i < nf; i++) {
        if (fLife[i] <= 0 || !OnScreen(fX[i], fY[i], 110)) continue;
        int r = 88 + RandInt(-5, 5);
        if (fLife[i] < 900) r = 30 + fLife[i] * 58 / 900;
        CastLight(fX[i], fY[i] - 6, r, 240, 0, 360);
    }
    for (int i = 0; i < nq; i++) {
        if (qLife[i] <= 0 || !OnScreen(qX[i], qY[i], 120)) continue;
        int r = 112 + RandInt(-8, 8);
        if (qLife[i] < 200) r = 20 + qLife[i] * 92 / 200;
        CastLight(qX[i], qY[i], r, 250, 0, 360);
    }
    if (radioFixed && OnScreen(towerX, towerY - 40, 60) && (frameN / 30) % 2 == 0) CastLight(towerX, towerY - 44, 34, 210, 0, 360);
    int home = titleMode ? 0 : PlayerHome();
    int vstr = 50;
    if (!titleMode && mind < 70) vstr = 50 + (int)((70 - mind) * 4);
    for (int cy = 0; cy < LGH; cy++)
        for (int cx = 0; cx < LGW; cx++) {
            int ci = cy * LGW + cx;
            int a = amb;
            int wx = camX + cx * 4 + 2;
            int wy = camY + cy * 4 + 2;
            if (home && bid[(wy >> 4) * MW + (wx >> 4)] == home) a = a * 45 / 100;   // indoors is darker
            int v = a + lsrc[ci];
            if (v > 255) v = 255;
            v = v - vig[ci] * vstr / 256;
            if (v < 0) v = 0;
            lraw[ci] = v;
        }
    for (int cy = 0; cy < LGH; cy++) {
        int y0 = cy > 0 ? cy - 1 : 0;
        int y1 = cy < LGH - 1 ? cy + 1 : LGH - 1;
        for (int cx = 0; cx < LGW; cx++) {
            int x0 = cx > 0 ? cx - 1 : 0;
            int x1 = cx < LGW - 1 ? cx + 1 : LGW - 1;
            int s = lraw[cy * LGW + cx] * 4 + lraw[y0 * LGW + cx] + lraw[y1 * LGW + cx] + lraw[cy * LGW + x0] + lraw[cy * LGW + x1];
            lbl[cy * LGW + cx] = s / 8;
        }
    }
}

// the view, lit, doubled onto the screen
void Composite() {
    for (int y = 0; y < VH; y++) {
        int crow = (y >> 2) * LGW;
        int by = (y & 3) * 4;
        u8 *mrow = matbuf + y * VW;
        u8 *drow = scr + y * 1280;
        for (int x = 0; x < VW; x++) {
            int l = (lbl[crow + (x >> 2)] * 7 + bay[by + (x & 3)] * 16) >> 8;
            if (l > 6) l = 6;
            int p = 16 + mrow[x] * 7 + l;
            drow[x * 2] = p;
            drow[x * 2 + 1] = p;
        }
        MemCpy(drow + 640, drow, 640);
    }
}

// ------------------------------------------------------------------ drawing straight onto the screen, in view pixels

void EPix(int x, int y, int c) {
    if (x < 0 || y < 0 || x >= VW || y >= VH) return;
    int o = y * 1280 + x * 2;
    scr[o] = c; scr[o + 1] = c; scr[o + 640] = c; scr[o + 641] = c;
}

void UIRect(int x, int y, int w, int h, int c) {
    for (int j = y; j < y + h; j++) {
        if (j < 0 || j >= VH) continue;
        int x0 = x < 0 ? 0 : x;
        int x1 = x + w > VW ? VW : x + w;
        if (x1 <= x0) continue;
        MemSet(scr + j * 1280 + x0 * 2, c, (x1 - x0) * 2);
        MemSet(scr + j * 1280 + 640 + x0 * 2, c, (x1 - x0) * 2);
    }
}

void UIBox(int x, int y, int w, int h, int fill, int edge) {
    UIRect(x, y, w, h, edge);
    UIRect(x + 1, y + 1, w - 2, h - 2, fill);
}

// a tile from the atlas, unlit, scale 1 or more view pixels per pixel
void UISpr(int t, int x, int y, int level, int sc) {
    int ax = (t % 16) * 16;
    int ay = (t / 16) * 16;
    for (int j = 0; j < 16; j++)
        for (int i = 0; i < 16; i++) {
            int m = atlasM[(ay + j) * ATLAS_W + ax + i];
            if (m == 255) continue;
            int c = 16 + m * 7 + level;
            if (sc == 1) EPix(x + i, y + j, c);
            else UIRect(x + i * sc, y + j * sc, sc, sc, c);
        }
}

void Init() {
    matbuf = MAlloc(VW * VH);
    scr = MAlloc(640 * 480);
    mapImg = MAlloc(256 * 256);
    for (int a = 0; a < 360; a++) {
        sinT[a] = Sin(a * PI / 180);
        cosT[a] = Cos(a * PI / 180);
    }
    for (int cy = 0; cy < LGH; cy++)
        for (int cx = 0; cx < LGW; cx++) {
            int dx = cx - 40;
            int dy = cy - 30;
            int v = (dx * dx * 255 / 1600 + dy * dy * 255 / 900) / 2;
            if (v > 255) v = 255;
            vig[cy * LGW + cx] = v;
        }
    LoadArt();
    SetRamps(0);
    SetGlows();
}
