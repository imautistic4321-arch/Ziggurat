// render.cl - the scene: ground, then everything standing on it in order of where its
// feet are (so you walk behind trees), roofs over the buildings you are not in, light,
// and the things that glow

void UpdateCam(float cxw, float cyw) {
    camX = (int)cxw - VW / 2;
    camY = (int)cyw - VH / 2 - 8;
    if (shakeT > 0) { camX = camX + RandInt(-3, 3); camY = camY + RandInt(-3, 3); }
    if (camX < 0) camX = 0;
    if (camY < 0) camY = 0;
    if (camX > WPX - VW) camX = WPX - VW;
    if (camY > WPX - VH) camY = WPX - VH;
}

void AddDraw(int k, int i, int y) {
    if (nd >= MAXD) return;
    int j = nd;
    while (j > 0 && dy_[j - 1] > y) {
        dk[j] = dk[j - 1]; di[j] = di[j - 1]; dy_[j] = dy_[j - 1];
        j--;
    }
    dk[j] = k; di[j] = i; dy_[j] = y;
    nd++;
}

int WailVisible(int i) { return InBeam(mX[i], mY[i] - 8) || Dist(px, py, mX[i], mY[i]) < 26 || Repelled(mX[i], mY[i]); }

void DrawStanding(int titleMode) {
    nd = 0;
    int tx0 = camX >> 4;
    int ty0 = camY >> 4;
    for (int ty = ty0; ty <= ty0 + 17 && ty < MH; ty++)
        for (int tx = tx0; tx <= tx0 + 20 && tx < MW; tx++) {
            int t = map[ty * MW + tx];
            if (t == T_TREE || t == T_BUSH || t == T_PICKED || t == T_GRAVE || t == T_TOWER) AddDraw(4, ty * MW + tx, ty * 16 + 15);
        }
    for (int i = 0; i < ni; i++) if (OnScreen(iX[i], iY[i], 16)) AddDraw(0, i, iY[i]);
    for (int i = 0; i < nf; i++) if (OnScreen(fX[i], fY[i], 16)) AddDraw(1, i, (int)fY[i]);
    for (int i = 0; i < nq; i++) if (qLife[i] > 0 && OnScreen(qX[i], qY[i], 16)) AddDraw(5, i, (int)qY[i]);
    for (int i = 0; i < nm; i++) if (OnScreen(mX[i], mY[i], 24)) AddDraw(2, i, (int)mY[i]);
    if (!titleMode) AddDraw(3, 0, (int)py);
    for (int n = 0; n < nd; n++) {
        int i = di[n];
        int k = dk[n];
        if (k == 4) {
            int tx = i % MW;
            int ty = i / MW;
            int sx = tx * 16 - camX;
            int sy = ty * 16 - camY;
            int t = map[i];
            if (t == T_TREE) DrawSpr(TreeTile(tvar[i]), sx, sy - 6, (tx + ty) & 1, 0);
            else if (t == T_BUSH) DrawSpr(A_BUSH, sx, sy - 3, 0, 0);
            else if (t == T_PICKED) DrawSpr(A_SPROUT, sx, sy - 2, 0, 0);
            else if (t == T_GRAVE) DrawSpr(A_GRAVE, sx, sy - 4, 0, 0);
            else {
                DrawSpr(A_TOWER2, sx, sy, 0, 0);
                DrawSpr(A_TOWER1, sx, sy - 16, 0, 0);
                DrawSpr(A_TOWER0, sx, sy - 32, 0, 0);
            }
        } else if (k == 0) {
            int t = iK[i] == I_PART ? partTile[iN[i]] : itemTile[iK[i]];
            int bob = ((frameN / 20 + i) & 1);
            DrawSpr(t, iX[i] - 8 - camX, iY[i] - 15 - camY - bob, 0, 0);
        } else if (k == 1) {
            DrawSpr(A_CAMPFIRE, (int)fX[i] - 8 - camX, (int)fY[i] - 13 - camY, 0, 0);
        } else if (k == 5) {
            DrawSpr(A_FLARE, (int)qX[i] - 8 - camX, (int)qY[i] - 8 - camY, 0, 0);
        } else if (k == 2) {
            int flip = Cos(mAng[i]) < 0;
            int bob = ((frameN / 10 + i) & 1);
            int sx = (int)mX[i] - 8 - camX;
            int sy = (int)mY[i] - 15 - camY - bob;
            if (mK[i] == K_SHADE) DrawSpr(A_SHADE, sx, sy, flip, mFl[i] > 0 ? 1 : 3);
            else if (mK[i] == K_CRAWL) DrawSpr(A_SPIDER, sx, sy + 2, flip, mFl[i] > 0 ? 1 : 0);
            else if (WailVisible(i)) DrawSpr(A_GHOST, sx, sy - 2 - ((frameN / 6) & 1), flip, 2);
        } else {
            int flip = Cos(face) < 0;
            int bob = moving ? ((frameN / 8) & 1) : 0;
            int sx = (int)px - 8 - camX;
            int sy = (int)py - 15 - camY - bob;
            DrawSpr(A_PLAYER, sx, sy, flip, hurtT > 6 ? 1 : 0);
            if (swingT > 0) {
                int ax = (int)(px + Cos(face) * (8 + (10 - swingT))) - 8 - camX;
                int ay = (int)(py - 9 + Sin(face) * 8) - 8 - camY;
                DrawSpr(A_AXE, ax, ay, flip, 0);
            }
        }
    }
}

