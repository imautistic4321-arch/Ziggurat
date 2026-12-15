// actors.cl - you, the things in the dark, what you carry, and the passing of the night

void StartGame() {
    NewWorld();
    while (nb < 3) NewWorld();
    px = startTX * 16 + 8;
    py = startTY * 16 + 24;
    face = 0;
    hp = 100; sta = 100; food = 70; warm = 80; mind = 90; fuel = 70;
    lanternOn = 1; focus = 0; swingT = 0; swingCd = 0; hurtT = 0; shakeT = 0;
    invWood = 1; invCloth = 1; invFuel = 0; invFood = 0; invBand = 0; invFlare = 1;
    parts = 0; notesFound = 0; noteOpen = -1; repairT = 0; radioFixed = 0;
    gmin = 990; dayN = 1; kills = 0; itemsGot = 0; playFrames = 0; spawnT = 0;
    wasNight = 0;
    for (int k = 0; k < 4; k++) { msgs[k * 64] = 0; msgT[k] = 0; halT[k] = 0; }
    state = 1;
    overlay = 0;
    Msg("You wake by a dying fire. Night is coming.");
    Msg("Find the radio parts. Fix the tower.");
    Play("T70 O3 L4 E C <A2 R4 >E- C <A-2");
}

void Hurt(float dmg) {
    hp = hp - dmg;
    hurtT = 12;
    shakeT = 12;
    SFX(70, 140);
    Burst(px, py - 8, 12, E_BLOOD, 1.5);
}

void KillMonster(int i) {
    mHP[i] = 0;
    kills++;
    Burst(mX[i], mY[i] - 8, 28, mK[i] == K_CRAWL ? E_BLOOD : E_SMOKE, 2.0);
    SFX(mK[i] == K_SHADE ? 1800 : 110, 160);
}

void HurtMonster(int i, float dmg) {
    mHP[i] = mHP[i] - dmg;
    mFl[i] = 6;
    Burst(mX[i], mY[i] - 8, 5, mK[i] == K_CRAWL ? E_BLOOD : E_SMOKE, 1.2);
    if (mHP[i] <= 0) KillMonster(i);
}

int InBeam(float x, float y) {
    if (!focus) return 0;
    float hx = HandX();
    float hy = HandY();
    float dx = x - hx;
    float dy = y - hy;
    float d = Sqrt(dx * dx + dy * dy);
    if (d > 200) return 0;
    if (AngDiff(Atan2(dy, dx), face) > 0.30) return 0;
    return LOS(hx, hy, x, y);
}

int Repelled(float x, float y) {
    for (int i = 0; i < nq; i++) if (qLife[i] > 0 && Dist(x, y, qX[i], qY[i]) < 74) return 1;
    for (int i = 0; i < nf; i++) if (fLife[i] > 0 && Dist(x, y, fX[i], fY[i]) < 58) return 1;
    return 0;
}

void Flow() {
    fid++;
    int head = 0;
    int tail = 0;
    int c = ((int)py >> 4) * MW + ((int)px >> 4);
    fstamp[c] = fid;
    fdist[c] = 0;
    fq[tail] = c;
    tail++;
    while (head < tail) {
        int cur = fq[head];
        head++;
        int dd = fdist[cur];
        if (dd >= 44) continue;
        int cx = cur % MW;
        int cy = cur / MW;
        for (int k = 0; k < 4; k++) {
            int nx = cx + ndx[k];
            int ny = cy + ndy[k];
            if (nx < 0 || ny < 0 || nx >= MW || ny >= MH) continue;
            int nc = ny * MW + nx;
            if (fstamp[nc] == fid) continue;
            int t = map[nc];
            if (t == T_WALL || t == T_WALL2 || t == T_WATER || t == T_TOWER) continue;
            fstamp[nc] = fid;
            fdist[nc] = dd + 1;
            fq[tail] = nc;
            tail++;
        }
    }
}

