// Notes - a to-do list that is saved to /Home/todo.txt.
// Type and press Enter to add. Up/Down pick a line, Space ticks it off,
// Del removes it, Esc quits.
//@ ................
//@ ..eeeeeeeeeeee..
//@ ..effffffffffe..
//@ ..ef2ff000000e..
//@ ..e2fffffffffe..
//@ ..effffffffffe..
//@ ..ef2ff000000e..
//@ ..e2fffffffffe..
//@ ..effffffffffe..
//@ ..ef8ff000000e..
//@ ..effffffffffe..
//@ ..effffffffffe..
//@ ..ef8ff00000fe..
//@ ..effffffffffe..
//@ ..eeeeeeeeeeee..
//@ ................

#define W 380
#define H 280
#define MAXN 30
u8 items[30][60];
int doneFlag[30];
int n, sel, saved;
u8 typing[60];

void Save() {
    u8 out[2000];
    out[0] = 0;
    for (int i = 0; i < n; i++) {
        StrCat(out, doneFlag[i] ? "[x] " : "[ ] ");
        StrCat(out, items[i]);
        StrCat(out, "\n");
    }
    FileWrite("/Home/todo.txt", out, StrLen(out));
    saved = 90;
}

void Load() {
    u8 *t = FileRead("/Home/todo.txt");
    n = 0;
    if (!t) return;
    int i = 0;
    while (t[i] && n < MAXN) {
        int start = i;
        while (t[i] && t[i] != '\n') i++;
        int len = i - start;
        if (len > 4 && t[start] == '[') {
            doneFlag[n] = t[start + 1] == 'x';
            int l = len - 4 < 58 ? len - 4 : 58;
            MemCpy(items[n], t + start + 4, l);
            items[n][l] = 0;
            n++;
        }
        if (t[i]) i++;
    }
}

Window("Notes", W, H);
Load();
typing[0] = 0;
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    int tl = StrLen(typing);
    if (k == KEY_ENTER && tl && n < MAXN) { StrCpy(items[n], typing); doneFlag[n] = 0; sel = n; n++; typing[0] = 0; Save(); }
    else if (k == KEY_BKSP && tl) typing[tl - 1] = 0;
    else if (k == KEY_UP && sel > 0) sel--;
    else if (k == KEY_DOWN && sel < n - 1) sel++;
    else if (k == ' ' && !tl && n) { doneFlag[sel] = !doneFlag[sel]; Save(); Beep(doneFlag[sel] ? 880 : 440, 30); }
    else if (k == KEY_DEL && n) {
        for (int i = sel; i < n - 1; i++) { StrCpy(items[i], items[i + 1]); doneFlag[i] = doneFlag[i + 1]; }
        n--;
        if (sel >= n && sel > 0) sel--;
        Save();
    } else if (k >= 32 && k < 127 && tl < 56) { typing[tl] = k; typing[tl + 1] = 0; }
    Clear(Rgb(255, 250, 220));
    Text(10, 8, "TO DO", Rgb(120, 90, 30), 2);
    int left = 0;
    for (int i = 0; i < n; i++) if (!doneFlag[i]) left++;
    u8 s[40];
    StrPrint(s, "%d left of %d", left, n);
    Text(W - TextW(s, 1) - 10, 14, s, Rgb(150, 120, 60), 1);
    for (int i = 0; i < n; i++) {
        int y = 34 + i * 13;
        if (y > H - 50) break;
        if (i == sel && !tl) Rect(6, y - 2, W - 12, 12, Rgb(250, 225, 150));
        Box(12, y, 8, 8, Rgb(120, 90, 30));
        if (doneFlag[i]) { Line(13, y + 4, 15, y + 7, GREEN); Line(15, y + 7, 19, y + 1, GREEN); }
        Text(28, y, items[i], doneFlag[i] ? GRAY : BLACK, 1);
        if (doneFlag[i]) Line(28, y + 3, 28 + TextW(items[i], 1), y + 3, GRAY);
    }
    Rect(6, H - 30, W - 12, 22, WHITE);
    Box(6, H - 30, W - 12, 22, Rgb(120, 90, 30));
    Text(12, H - 23, tl ? typing : "type a new item, Enter adds it", tl ? BLACK : GRAY, 1);
    if (tl && (Ticks() / 400) % 2) Rect(12 + TextW(typing, 1), H - 24, 2, 10, BLACK);
    if (saved > 0) { saved--; Text(W - 50, H - 44, "saved", GREEN, 1); }
    Frame();
}