void DrawRoofs(int titleMode) {
    int home = titleMode ? 0 : PlayerHome();
    for (int b = 0; b < nb; b++) {
        if (home == b + 1) continue;
        int stone = bStone[b];
        for (int y = bY[b]; y < bY[b] + bH[b] - 1; y++) {
            int last = y == bY[b] + bH[b] - 2;
            for (int x = bX[b]; x < bX[b] + bW[b]; x++) {
                int col = x == bX[b] ? 0 : x == bX[b] + bW[b] - 1 ? 2 : 1;
                int t;
                if (stone) t = last ? A_ROOFG_BL + col : A_ROOFG_L + col;
                else t = last ? A_ROOFR_BL + col : A_ROOFR_L + col;
                int sx = x * 16 - camX;
                int sy = y * 16 - camY - 4;
                if (sx > -16 && sx < VW && sy > -20 && sy < VH) DrawSpr(t, sx, sy, 0, 0);
            }
        }
    }
}

void Glow(int titleMode) {
    int amb = Ambient();
    for (int i = 0; i < np; i++) EPix((int)pX[i] - camX, (int)pY[i] - camY, pCol[i]);
    for (int i = 0; i < nf; i++) {
        if (fLife[i] <= 0) continue;
        int fx = (int)fX[i] - camX;
        int fy = (int)fY[i] - camY - 7;
        int h = fLife[i] < 900 ? 2 + fLife[i] / 300 : 6;
        for (int k = 0; k < 9; k++) {
            int yy = RandInt(0, h);
            int w = (h - yy) / 2 + 1;
            EPix(fx + RandInt(-w, w), fy - yy, yy > h / 2 ? E_FIRE : (RandInt(0, 2) ? E_ORANGE : E_EMBER));
        }
    }
    for (int i = 0; i < nq; i++) if (qLife[i] > 0) { EPix((int)qX[i] - camX + 3, (int)qY[i] - camY - 6, E_SPARK); EPix((int)qX[i] - camX + 4, (int)qY[i] - camY - 7, E_REDEYE); }
    if (amb < 170) {
        for (int i = 0; i < nm; i++) {
            if (mK[i] == K_WAIL) continue;
            int flip = Cos(mAng[i]) < 0;
            int ex = (int)mX[i] - camX + (flip ? -1 : 0);
            int ey = (int)mY[i] - camY - (mK[i] == K_SHADE ? 10 : 6) - ((frameN / 10 + i) & 1);
            int c = mK[i] == K_CRAWL ? E_YELEYE : (mSt[i] == 3 ? E_REDEYE : E_EYE);
            EPix(ex - 2, ey, c);
            EPix(ex + 1, ey, c);
        }
        if (!titleMode)
            for (int k = 0; k < 4; k++) if (halT[k] > 0 && (halT[k] / 6) % 5 != 0) { EPix(halX[k], halY[k], E_EYE); EPix(halX[k] + 3, halY[k], E_EYE); }
    }
    if (radioFixed && (frameN / 30) % 2 == 0) { EPix(towerX - camX - 1, towerY - 59 - camY, E_TOWER); EPix(towerX - camX, towerY - 59 - camY, E_TOWER); }
    if (titleMode) return;
    if (lanternOn) {
        int hx = (int)HandX() - camX;
        int hy = (int)HandY() - camY;
        EPix(hx, hy, (frameN / 4) % 2 ? E_LAMP : E_FIRE);
        EPix(hx, hy - 1, E_SPARK);
    }
    if (swingT > 0) {
        float a0 = face - 0.9 + (10 - swingT) * 0.18;
        for (int k = 0; k < 3; k++) EPix((int)(px + Cos(a0 + k * 0.1) * 14) - camX, (int)(py - 7 + Sin(a0 + k * 0.1) * 12) - camY, E_SPARK);
    }
    if (focus && frameN % 2 == 0) {
        for (int k = 0; k < 7; k++) {
            float d = RandInt(20, 190);
            float a = face + RandInt(-20, 20) / 100.0;
            EPix((int)(HandX() + Cos(a) * d) - camX, (int)(HandY() + Sin(a) * d) - camY, E_BEAM);
        }
    }
    if (mind < 55) {
        int n = (int)((55 - mind) * 3);
        for (int k = 0; k < n; k++) EPix(RandInt(0, VW - 1), RandInt(0, VH - 1), RandInt(0, 1) ? E_STATIC1 : E_STATIC2);
    }
}

void RenderWorld(int titleMode) {
    DrawGround();
    DrawStanding(titleMode);
    DrawRoofs(titleMode);
    Lighting(titleMode);
    Composite();
    Glow(titleMode);
}
