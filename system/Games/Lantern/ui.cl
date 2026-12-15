// ui.cl - the HUD, menus and screens, all in the same pixel size as the world
// (view pixels are 2x2 screen pixels; text is drawn after the picture goes up)

void T2(int x, int y, u8 *s, int c, int sc) { Text(x * 2, y * 2, s, c, sc); }

void TS(int x, int y, u8 *s, int c, int sc) {
    Text(x * 2 + sc, y * 2 + sc, s, E_SHADOW, sc);
    Text(x * 2, y * 2, s, c, sc);
}

int TW(u8 *s, int sc) { return TextW(s, sc) / 2; }

void Panel(int x, int y, int w, int h) {
    UIRect(x + 2, y + 2, w, h, E_SHADOW);
    UIBox(x, y, w, h, Lit(cDark, 2), Full(cOutline));
    UIRect(x + 1, y + 1, w - 2, 1, Lit(cWood, 4));
}

void StatBar(int x, int y, int icon, float v, int col) {
    UISpr(icon, x, y, 6, 1);
    UIRect(x + 17, y + 5, 30, 7, Full(cOutline));
    UIRect(x + 18, y + 6, 28, 5, Lit(cDark, 1));
    int w = (int)(v * 28 / 100);
    if (w < 0) w = 0;
    if (w > 28) w = 28;
    UIRect(x + 18, y + 6, w, 5, col);
    if (w > 1) UIRect(x + 18, y + 6, w, 1, Full(cWhite));
}

void Slot(int x, int y, int icon, int count, int sel) {
    UIBox(x, y, 22, 22, Lit(cDark, sel ? 4 : 2), sel ? Full(cYellow) : Full(cOutline));
    UISpr(icon, x + 3, y + 3, count > 0 ? 6 : 1, 1);
}

// darken what is already drawn (a see-through strip behind text)
void UIShade(int x, int y, int w, int h) {
    for (int j = y; j < y + h; j++) {
        if (j < 0 || j >= VH) continue;
        for (int i = x; i < x + w; i++) {
            if (i < 0 || i >= VW) continue;
            u8 *q = scr + j * 1280 + i * 2;
            int p = q[0];
            if (p < 16 || p >= 16 + NPAL * 7) continue;
            int l = (p - 16) % 7;
            p = p - l + l / 3;
            q[0] = p; q[1] = p; q[640] = p; q[641] = p;
        }
    }
}

void ObjectiveText(u8 *b) {
    if (!radioFixed) {
        int c = (parts & 1) + ((parts >> 1) & 1) + ((parts >> 2) & 1);
        StrPrint(b, "Find the radio parts (%d/3) and fix the tower", c);
    } else StrCpy(b, "The radio works. Survive until dawn.");
}

int counts[6];
u8 *slotKey[6] = { "", "", "R", "H", "B", "F" };
int slotIcon[6] = { A_LOG, A_SACK, A_BARREL, A_SHROOMS, A_SALVE, A_TORCH };

// parts drawn onto the screen buffer (before it goes up)
void HudPicture() {
    u8 ob[96];
    ObjectiveText(ob);
    UIShade(1, 2, TW(ob, 1) + 6, 7);
    for (int k = 0; k < 4; k++)
        if (msgT[k] > 0 && msgs[k * 64]) UIShade(1, 11 + k * 6, TW(msgs + k * 64, 1) + 6, 6);
    Panel(3, 187, 102, 51);
    StatBar(6, 190, A_HEART, hp, Full(cRed));
    StatBar(6, 206, A_BOLT, sta, Full(cGreen));
    StatBar(6, 222, A_SHROOMS, food, Full(cWood));
    StatBar(55, 190, A_FLAME, warm, Full(cOrange));
    StatBar(55, 206, A_EYE, mind, Full(cCyan));
    StatBar(55, 222, A_LANTERN, fuel, lanternOn ? E_LAMP : Lit(cYellow, 3));
    counts[0] = invWood; counts[1] = invCloth; counts[2] = invFuel; counts[3] = invFood; counts[4] = invBand; counts[5] = invFlare;
    for (int k = 0; k < 6; k++) Slot(112 + k * 24, 214, slotIcon[k], counts[k], 0);
    Panel(244, 3, 73, 44);
    int night = IsNight();
    // the sun or the moon
    for (int j = -4; j <= 4; j++)
        for (int i = -4; i <= 4; i++)
            if (i * i + j * j <= 16) EPix(254 + i, 14 + j, night ? (i * i + (j + 1) * (j + 1) <= 9 && i > 0 ? Lit(cDark, 2) : E_PALE) : E_FIRE);
    for (int k = 0; k < 3; k++) {
        int got = parts & (1 << k);
        UIBox(249 + k * 22, 26, 20, 18, Lit(cDark, 1), got ? Full(cYellow) : Full(cOutline));
        UISpr(partTile[k], 251 + k * 22, 27, got ? 6 : 0, 1);
    }
    if (repairT > 0) {
        UIBox(110, 176, 100, 8, Lit(cDark, 1), Full(cOutline));
        UIRect(111, 177, repairT * 98 / 300, 6, Full(cGreen));
    }
}

