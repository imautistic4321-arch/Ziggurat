// Calc - a calculator. Click the buttons or type: digits . + - * / ( ) Enter or =,
// Backspace deletes, C or Del clears, Esc quits. It remembers your last answers.
//@ 8888888888888888
//@ 8aaaaaaaaaaaaaa8
//@ 8a00000000000aa8
//@ 8aaaaaaaaaaaaaa8
//@ 8888888888888888
//@ 87778777877784c8
//@ 87778777877784c8
//@ 8888888888888888
//@ 87778777877784c8
//@ 87778777877784c8
//@ 8888888888888888
//@ 87778777877789e8
//@ 87778777877789e8
//@ 8888888888888888
//@ 87777777877789e8
//@ 8888888888888888

#define W 236
#define H 300
u8 expr[64];
u8 hist[4][64];
int nhist, err;
u8 *keys[20] = { "C", "(", ")", "/", "7", "8", "9", "*", "4", "5", "6", "-", "1", "2", "3", "+", "0", ".", "<", "=" };
int pos;            // parser cursor

// recursive descent over expr: sum := term (+|- term)*, term := factor (*|/ factor)*
float Expr();
void Skip() { while (expr[pos] == ' ') pos++; }
float Factor() {
    Skip();
    if (expr[pos] == '-') { pos++; return -Factor(); }
    if (expr[pos] == '(') { pos++; float v = Expr(); Skip(); if (expr[pos] == ')') pos++; else err = 1; return v; }
    float v = 0, frac = 0, div = 1;
    int any = 0;
    while (IsDigit(expr[pos]) || expr[pos] == '.') {
        if (expr[pos] == '.') { frac = 1; pos++; continue; }
        if (frac) { div *= 10; v += (expr[pos] - '0') / div; }
        else v = v * 10 + (expr[pos] - '0');
        pos++; any = 1;
    }
    if (!any) err = 1;
    return v;
}
float Term() {
    float v = Factor();
    while (1) {
        Skip();
        if (expr[pos] == '*') { pos++; v *= Factor(); }
        else if (expr[pos] == '/') { pos++; float d = Factor(); if (d == 0) err = 2; else v /= d; }
        else return v;
    }
}
float Expr() {
    float v = Term();
    while (1) {
        Skip();
        if (expr[pos] == '+') { pos++; v += Term(); }
        else if (expr[pos] == '-') { pos++; v -= Term(); }
        else return v;
    }
}

void Format(float v, u8 *out) {
    if (FAbs(v - Round(v)) < 0.000001 && FAbs(v) < 1000000000000000.0) StrPrint(out, "%d", Round(v));
    else StrPrint(out, "%.6f", v);
    // trim trailing zeros
    int n = StrLen(out);
    if (StrFind(out, ".") >= 0) { while (n > 1 && out[n - 1] == '0') out[--n] = 0; if (out[n - 1] == '.') out[--n] = 0; }
}

void Press(u8 *k) {
    int n = StrLen(expr);
    if (k[0] == 'C') { expr[0] = 0; err = 0; Beep(300, 15); return; }
    if (k[0] == '<') { if (n) expr[n - 1] = 0; return; }
    if (k[0] == '=') {
        if (!n) return;
        pos = 0; err = 0;
        float v = Expr();
        if (expr[pos]) err = 1;
        u8 r[64];
        if (err == 2) StrCpy(r, "can't divide by 0");
        else if (err) StrCpy(r, "error");
        else Format(v, r);
        for (int i = 3; i > 0; i--) StrCpy(hist[i], hist[i - 1]);
        StrPrint(hist[0], "%s = %s", expr, r);
        if (nhist < 4) nhist++;
        if (!err) StrCpy(expr, r);
        Beep(err ? 150 : 900, 25);
        return;
    }
    if (n < 40) { expr[n] = k[0]; expr[n + 1] = 0; Beep(600, 8); }
}

Window("Calc", W, H);
expr[0] = 0;
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    if (k == KEY_ENTER || k == '=') Press("=");
    else if (k == KEY_BKSP) Press("<");
    else if (k == KEY_DEL || k == 'c' || k == 'C') Press("C");
    else if (k > 0 && k < 128 && (IsDigit(k) || k == '.' || k == '+' || k == '-' || k == '*' || k == '/' || k == '(' || k == ')')) {
        u8 c[2] = { k, 0 };
        Press(c);
    }
    int clicks = MouseClick();
    int mx = MouseX(), my = MouseY();
    Clear(Rgb(40, 44, 52));
    for (int i = 0; i < nhist; i++) Text(10, 8 + i * 11, hist[nhist - 1 - i], GRAY, 1);
    Rect(8, 54, W - 16, 34, Rgb(200, 230, 200));
    int tw = TextW(expr, 2);
    Text(W - 14 - (tw > W - 28 ? W - 28 : tw), 63, tw > W - 28 ? expr + (tw - (W - 28)) / 16 : expr, BLACK, 2);
    for (int i = 0; i < 20; i++) {
        int bx = 8 + (i % 4) * 56, by = 98 + (i / 4) * 40;
        int hover = mx >= bx && mx < bx + 52 && my >= by && my < by + 36;
        int col = i % 4 == 3 ? ORANGE : i < 4 ? Rgb(90, 90, 110) : Rgb(70, 74, 84);
        if (keys[i][0] == '=') col = LTGREEN;
        if (hover) col = i % 4 == 3 ? YELLOW : Rgb(110, 115, 130);
        Rect(bx, by, 52, 36, col);
        Text(bx + 26 - TextW(keys[i], 2) / 2, by + 10, keys[i], WHITE, 2);
        if (hover && clicks) Press(keys[i]);
    }
    Frame();
}
