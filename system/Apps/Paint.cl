// Paint - draw with the mouse. Pick a color and a tool on the left.
// Keys: P pencil, B brush, L line, R box, F fill, C clear, S save, O open, Esc quit.
// Pictures are saved to /Home/Picture.pic.
// icon for the game menu:
//@ ................
//@ .....666666.....
//@ ...66eeeeee66...
//@ ..6ee44eeeeee6..
//@ .6eee44ee99eee6.
//@ .6eeeeeee99eee6.
//@ 6eaaeeeeeeeeeee6
//@ 6eaaeeeeeeee88e6
//@ 6eeeeeeeeeee88e6
//@ 6ee55eeeee6666e6
//@ .6e55eeee6....6.
//@ .6eeeeeee6......
//@ ..6eeeeee6......
//@ ...6666666......
//@ ................
//@ ................

#define WW 400
#define WH 300
#define BAR 44
#define CW (WW - BAR)
#define FILE "/Home/Picture.pic"

u8 pic[WH][CW];
int color = BLACK, tool = 1;
u8 *toolNames[5] = { "P", "B", "L", "R", "F" };
int lastX = -1, lastY = -1, startX, startY;
bool dragging;
u8 msg[64];
int msgTime;

void Say(u8 *s) {
    StrCpy(msg, s);
    msgTime = Ticks();
}

void Plot(int x, int y, int r) {
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++) {
            int px = x + dx, py = y + dy;
            if (dx * dx + dy * dy <= r * r && px >= 0 && py >= 0 && px < CW && py < WH) pic[py][px] = color;
        }
}

void Stroke(int x0, int y0, int x1, int y1, int r) {
    int steps = Max(Abs(x1 - x0), Abs(y1 - y0));
    if (steps == 0) steps = 1;
    for (int i = 0; i <= steps; i++) Plot(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps, r);
}

void FillAt(int x, int y) {
    // flood fill using the window's own fill, then copy back
    Fill(BAR + x, y, color);
    for (int yy = 0; yy < WH; yy++)
        for (int xx = 0; xx < CW; xx++) pic[yy][xx] = GetPixel(BAR + xx, yy);
}

void Save() {
    if (FileWrite(FILE, pic, CW * WH)) Say("saved /Home/Picture.pic");
    else Say("could not save");
}

void Open() {
    u8 *d = FileRead(FILE);
    if (!d || FileSize(FILE) != CW * WH) { Say("no saved picture yet"); return; }
    MemCpy(pic, d, CW * WH);
    Free(d);
    Say("opened /Home/Picture.pic");
}

void DrawPicture() {
    Blit(BAR, 0, pic, CW, WH);
}

void DrawBar() {
    Rect(0, 0, BAR, WH, DKGRAY);
    for (int i = 0; i < 16; i++) {
        int x = 4 + (i % 2) * 16, y = 4 + (i / 2) * 16;
        Rect(x, y, 14, 14, i);
        if (i == color) Box(x - 1, y - 1, 16, 16, WHITE);
    }
    for (int t = 0; t < 5; t++) {
        int y = 140 + t * 18;
        Rect(4, y, 32, 16, t + 1 == tool ? BLUE : GRAY);
        Text(16, y + 4, toolNames[t], WHITE);
    }
    Text(4, 240, "C:clr", LTGRAY);
    Text(4, 252, "S:sav", LTGRAY);
    Text(4, 264, "O:opn", LTGRAY);
}

MemSet(pic, WHITE, CW * WH);
Window("Paint", WW, WH);
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    if (k == 'p') tool = 1;
    if (k == 'b') tool = 2;
    if (k == 'l') tool = 3;
    if (k == 'r') tool = 4;
    if (k == 'f') tool = 5;
    if (k == 'c') MemSet(pic, WHITE, CW * WH);
    if (k == 's') Save();
    if (k == 'o') Open();
    int mx = MouseX(), my = MouseY(), btn = MouseBtn() & 1;
    int clicks = MouseClick();
    // the bar
    if (clicks && mx < BAR) {
        for (int i = 0; i < 16; i++) {
            int x = 4 + (i % 2) * 16, y = 4 + (i / 2) * 16;
            if (mx >= x && mx < x + 14 && my >= y && my < y + 14) color = i;
        }
        for (int t = 0; t < 5; t++)
            if (my >= 140 + t * 18 && my < 156 + t * 18) tool = t + 1;
    }
    int cx = mx - BAR, cy = my;
    bool inside = cx >= 0 && cy >= 0 && cx < CW && cy < WH;
    if (tool <= 2) {
        if (btn && inside) {
            if (lastX < 0) Plot(cx, cy, tool == 1 ? 0 : 3);
            else Stroke(lastX, lastY, cx, cy, tool == 1 ? 0 : 3);
            lastX = cx;
            lastY = cy;
        } else {
            lastX = -1;
        }
    } else if (tool == 5) {
        if (clicks && inside) {
            DrawPicture();
            FillAt(cx, cy);
        }
    } else {
        if (btn && inside && !dragging) { dragging = true; startX = cx; startY = cy; }
        if (!btn && dragging) {
            dragging = false;
            if (tool == 3) Stroke(startX, startY, cx, cy, 0);
            else {
                int x0 = Min(startX, cx), x1 = Max(startX, cx), y0 = Min(startY, cy), y1 = Max(startY, cy);
                Stroke(x0, y0, x1, y0, 0);
                Stroke(x1, y0, x1, y1, 0);
                Stroke(x1, y1, x0, y1, 0);
                Stroke(x0, y1, x0, y0, 0);
            }
        }
    }
    DrawPicture();
    if (dragging) {
        if (tool == 3) Line(BAR + startX, startY, BAR + cx, cy, color);
        else Box(BAR + Min(startX, cx), Min(startY, cy), Abs(cx - startX) + 1, Abs(cy - startY) + 1, color);
    }
    DrawBar();
    if (msgTime && Ticks() - msgTime < 2500) TextBg(BAR + 4, WH - 12, msg, WHITE, BLUE);
    Frame();
}