void HudText() {
    u8 b[96];
    for (int k = 0; k < 6; k++) {
        StrPrint(b, "%d", counts[k]);
        Text((112 + k * 24 + 21) * 2 - TextW(b, 1), (214 + 21) * 2 - 8, b, counts[k] ? Full(cWhite) : Lit(cStone, 2), 1);
        if (slotKey[k][0]) Text((112 + k * 24 + 2) * 2, (214 + 2) * 2, slotKey[k], Full(cYellow), 1);
    }
    int h = (int)gmin / 60;
    int m = (int)gmin % 60;
    StrPrint(b, "%02d:%02d", h, m / 10 * 10);
    TS(264, 7, b, IsNight() ? E_REDEYE : Full(cWhite), 2);
    StrPrint(b, "DAY %d", dayN);
    TS(264, 17, b, Full(cStone), 1);
    ObjectiveText(b);
    TS(4, 4, b, Full(cWhite), 1);
    for (int k = 0; k < 4; k++) {
        if (msgT[k] <= 0 || !msgs[k * 64]) continue;
        int c = msgT[k] > 120 ? Full(cWhite) : msgT[k] > 40 ? Lit(cStone, 4) : Lit(cStone, 2);
        TS(4, 12 + k * 6, msgs + k * 64, c, 1);
    }
    if (prompt[0]) {
        int w = TextW(prompt, 1);
        Rect(320 - w / 2 - 8, 392, w + 16, 18, E_SHADOW);
        Box(320 - w / 2 - 8, 392, w + 16, 18, Full(cYellow));
        Text(320 - w / 2, 397, prompt, Full(cYellow), 1);
    }
    if (repairT > 0) TS(120, 168, "fixing the radio...", Full(cGreen), 1);
    if (showFps) {
        StrPrint(b, "%d fps", fps);
        TS(4, 180, b, Full(cGreen), 1);
    }
}

void DrawNotePicture() {
    Panel(40, 70, 240, 74);
    UISpr(A_NOTE, 46, 76, 6, 1);
}

void DrawNote() {
    int n = noteOpen;
    if (n < 0 || n > 6) return;
    TS(66, 80, notes[n * 5], Full(cYellow), 1);
    for (int k = 1; k < 5; k++) TS(50, 88 + k * 9, notes[n * 5 + k], Full(cStone), 1);
    TS(50, 134, "any key closes", Lit(cStone, 3), 1);
}

void CraftLine(int y, int key, int icon, u8 *name, u8 *cost, int ok) {
    UISpr(icon, 92, y, ok ? 6 : 1, 1);
}

void DrawCraftPicture() {
    Panel(80, 60, 160, 92);
    CraftLine(84, 1, A_CAMPFIRE, "", "", invWood >= 3);
    CraftLine(104, 2, A_SALVE, "", "", invCloth >= 2);
    CraftLine(124, 3, A_TORCH, "", "", invCloth >= 1 && invFuel >= 1);
}