void FlowDir(float x, float y, float dx, float dy) {
    int tx = (int)x >> 4;
    int ty = (int)(y - 2) >> 4;
    int here = ty * MW + tx;
    int best = 99999;
    int bx = 0;
    int by = 0;
    if (fstamp[here] == fid && fdist[here] <= 1) { fdx = dx; fdy = dy; return; }
    for (int k = 0; k < 8; k++) {
        int nx = tx + ndx[k];
        int ny = ty + ndy[k];
        if (nx < 0 || ny < 0 || nx >= MW || ny >= MH) continue;
        int c = ny * MW + nx;
        if (fstamp[c] != fid) continue;
        int t1 = map[ty * MW + nx];
        int t2 = map[ny * MW + tx];
        if (k >= 4 && (t1 == T_WALL || t1 == T_WALL2 || t2 == T_WALL || t2 == T_WALL2)) continue;
        if (fdist[c] < best) { best = fdist[c]; bx = nx; by = ny; }
    }
    if (best == 99999) { fdx = dx; fdy = dy; return; }
    fdx = bx * 16 + 8 - x;
    fdy = by * 16 + 10 - y;
}

void MoveMonster(int i, float tx, float ty, float sp, int ghost) {
    float d = Sqrt(tx * tx + ty * ty);
    if (d < 0.01) return;
    float vx = tx / d * sp;
    float vy = ty / d * sp;
    TryMove(mX[i], mY[i], vx, vy, 3, ghost);
    mX[i] = rx;
    mY[i] = ry;
    mAng[i] = Atan2(vy, vx);
}

void ShadeAI(int i, float d, float dx, float dy, int amb) {
    if (amb > 150) {                                   // daylight burns them away
        mHP[i] = mHP[i] - 0.5;
        if (frameN % 4 == 0) Spark(mX[i] + RandInt(-4, 4), mY[i] - RandInt(4, 16), 0, -0.6, 30, E_SMOKE);
        if (mHP[i] <= 0) mHP[i] = 0;
        return;
    }
    if (InBeam(mX[i], mY[i] - 10)) {
        HurtMonster(i, 1.3);
        mSt[i] = 4;
        mTimer[i] = 80;
        if (frameN % 9 == 0) SFX(1400 + RandInt(0, 700), 50);
        if (frameN % 3 == 0) Spark(mX[i], mY[i] - 10, RandInt(-10, 10) / 10.0, -1, 20, E_FIRE);
        if (mHP[i] <= 0) return;
    }
    if (mSt[i] != 4 && Repelled(mX[i], mY[i])) { mSt[i] = 4; mTimer[i] = 40; }
    float lr = LanternR();
    float tx = 0;
    float ty = 0;
    float sp = 0;
    int st = mSt[i];
    if (st == 4) {
        mTimer[i]--;
        if (mTimer[i] <= 0) mSt[i] = 0;
        tx = -dx; ty = -dy; sp = 1.8;
    } else if (st == 3) {
        mTimer[i]--;
        if (mTimer[i] <= 0) mSt[i] = 1;
        tx = dx; ty = dy; sp = 2.4;
    } else {
        int aware = d < 70 || (lanternOn && d < 360) || d < noise;
        if (!aware) {
            mSt[i] = 0;
            if (mTimer[i] <= 0) { mTimer[i] = RandInt(60, 160); mAng[i] = RandInt(0, 359) * PI / 180; }
            mTimer[i]--;
            tx = Cos(mAng[i]); ty = Sin(mAng[i]); sp = 0.45;
        } else if (lanternOn && d < lr * 1.1 && d > 18) {
            // wait at the edge of the light, and come in when you look away
            mSt[i] = 2;
            float a = Atan2(-dy, -dx) + 0.22 * mSide[i];
            float r0 = lr * 0.86;
            tx = px + Cos(a) * r0 - mX[i];
            ty = py + Sin(a) * r0 - mY[i];
            sp = 0.8;
            if (AngDiff(face, Atan2(-dy, -dx)) > 1.9 && mCd[i] == 0 && RandInt(0, 50) == 0) {
                mSt[i] = 3;
                mTimer[i] = 45;
                SFX(2600, 25);
            }
            if (RandInt(0, 400) == 0) mSide[i] = -mSide[i];
        } else {
            mSt[i] = 1;
            FlowDir(mX[i], mY[i], dx, dy);
            tx = fdx; ty = fdy; sp = 1.2 + dayN * 0.06;
        }
    }
    MoveMonster(i, tx, ty, sp, 1);
    if (d < 13 && mCd[i] == 0 && mSt[i] != 4) {
        Hurt(10 + dayN * 2);
        mind = mind - 8;
        mCd[i] = 60;
        mSt[i] = 4;
        mTimer[i] = 50;
    }
}

