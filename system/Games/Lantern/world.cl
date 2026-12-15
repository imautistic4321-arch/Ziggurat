// world.cl - a new forest every game: thickets and clearings, a lake, wooden cabins,
// the stone research station with its graves, the radio tower, dirt paths between

void SetT(int x, int y, int t) {
    if (x >= 0 && y >= 0 && x < MW && y < MH) map[y * MW + x] = t;
}

int GetT(int x, int y) {
    if (x < 0 || y < 0 || x >= MW || y >= MH) return T_TREE;
    return map[y * MW + x];
}

int Natural(int t) { return t == T_GRASS || t == T_TREE || t == T_BUSH || t == T_GRAVEL || t == T_PICKED || t == T_WATER; }

void Clearing(int cx, int cy, int r, int t) {
    for (int y = cy - r; y <= cy + r; y++)
        for (int x = cx - r; x <= cx + r; x++) {
            int dx = x - cx;
            int dy = y - cy;
            if (dx * dx + dy * dy <= r * r && Natural(GetT(x, y))) SetT(x, y, t);
        }
}

int AreaFree(int x0, int y0, int w, int h) {
    if (x0 < 5 || y0 < 5 || x0 + w > MW - 5 || y0 + h > MH - 5) return 0;
    for (int i = 0; i < nb; i++)
        if (x0 < bX[i] + bW[i] + 6 && x0 + w + 6 > bX[i] && y0 < bY[i] + bH[i] + 6 && y0 + h + 6 > bY[i]) return 0;
    int cx = x0 + w / 2 - startTX;
    int cy = y0 + h / 2 - startTY;
    if (cx * cx + cy * cy < 18 * 18) return 0;
    return 1;
}

void Building(int x0, int y0, int w, int h, int stone) {
    int wall = stone ? T_WALL2 : T_WALL;
    int floor = stone ? T_FLOOR2 : T_FLOOR;
    for (int y = y0 - 2; y < y0 + h + 2; y++)
        for (int x = x0 - 2; x < x0 + w + 2; x++) SetT(x, y, T_GRASS);
    for (int y = y0; y < y0 + h; y++)
        for (int x = x0; x < x0 + w; x++) {
            int edge = x == x0 || y == y0 || x == x0 + w - 1 || y == y0 + h - 1;
            SetT(x, y, edge ? wall : floor);
            bid[y * MW + x] = nb + 1;
            // windows in the long walls
            if (edge && (y == y0 + h - 1 || y == y0) && x > x0 && x < x0 + w - 1 && (x - x0) % 3 == 1) tvar[y * MW + x] = 1;
            else if (edge) tvar[y * MW + x] = 0;
        }
    if (stone) {                            // an inner wall with a gap
        int wx = x0 + w / 2;
        for (int y = y0 + 1; y < y0 + h - 1; y++) if (y != y0 + h / 2) { SetT(wx, y, wall); tvar[y * MW + wx] = 0; }
    }
    // the door is in the front (bottom) wall, so the roof never hides it
    doorX = x0 + w / 2 + (stone ? 2 : 0);
    doorY = y0 + h - 1;
    SetT(doorX, doorY, stone ? T_DOOR2 : T_DOOR);
    doorY++;
    bX[nb] = x0; bY[nb] = y0; bW[nb] = w; bH[nb] = h; bStone[nb] = stone;
    nb++;
}

void Path(int x0, int y0, int x1, int y1) {
    int x = x0;
    int y = y0;
    for (int guard = 0; guard < 900 && (x != x1 || y != y1); guard++) {
        if (Natural(GetT(x, y))) SetT(x, y, T_PATH);
        if (Natural(GetT(x + 1, y))) SetT(x + 1, y, T_PATH);
        if (Natural(GetT(x, y + 1))) SetT(x, y + 1, T_PATH);
        if (RandInt(0, 99) < 20) {
            int r = RandInt(0, 3);
            if (r == 0 && x < MW - 5) x++;
            if (r == 1 && x > 4) x--;
            if (r == 2 && y < MH - 5) y++;
            if (r == 3 && y > 4) y--;
        } else if (Abs(x1 - x) > Abs(y1 - y)) x = x + Sign(x1 - x);
        else y = y + Sign(y1 - y);
    }
}

void AddItem(int k, int x, int y, int n) {
    if (ni >= MAXI) return;
    iX[ni] = x; iY[ni] = y; iK[ni] = k; iN[ni] = n;
    ni++;
}