void DrawCraftText() {
    TS(92, 66, "CRAFT", Full(cYellow), 2);
    TS(112, 87, "1  Campfire", invWood >= 3 ? Full(cWhite) : Lit(cStone, 2), 1);
    TS(112, 93, "   3 wood", Lit(cStone, 4), 1);
    TS(112, 107, "2  Salve", invCloth >= 2 ? Full(cWhite) : Lit(cStone, 2), 1);
    TS(112, 113, "   2 cloth", Lit(cStone, 4), 1);
    TS(112, 127, "3  Two flares", invCloth >= 1 && invFuel >= 1 ? Full(cWhite) : Lit(cStone, 2), 1);
    TS(112, 133, "   1 cloth, 1 fuel", Lit(cStone, 4), 1);
    TS(92, 143, "C or Esc closes", Lit(cStone, 3), 1);
}

void BuildMapImg() {
    int cg = Full(cGreen);
    int ct = Lit(FindPal(71, 159, 74), 3);
    int cp = Full(cWood);
    int cw = Full(cBlue);
    int cf = Full(cStone);
    int cx = Full(cOutline);
    for (int y = 0; y < 128; y++)
        for (int x = 0; x < 128; x++) {
            int c = E_SHADOW;
            if (seen[y * MW + x]) {
                int t = map[y * MW + x];
                c = cg;
                if (t == T_TREE) c = ct;
                else if (t == T_PATH) c = cp;
                else if (t == T_WATER) c = cw;
                else if (t == T_FLOOR || t == T_FLOOR2 || t == T_DOOR || t == T_DOOR2) c = cf;
                else if (t == T_WALL || t == T_WALL2) c = cx;
                else if (t == T_TOWER) c = E_TOWER;
            }
            int o = y * 2 * 256 + x * 2;
            mapImg[o] = c; mapImg[o + 1] = c; mapImg[o + 256] = c; mapImg[o + 257] = c;
        }
}

void DrawMapPicture() { Panel(88, 26, 144, 152); }

void DrawMapText() {
    Blit(192, 66, mapImg, 256, 256);
    int mx = 192 + (int)px / 8;
    int my = 66 + (int)py / 8;
    if ((frameN / 10) % 2 == 0) Rect(mx - 2, my - 2, 5, 5, Full(cYellow));
    TS(96, 30, "MAP", Full(cYellow), 1);
    TS(96, 166, "M closes. Only what you have seen.", Lit(cStone, 4), 1);
}

void DrawHelpPicture() { Panel(24, 30, 272, 174); }

void DrawHelpText() {
    TS(36, 36, "HOW TO SURVIVE", Full(cYellow), 2);
    for (int k = 0; k < 16; k++) TS(36, 54 + k * 9, helpLines[k], k == 15 ? Lit(cStone, 3) : Full(cStone), 1);
}

void DrawEndPicture() { Panel(60, 60, 200, 116); }

void DrawEndText() {
    u8 b[128];
    if (state == 2) TS(160 - TW("YOU DID NOT SEE THE DAWN", 2) / 2, 70, "YOU DID NOT SEE THE DAWN", E_REDEYE, 2);
    else {
        TS(160 - TW("RESCUED", 4) / 2, 68, "RESCUED", Full(cGreen), 4);
        TS(160 - TW("The helicopter's light finds you at the tower.", 1) / 2, 92, "The helicopter's light finds you at the tower.", Full(cStone), 1);
    }
    StrPrint(b, "days survived: %d", dayN);
    TS(76, 106, b, Full(cWhite), 1);
    StrPrint(b, "things killed: %d   things found: %d", kills, itemsGot);
    TS(76, 116, b, Full(cWhite), 1);
    StrPrint(b, "notes read: %d of 7   radio parts: %d of 3", notesFound, (parts & 1) + ((parts >> 1) & 1) + ((parts >> 2) & 1));
    TS(76, 126, b, Full(cWhite), 1);
    TS(76, 156, "ENTER  try again       ESC  title", Full(cYellow), 1);
}

void DrawTitlePicture() {
    UISpr(A_LANTERN, 144, 26, 6, 2);
    for (int k = 0; k < 6; k++) EPix(160 + RandInt(-3, 3), 40 + RandInt(-3, 3), RandInt(0, 1) ? E_FIRE : E_LAMP);
}