void CrawlAI(int i, float d, float dx, float dy) {
    float tx;
    float ty;
    float sp;
    if (d < 230) {
        FlowDir(mX[i], mY[i], dx, dy);
        tx = fdx; ty = fdy;
        sp = IsNight() ? 0.75 : 0.55;
    } else {
        if (mTimer[i] <= 0) { mTimer[i] = RandInt(80, 200); mAng[i] = RandInt(0, 359) * PI / 180; }
        mTimer[i]--;
        tx = Cos(mAng[i]); ty = Sin(mAng[i]); sp = 0.3;
    }
    MoveMonster(i, tx, ty, sp, 0);
    if (d < 14 && mCd[i] == 0) {
        Hurt(16);
        mCd[i] = 75;
    }
}

void WailAI(int i, float d, float dx, float dy) {
    MoveMonster(i, dx, dy, 0.42, 2);
    if (d < 110) {
        mind = mind - 0.22;
        if (frameN % 25 == 0) SFX(1900 + RandInt(0, 900), 30);
    }
    if (InBeam(mX[i], mY[i] - 8)) {
        mHP[i] = mHP[i] - 1.6;
        if (frameN % 6 == 0) SFX(2200 + RandInt(0, 800), 40);
        if (mHP[i] <= 0) KillMonster(i);
    }
    if (mind > 60) mHP[i] = mHP[i] - 0.4;
}

void UpdateMonsters() {
    int amb = Ambient();
    nearShade = 9999;
    for (int i = 0; i < nm; i++) {
        if (mHP[i] <= 0) continue;
        float dx = px - mX[i];
        float dy = py - mY[i];
        float d = Sqrt(dx * dx + dy * dy);
        if (mFl[i] > 0) mFl[i]--;
        if (mCd[i] > 0) mCd[i]--;
        if (mK[i] == K_SHADE) ShadeAI(i, d, dx, dy, amb);
        else if (mK[i] == K_CRAWL) CrawlAI(i, d, dx, dy);
        else WailAI(i, d, dx, dy);
        if (mK[i] != K_WAIL && d < nearShade) nearShade = d;
    }
    int k = 0;
    for (int i = 0; i < nm; i++) {
        if (mHP[i] <= 0) continue;
        mX[k] = mX[i]; mY[k] = mY[i]; mK[k] = mK[i]; mHP[k] = mHP[i]; mAng[k] = mAng[i];
        mSt[k] = mSt[i]; mTimer[k] = mTimer[i]; mCd[k] = mCd[i]; mFl[k] = mFl[i]; mSide[k] = mSide[i];
        k++;
    }
    nm = k;
}

int CountKind(int kind) {
    int c = 0;
    for (int i = 0; i < nm; i++) if (mK[i] == kind) c++;
    return c;
}