void ItemIn(int b, int k, int n) {
    for (int tries = 0; tries < 50; tries++) {
        int tx = bX[b] + 1 + RandInt(0, bW[b] - 3);
        int ty = bY[b] + 1 + RandInt(0, bH[b] - 3);
        int t = GetT(tx, ty);
        if (t == T_FLOOR || t == T_FLOOR2) {
            AddItem(k, tx * 16 + 8, ty * 16 + 13, n);
            return;
        }
    }
}

void ItemWild(int k, int nearTree) {
    for (int tries = 0; tries < 60; tries++) {
        int tx = RandInt(4, MW - 5);
        int ty = RandInt(4, MH - 5);
        int t = GetT(tx, ty);
        if (t != T_GRASS && t != T_PATH) continue;
        if (nearTree && GetT(tx + 1, ty) != T_TREE && GetT(tx - 1, ty) != T_TREE && GetT(tx, ty - 1) != T_TREE) continue;
        AddItem(k, tx * 16 + 8, ty * 16 + 13, 0);
        return;
    }
}

void AddMonster(int k, float x, float y) {
    if (nm >= MAXM) return;
    mX[nm] = x; mY[nm] = y; mK[nm] = k; mSt[nm] = 0; mTimer[nm] = 0; mCd[nm] = 60; mFl[nm] = 0;
    mAng[nm] = 0; mSide[nm] = RandInt(0, 1) * 2 - 1;
    mHP[nm] = k == K_SHADE ? 60 : k == K_CRAWL ? 130 : 40;
    nm++;
}

void AddFire(float x, float y, int life) {
    if (nf >= MAXF) return;
    fX[nf] = x; fY[nf] = y; fLife[nf] = life;
    nf++;
}

int TreeKind() {
    int r = RandInt(0, 99);
    if (r < 34) return 0;
    if (r < 52) return 1;
    if (r < 70) return 2;
    if (r < 82) return 3;
    if (r < 91) return 4;
    return 5;
}

