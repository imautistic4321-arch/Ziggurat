// Files - browse the disk. Up/Down or the mouse to pick, Enter or double-click
// to open: folders open, .cl programs run, anything else opens in the editor.
// E edits, Backspace goes up a folder, Del deletes (press twice), Esc quits.
// icon for the game menu:
//@ ................
//@ ................
//@ .666666.........
//@ .6eeee6.........
//@ .66666666666666.
//@ .6eeeeeeeeeeee6.
//@ .6eeeeeeeeeeee6.
//@ .6eeeeeeeeeeee6.
//@ .6eeeeeeeeeeee6.
//@ .6eeeeeeeeeeee6.
//@ .6eeeeeeeeeeee6.
//@ .66666666666666.
//@ ................
//@ ................
//@ ................
//@ ................

#define WW 360
#define WH 260
#define ROWH 11
#define TOP 16

u8 path[256];
int sel, scroll, count;
int lastClick, lastSel = -1;
bool confirmDel;

int Rows() { return (WH - TOP - 14) / ROWH; }

void Join(u8 *out, u8 *name) {
    StrCpy(out, path);
    if (StrCmp(path, "/")) StrCat(out, "/");
    StrCat(out, name);
}

void Enter(u8 *dir) {
    StrCpy(path, dir);
    sel = 0;
    scroll = 0;
}

void Up() {
    int n = StrLen(path);
    while (n > 1 && path[n - 1] != '/') n--;
    if (n > 1) n--;
    path[n] = 0;
    if (n == 0) StrCpy(path, "/");
    sel = 0;
    scroll = 0;
}

void Open(bool edit) {
    if (count == 0) return;
    u8 *name = DirName(path, sel);
    u8 full[256];
    Join(full, name);
    if (IsDir(full)) Enter(full);
    else if (!edit && StrFind(name, ".cl") >= 0) Run(full);
    else Edit(full);
}

void Draw() {
    Clear(WHITE);
    Rect(0, 0, WW, TOP - 2, LTGRAY);
    Text(4, 3, path, BLACK);
    count = DirCount(path);
    if (sel >= count) sel = count - 1;
    if (sel < 0) sel = 0;
    if (sel < scroll) scroll = sel;
    if (sel >= scroll + Rows()) scroll = sel - Rows() + 1;
    for (int i = 0; i < Rows() && scroll + i < count; i++) {
        int idx = scroll + i;
        u8 *name = DirName(path, idx);
        u8 full[256];
        Join(full, name);
        int y = TOP + i * ROWH;
        bool dir = IsDir(full);
        if (idx == sel) Rect(0, y - 1, WW, ROWH, BLUE);
        int fg = idx == sel ? WHITE : (dir ? BLUE : (StrFind(name, ".cl") >= 0 ? GREEN : BLACK));
        // a tiny icon
        if (dir) { Rect(6, y + 1, 9, 6, YELLOW); Rect(6, y, 4, 2, YELLOW); }
        else { Rect(7, y, 7, 8, idx == sel ? WHITE : LTGRAY); Box(7, y, 7, 8, DKGRAY); }
        Text(20, y, name, fg);
        if (!dir) {
            u8 buf[24];
            int sz = FileSize(full);
            if (sz < 10000) StrPrint(buf, "%d B", sz);
            else StrPrint(buf, "%d KB", sz / 1024);
            Text(WW - TextW(buf) - 6, y, buf, idx == sel ? WHITE : DKGRAY);
        }
        Free(name);
    }
    Rect(0, WH - 12, WW, 12, LTGRAY);
    if (confirmDel) Text(4, WH - 10, "Press Del again to delete", RED);
    else Text(4, WH - 10, "Enter open  E edit  Bksp up  Del delete", DKGRAY);
}

Enter("/Home");
Window("Files", WW, WH);
while (1) {
    int k;
    while ((k = ScanKey())) {
        if (k != KEY_DEL) confirmDel = false;
        if (k == KEY_ESC) Exit();
        if (k == KEY_UP) sel--;
        if (k == KEY_DOWN) sel++;
        if (k == KEY_PGUP) sel -= Rows();
        if (k == KEY_PGDN) sel += Rows();
        if (k == KEY_HOME) sel = 0;
        if (k == KEY_END) sel = count - 1;
        if (k == KEY_ENTER) Open(false);
        if (k == 'e') Open(true);
        if (k == KEY_BKSP) Up();
        if (k == KEY_DEL && count) {
            if (confirmDel) {
                u8 *name = DirName(path, sel);
                u8 full[256];
                Join(full, name);
                Del(full);
                confirmDel = false;
            } else {
                confirmDel = true;
            }
        }
    }
    scroll -= MouseWheel() * 3;
    if (scroll < 0) scroll = 0;
    if (MouseClick()) {
        int row = (MouseY() - TOP) / ROWH;
        if (MouseY() >= TOP && row >= 0 && scroll + row < count) {
            int idx = scroll + row;
            if (idx == lastSel && Ticks() - lastClick < 450) Open(false);
            sel = idx;
            lastSel = idx;
            lastClick = Ticks();
        }
    }
    Draw();
    Frame();
}