void SpawnNear(int kind, float dmin, float dmax) {
    for (int tries = 0; tries < 40; tries++) {
        int a = RandInt(0, 359);
        float r = RandInt((int)dmin, (int)dmax);
        float x = px + cosT[a] * r;
        float y = py + sinT[a] * r;
        if (x < 40 || y < 40 || x > WPX - 40 || y > WPX - 40) continue;
        int t = TileAt(x, y);
        if (kind != K_WAIL && (sol[t] || bid[((int)y >> 4) * MW + ((int)x >> 4)])) continue;
        if (kind != K_WAIL && Repelled(x, y)) continue;
        AddMonster(kind, x, y);
        return;
    }
}

void Swing() {
    swingT = 10;
    swingCd = 26;
    sta = sta - 12;
    SFX(250, 25);
    float hx = px + Cos(face) * 13;
    float hy = py - 7 + Sin(face) * 11;
    int hit = 0;
    for (int i = 0; i < nm; i++) {
        if (mK[i] == K_WAIL || mHP[i] <= 0) continue;
        if (Dist(hx, hy, mX[i], mY[i] - 7) < 17) {
            HurtMonster(i, 34);
            TryMove(mX[i], mY[i], Cos(face) * 10, Sin(face) * 10, 3, mK[i] == K_SHADE);
            mX[i] = rx;
            mY[i] = ry;
            if (mK[i] == K_SHADE) { mSt[i] = 4; mTimer[i] = 30; }
            hit = 1;
        }
    }
    if (hit) { SFX(110, 60); return; }
    if (TileAt(hx, hy) == T_TREE) {
        Burst(hx, hy, 4, E_SMOKE, 0.8);
        if (RandInt(0, 99) < 40) { invWood++; itemsGot++; Msg("You chop off some wood."); SFX(150, 50); }
        else SFX(120, 20);
    }
}

void ThrowFlare() {
    if (invFlare <= 0) { Msg("No flares. Craft them with C."); return; }
    if (nq >= MAXQ) return;
    invFlare--;
    float mx = MouseX() / 2 + camX;
    float my = MouseY() / 2 + camY;
    float dx = mx - px;
    float dy = my - (py - 8);
    float d = Sqrt(dx * dx + dy * dy);
    if (d < 1) d = 1;
    float sp = d / 11;
    if (sp > 6) sp = 6;
    qX[nq] = px; qY[nq] = py - 8; qVX[nq] = dx / d * sp; qVY[nq] = dy / d * sp; qLife[nq] = 1500;
    nq++;
    SFX(700, 60);
    Msg("You throw a flare.");
}

void PickUp(int i) {
    int k = iK[i];
    itemsGot++;
    SFX(900, 40);
    Burst(iX[i], iY[i] - 6, 6, E_SPARK, 0.8);
    if (k == I_WOOD) { invWood++; Msg("Picked up wood."); }
    else if (k == I_CLOTH) { invCloth++; Msg("Picked up cloth."); }
    else if (k == I_FUEL) { invFuel++; Msg("Picked up a fuel barrel. R refuels the lantern."); }
    else if (k == I_FOOD) { invFood++; Msg("Picked up mushrooms. H to eat."); }
    else if (k == I_BAND) { invBand++; Msg("Picked up a salve. B to use it."); }
    else if (k == I_FLARE) { invFlare++; Msg("Picked up a flare. F throws it."); }
    else if (k == I_PART) {
        parts = parts | (1 << iN[i]);
        u8 b[64];
        StrPrint(b, "You found the %s!", partNames[iN[i]]);
        Msg(b);
        Play("T160 O5 C8 E8 G8 >C4");
    } else if (k == I_NOTE) {
        noteOpen = iN[i];
        notesFound++;
        overlay = 2;
        SFX(600, 30);
    }
    ni--;
    iX[i] = iX[ni]; iY[i] = iY[ni]; iK[i] = iK[ni]; iN[i] = iN[ni];
}