void NewWorld() {
    for (int i = 0; i < 16384; i++) {
        int t = T_GRASS;
        if (RandInt(0, 99) < 12) t = T_TREE;
        else if (RandInt(0, 99) < 3) t = T_BUSH;
        map[i] = t;
        tvar[i] = RandInt(0, 255);
        bid[i] = 0;
        seen[i] = 0;
    }
    for (int k = 0; k < 600; k++) {
        int cx = RandInt(0, MW - 1);
        int cy = RandInt(0, MH - 1);
        int r = RandInt(2, 5);
        for (int y = cy - r; y <= cy + r; y++)
            for (int x = cx - r; x <= cx + r; x++)
                if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r && RandInt(0, 99) < 55) SetT(x, y, T_TREE);
    }
    for (int k = 0; k < 60; k++) Clearing(RandInt(4, MW - 5), RandInt(4, MH - 5), RandInt(2, 4), T_GRASS);
    for (int k = 0; k < 90; k++) SetT(RandInt(2, MW - 3), RandInt(2, MH - 3), T_GRAVEL);
    for (int k = 0; k < 220; k++) SetT(RandInt(2, MW - 3), RandInt(2, MH - 3), T_BUSH);
    int lx = RandInt(20, MW - 20);
    int ly = RandInt(20, MH - 20);
    for (int k = 0; k < 9; k++) {
        int cx = lx + RandInt(-6, 6);
        int cy = ly + RandInt(-5, 5);
        int r = RandInt(3, 6);
        for (int y = cy - r; y <= cy + r; y++)
            for (int x = cx - r; x <= cx + r; x++)
                if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r) SetT(x, y, T_WATER);
    }
    for (int i = 0; i < MW; i++)
        for (int j = 0; j < 2; j++) {
            SetT(i, j, T_TREE); SetT(i, MH - 1 - j, T_TREE);
            SetT(j, i, T_TREE); SetT(MW - 1 - j, i, T_TREE);
        }
    startTX = RandInt(40, MW - 40);
    startTY = RandInt(40, MH - 40);
    for (int y = startTY - 6; y <= startTY + 6; y++)
        for (int x = startTX - 6; x <= startTX + 6; x++)
            if ((x - startTX) * (x - startTX) + (y - startTY) * (y - startTY) <= 36) SetT(x, y, T_GRASS);
    nb = 0;
    int doors[16];
    for (int tries = 0; tries < 500 && nb < 6; tries++) {
        int station = nb == 0;
        int w = station ? 13 : RandInt(6, 8);
        int h = station ? 8 : RandInt(5, 6);
        int x0 = RandInt(5, MW - w - 5);
        int y0 = RandInt(5, MH - h - 5);
        if (!AreaFree(x0, y0, w, h)) continue;
        Building(x0, y0, w, h, station);
        doors[(nb - 1) * 2] = doorX;
        doors[(nb - 1) * 2 + 1] = doorY;
    }
    // graves beside the station
    for (int k = 0; k < 5 && nb > 0; k++) {
        int gx = bX[0] - 2 + k * 2;
        int gy = bY[0] + bH[0] + 2;
        if (GetT(gx, gy) == T_GRASS) SetT(gx, gy, T_GRAVE);
    }
    int tx = 0;
    int ty = 0;
    for (int tries = 0; tries < 300; tries++) {
        tx = RandInt(8, MW - 11);
        ty = RandInt(8, MH - 11);
        int dx = tx - startTX;
        int dy = ty - startTY;
        if (dx * dx + dy * dy < 40 * 40) continue;
        int clash = 0;
        for (int i = 0; i < nb; i++)
            if (tx > bX[i] - 6 && tx < bX[i] + bW[i] + 6 && ty > bY[i] - 6 && ty < bY[i] + bH[i] + 6) clash = 1;
        if (!clash) break;
    }
    for (int y = ty - 4; y <= ty + 4; y++)
        for (int x = tx - 4; x <= tx + 4; x++) SetT(x, y, (x - tx) * (x - tx) + (y - ty) * (y - ty) <= 5 ? T_PATH : T_GRASS);
    SetT(tx, ty, T_TOWER);
    towerTX = tx;
    towerTY = ty;
    towerX = tx * 16 + 8;
    towerY = ty * 16 + 30;
    for (int i = 0; i < nb; i++) Path(startTX, startTY, doors[i * 2], doors[i * 2 + 1]);
    Path(startTX, startTY, tx, ty + 2);
    for (int y = startTY - 2; y <= startTY + 2; y++)
        for (int x = startTX - 2; x <= startTX + 2; x++) SetT(x, y, T_PATH);
    for (int i = 0; i < 16384; i++) if (map[i] == T_TREE) tvar[i] = TreeKind();
    ni = 0;
    nm = 0;
    nf = 0;
    nq = 0;
    np = 0;
    ItemIn(0, I_PART, 0);
    ItemIn(0, I_NOTE, 0);
    ItemIn(0, I_NOTE, 3);
    ItemIn(0, I_FUEL, 0);
    ItemIn(0, I_FUEL, 0);
    ItemIn(0, I_FOOD, 0);
    ItemIn(0, I_BAND, 0);
    ItemIn(0, I_FLARE, 0);
    int pb1 = 1 + RandInt(0, nb - 2);
    int pb2 = pb1;
    while (pb2 == pb1 && nb > 2) pb2 = 1 + RandInt(0, nb - 2);
    int note = 1;
    for (int b = 1; b < nb; b++) {
        if (b == pb1) ItemIn(b, I_PART, 1);
        if (b == pb2) ItemIn(b, I_PART, 2);
        if (note == 3) note = 4;
        if (note <= 6) { ItemIn(b, I_NOTE, note); note++; }
        if (RandInt(0, 99) < 70) ItemIn(b, I_FUEL, 0);
        ItemIn(b, I_FOOD, 0);
        if (RandInt(0, 99) < 50) ItemIn(b, I_FOOD, 0);
        ItemIn(b, I_CLOTH, 0);
        if (RandInt(0, 99) < 40) ItemIn(b, I_FLARE, 0);
        if (RandInt(0, 99) < 40) ItemIn(b, I_BAND, 0);
        ItemIn(b, I_WOOD, 0);
    }
    for (int k = 0; k < 45; k++) ItemWild(I_WOOD, 1);
    for (int k = 0; k < 12; k++) ItemWild(I_CLOTH, 0);
    for (int k = 0; k < 6; k++) ItemWild(I_FUEL, 0);
    for (int k = 0; k < 8; k++) ItemWild(I_FOOD, 0);
    for (int k = 0; k < 3; k++) ItemWild(I_FLARE, 0);
    int sx = startTX * 16 + 8;
    int sy = startTY * 16 + 8;
    AddItem(I_WOOD, sx + 30, sy - 10, 0);
    AddItem(I_WOOD, sx - 26, sy + 18, 0);
    AddItem(I_FOOD, sx + 14, sy + 28, 0);
    AddFire(sx, sy + 6, 3600);
    for (int b = 0; b < nb; b++)
        if (b == 0 || RandInt(0, 99) < 50) {
            int tx2 = bX[b] + 2 + RandInt(0, bW[b] - 5);
            int ty2 = bY[b] + 2 + RandInt(0, bH[b] - 5);
            int t = GetT(tx2, ty2);
            if (t == T_FLOOR || t == T_FLOOR2) AddMonster(K_CRAWL, tx2 * 16 + 8, ty2 * 16 + 12);
        }
}