void DrawTitleText() {
    int t = frameN;
    u8 *title = "LANTERN";
    Text(320 - TextW(title, 6) / 2 + 6, 156, title, E_SHADOW, 6);
    Text(320 - TextW(title, 6) / 2, 150, title, (t / 7) % 11 == 0 ? E_ORANGE : E_FIRE, 6);
    TS(160 - TW("keep the light alive", 2) / 2, 106, "keep the light alive", Full(cStone), 2);
    if ((t / 30) % 2 == 0) TS(160 - TW("ENTER  begin", 2) / 2, 160, "ENTER  begin", Full(cWhite), 2);
    TS(160 - TW("H  how to survive      ESC  leave", 1) / 2, 180, "H  how to survive      ESC  leave", Full(cStone), 1);
    TS(4, 230, "a Ziggurat original in Clay  -  art: Kenney.nl (CC0)", Lit(cStone, 3), 1);
}

void TitleSetup() {
    NewWorld();
    state = 0;
    overlay = 0;
    gmin = 60;
    float tcx = startTX * 16 + 8;
    float tcy = startTY * 16 + 8;
    for (int k = 0; k < 3; k++) AddMonster(K_SHADE, tcx + RandInt(-100, 100), tcy + RandInt(-80, 80));
    Silence();
}

void HandleKey(int k) {
    if (k >= 'A' && k <= 'Z') k = k + 32;
    if (k == KEY_F3) { showFps = !showFps; return; }
    if (state == 0) {
        if (overlay == 4) { if (k == KEY_ESC || k == 'h' || k == KEY_ENTER) overlay = 0; return; }
        if (k == KEY_ENTER || k == ' ') StartGame();
        else if (k == 'h' || k == KEY_F1) overlay = 4;
        else if (k == KEY_ESC) running = 0;
        return;
    }
    if (state == 2 || state == 3) {
        if (k == KEY_ENTER) StartGame();
        else if (k == KEY_ESC) TitleSetup();
        return;
    }
    if (overlay == 2) { overlay = 0; return; }
    if (overlay == 1) {
        if (k >= '1' && k <= '3') Craft(k - '0');
        else if (k == 'c' || k == KEY_ESC) overlay = 0;
        return;
    }
    if (overlay == 3) { if (k == 'm' || k == KEY_ESC) overlay = 0; return; }
    if (overlay == 4) { if (k == KEY_ESC || k == KEY_F1 || k == 'h') overlay = 0; return; }
    if (overlay == 5) {
        if (k == KEY_ESC) overlay = 0;
        else if (k == 'q') TitleSetup();
        return;
    }
    if (k == KEY_ESC) overlay = 5;
    else if (k == 'e') Interact();
    else if (k == 'q') {
        if (fuel > 0) { lanternOn = !lanternOn; SFX(lanternOn ? 500 : 300, 30); Msg(lanternOn ? "Lantern on." : "Lantern off. You are harder to find."); }
        else Msg("No fuel in the lantern.");
    } else if (k == 'f') ThrowFlare();
    else if (k == 'r') {
        if (invFuel > 0 && fuel < 95) { invFuel--; fuel = fuel + 60; if (fuel > 100) fuel = 100; Msg("You refuel the lantern."); SFX(300, 60); }
        else if (invFuel <= 0) Msg("No fuel.");
    } else if (k == 'h') {
        if (invFood > 0) { invFood--; food = food + 40; if (food > 100) food = 100; mind = mind + 5; Msg("You eat. It helps."); }
        else Msg("Nothing to eat.");
    } else if (k == 'b') {
        if (invBand > 0 && hp < 100) { invBand--; hp = hp + 35; if (hp > 100) hp = 100; Msg("You use a salve on your wounds."); }
        else if (invBand <= 0) Msg("No salves. Make them from cloth (C).");
    } else if (k == 'c') overlay = 1;
    else if (k == 'm') { BuildMapImg(); overlay = 3; }
    else if (k == KEY_F1) overlay = 4;
}