int NearItem() {
    int best = -1;
    float bd = 18;
    for (int i = 0; i < ni; i++) {
        float d = Dist(px, py - 4, iX[i], iY[i] - 4);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

int NearFire() {
    for (int i = 0; i < nf; i++) if (fLife[i] > 0 && Dist(px, py, fX[i], fY[i]) < 26) return i;
    return -1;
}

float FrontX() { return px + Cos(face) * 12; }
float FrontY() { return py - 6 + Sin(face) * 12; }

void Interact() {
    int it = NearItem();
    if (it >= 0) { PickUp(it); return; }
    int fi = NearFire();
    if (fi >= 0) {
        if (invWood > 0) { invWood--; fLife[fi] = fLife[fi] + 2400; Msg("You feed the fire."); SFX(200, 40); Burst(fX[fi], fY[fi] - 6, 10, E_FIRE, 1.2); }
        else Msg("You need wood to keep the fire going.");
        return;
    }
    if (Dist(px, py, towerX, towerY) < 40) {
        if (radioFixed) Msg("The radio hums. Rescue comes at dawn.");
        else if (parts == 7) { repairT = 1; Msg("You start fixing the radio... stay close."); }
        else Msg("The radio needs an antenna, a power cell and a valve.");
        return;
    }
    if (TileAt(FrontX(), FrontY()) == T_BUSH) {
        map[((int)FrontY() >> 4) * MW + ((int)FrontX() >> 4)] = T_PICKED;
        invFood++;
        Msg("You pick a handful of berries.");
        SFX(800, 30);
        return;
    }
}

void Craft(int r) {
    if (r == 1) {
        if (invWood < 3) { Msg("A campfire needs 3 wood."); return; }
        if (nf >= MAXF) return;
        invWood = invWood - 3;
        AddFire(px + Cos(face) * 16, py + Sin(face) * 12, 4200);
        Msg("You build a campfire.");
        SFX(180, 80);
        overlay = 0;
    } else if (r == 2) {
        if (invCloth < 2) { Msg("A salve needs 2 cloth."); return; }
        invCloth = invCloth - 2;
        invBand++;
        Msg("You make a salve.");
        overlay = 0;
    } else if (r == 3) {
        if (invCloth < 1 || invFuel < 1) { Msg("Flares need 1 cloth and 1 fuel barrel."); return; }
        invCloth--;
        invFuel--;
        invFlare = invFlare + 2;
        Msg("You make two flares.");
        overlay = 0;
    }
}

void Die() {
    state = 2;
    overlay = 0;
    Silence();
    Play("T50 O2 L2 C <B- A- G1");
}

void Rescue() {
    state = 3;
    overlay = 0;
    Play("T120 O4 L8 C E G >C4 <G E G >C E G2");
}

void UpdatePlayer() {
    float dx = 0;
    float dy = 0;
    if (KeyDown('w') || KeyDown(KEY_UP)) dy = dy - 1;
    if (KeyDown('s') || KeyDown(KEY_DOWN)) dy = dy + 1;
    if (KeyDown('a') || KeyDown(KEY_LEFT)) dx = dx - 1;
    if (KeyDown('d') || KeyDown(KEY_RIGHT)) dx = dx + 1;
    moving = dx != 0 || dy != 0;
    if (dx != 0 && dy != 0) { dx = dx * 0.7071; dy = dy * 0.7071; }
    int sprint = KeyDown(KEY_SHIFT) && sta > 5 && moving;
    float sp = sprint ? 1.75 : 1.0;
    if (food <= 0) sp = sp * 0.8;
    TryMove(px, py, dx * sp, dy * sp, 4, 0);
    if (repairT > 0 && Dist(rx, ry, towerX, towerY) > 44) { repairT = 0; Msg("You stopped fixing the radio."); }
    px = rx;
    py = ry;
    noise = 0;
    if (sprint) { sta = sta - 0.55; noise = 170; }
    else if (sta < 100) sta = sta + 0.28;
    if (moving) {
        stepT++;
        if (stepT >= (sprint ? 12 : 19)) { stepT = 0; SFX(55 + RandInt(0, 20), 9); }
    }
    float mx = MouseX() / 2 + camX;
    float my = MouseY() / 2 + camY;
    face = Atan2(my - (py - 8), mx - px);
    int b = MouseBtn();
    focus = (b & 2) && lanternOn && fuel > 0;
    if ((b & 1) && swingCd == 0 && sta >= 12 && overlay == 0) Swing();
    if (swingCd > 0) swingCd--;
    if (swingT > 0) swingT--;
    if (lanternOn) {
        fuel = fuel - (focus ? 0.075 : 0.011);
        if (fuel <= 0) { fuel = 0; lanternOn = 0; Msg("Your lantern sputters out."); SFX(90, 250); }
    }
    if (hurtT > 0) hurtT--;
    if (shakeT > 0) shakeT--;
    if (repairT > 0) {
        repairT++;
        if (frameN % 20 == 0) { SFX(400 + RandInt(0, 400), 20); Spark(towerX + RandInt(-4, 4), towerY - 20, 0, -0.5, 15, E_SPARK); }
        if (repairT > 300) {
            repairT = 0;
            radioFixed = 1;
            Msg("The radio crackles: 'We hear you. Hold on till dawn.'");
            Play("T140 O4 L8 G >C E G4");
        }
    }
    int ptx = (int)px >> 4;
    int pty = (int)py >> 4;
    int r = lanternOn ? 7 : 4;
    if (Ambient() > 150) r = 9;
    for (int y = pty - r; y <= pty + r; y++)
        for (int x = ptx - r; x <= ptx + r; x++)
            if (x >= 0 && y >= 0 && x < MW && y < MH && (x - ptx) * (x - ptx) + (y - pty) * (y - pty) <= r * r) seen[y * MW + x] = 1;
}

void UpdateThings() {
    for (int i = 0; i < nf; i++) {
        if (fLife[i] <= 0) continue;
        fLife[i]--;
        if (frameN % 3 == 0) Spark(fX[i] + RandInt(-4, 4), fY[i] - 8, RandInt(-3, 3) / 10.0, -0.7 - RandInt(0, 6) / 10.0, RandInt(12, 26), RandInt(0, 2) ? E_ORANGE : E_FIRE);
        if (frameN % 11 == 0) Spark(fX[i] + RandInt(-3, 3), fY[i] - 14, RandInt(-2, 2) / 10.0, -0.4, RandInt(30, 60), E_SMOKE);
        if (fLife[i] == 0) Msg("A fire burns out.");
    }
    for (int i = 0; i < nq; i++) {
        if (qLife[i] <= 0) continue;
        qLife[i]--;
        TryMove(qX[i], qY[i], qVX[i], qVY[i], 1, 0);
        if (rx == qX[i]) qVX[i] = -qVX[i] * 0.5;
        if (ry == qY[i]) qVY[i] = -qVY[i] * 0.5;
        qX[i] = rx;
        qY[i] = ry;
        qVX[i] = qVX[i] * 0.9;
        qVY[i] = qVY[i] * 0.9;
        if (frameN % 2 == 0) Spark(qX[i], qY[i], RandInt(-6, 6) / 10.0, -RandInt(2, 12) / 10.0, RandInt(10, 22), RandInt(0, 3) ? E_REDEYE : E_FIRE);
    }
    int k = 0;
    for (int i = 0; i < np; i++) {
        pLife[i]--;
        if (pLife[i] <= 0) continue;
        pX[k] = pX[i] + pVX[i];
        pY[k] = pY[i] + pVY[i];
        pVX[k] = pVX[i] * 0.95;
        pVY[k] = pVY[i] * 0.95;
        pLife[k] = pLife[i];
        pCol[k] = pCol[i];
        k++;
    }
    np = k;
}

void Needs() {
    int amb = Ambient();
    food = food - 0.0029;
    int indoor = PlayerHome() != 0;
    int fireNear = 0;
    for (int i = 0; i < nf; i++) if (fLife[i] > 0 && Dist(px, py, fX[i], fY[i]) < 64) fireNear = 1;
    if (IsNight() && !indoor && !fireNear) warm = warm - 0.017;
    else warm = warm + 0.07;
    int cx = ((int)px - camX) >> 2;
    int cy = ((int)py - 8 - camY) >> 2;
    int here = 0;
    if (cx >= 0 && cy >= 0 && cx < LGW && cy < LGH) here = lraw[cy * LGW + cx];
    if (amb < 150) {
        if (here < 60) mind = mind - 0.022;
        else if (here > 150) mind = mind + 0.02;
    } else mind = mind + 0.03;
    if (nearShade < 120) mind = mind - 0.03;
    if (food < 0) food = 0;
    if (warm > 100) warm = 100;
    if (warm < 0) warm = 0;
    if (mind > 100) mind = 100;
    if (mind < 0) mind = 0;
    if (food <= 0) hp = hp - 0.012;
    if (warm <= 0) hp = hp - 0.02;
    if (mind <= 0) hp = hp - 0.02;
    if (food > 60 && warm > 50 && hp < 100) hp = hp + 0.008;
    if (hp > 100) hp = 100;
    if (hp <= 0) { hp = 0; Die(); }
}

void Update() {
    frameN++;
    playFrames++;
    float before = gmin;
    gmin = gmin + 0.06;
    if (gmin >= 1440) gmin = gmin - 1440;
    if (before < 360 && gmin >= 360) {
        dayN++;
        if (radioFixed) { Rescue(); return; }
        u8 b[64];
        StrPrint(b, "Day %d. The Hollow sleeps. For now.", dayN);
        Msg(b);
    }
    int night = IsNight();
    if (night && !wasNight) {
        Msg("Night falls. They are coming.");
        Play("T60 O2 L4 C E- G F# R4 C2");
    }
    if (!night && wasNight) Msg("Dawn. The Hollow withdraws.");
    wasNight = night;
    UpdatePlayer();
    if (frameN % 20 == 0) Flow();
    UpdateMonsters();
    UpdateThings();
    Needs();
    if (night) {
        spawnT++;
        int cap = 2 + dayN * 2;
        if (cap > 12) cap = 12;
        if (spawnT > 280 && CountKind(K_SHADE) < cap) { spawnT = 0; SpawnNear(K_SHADE, 210, 300); }
    }
    if (mind < 35 && CountKind(K_WAIL) == 0 && RandInt(0, 500) == 0) {
        SpawnNear(K_WAIL, 90, 140);
        Msg("Something pale is following you.");
    }
    if (nearShade < 150 && frameN % (20 + (int)(nearShade / 4)) == 0) SFX(48, 70);
    if (mind < 40 && RandInt(0, 60) == 0) {
        for (int k = 0; k < 4; k++)
            if (halT[k] <= 0) { halX[k] = RandInt(20, VW - 20); halY[k] = RandInt(20, VH - 60); halT[k] = RandInt(30, 90); break; }
    }
    for (int k = 0; k < 4; k++) if (halT[k] > 0) halT[k]--;
    for (int k = 0; k < 4; k++) if (msgT[k] > 0) msgT[k]--;
    prompt[0] = 0;
    int it = NearItem();
    if (it >= 0) StrPrint(prompt, "E  take %s", itemNames[iK[it]]);
    else if (NearFire() >= 0) StrCpy(prompt, "E  feed the fire (1 wood)");
    else if (Dist(px, py, towerX, towerY) < 40 && !radioFixed) StrCpy(prompt, parts == 7 ? "E  fix the radio" : "E  look at the radio");
    else if (TileAt(FrontX(), FrontY()) == T_BUSH) StrCpy(prompt, "E  pick berries");
}
