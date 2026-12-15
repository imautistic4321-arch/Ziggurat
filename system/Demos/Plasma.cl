// Plasma - the classic demo effect, made from a sine table and a color ramp.
// Space changes the colors, Esc quits.
// icon for the game menu:
//@ 5555ddddcccc6666
//@ 55ddddcccc6666ee
//@ ddddcccc6666eeaa
//@ ddcccc6666eeaaaa
//@ cccc6666eeaaaabb
//@ cc6666eeaaaabbbb
//@ 6666eeaaaabbbb99
//@ 66eeaaaabbbb9999
//@ eeaaaabbbb999911
//@ aaaabbbb99991111
//@ aabbbb9999111155
//@ bbbb999911115555
//@ bb9999111155555d
//@ 9999111155555ddd
//@ 991111555555dddd
//@ 1111555555dddddc

#define WW 240
#define WH 160

int sine[256];
int ramp[64];
int scheme;

void MakeRamp() {
    for (int i = 0; i < 64; i++) {
        float t = i / 64.0 * TAU;
        int r, g, b;
        if (scheme == 0) {
            r = (int)(128 + 127 * Sin(t));
            g = (int)(128 + 127 * Sin(t + 2.1));
            b = (int)(128 + 127 * Sin(t + 4.2));
        } else if (scheme == 1) {
            r = (int)(128 + 127 * Sin(t));
            g = (int)(60 + 60 * Sin(t * 2));
            b = 30;
        } else {
            r = 20;
            g = (int)(128 + 127 * Sin(t + 1));
            b = (int)(128 + 127 * Sin(t));
        }
        ramp[i] = Rgb(r, g, b);
    }
}

for (int i = 0; i < 256; i++) sine[i] = (int)(Sin(i * TAU / 256) * 63);
MakeRamp();
Window("Plasma", WW, WH);
int t = 0;
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    if (k == ' ') { scheme = (scheme + 1) % 3; MakeRamp(); }
    for (int y = 0; y < WH; y += 2) {
        int a = sine[(y * 2 + t * 3) & 255];
        for (int x = 0; x < WW; x += 2) {
            int v = sine[(x + t) & 255] + a + sine[(x + y + t * 2) & 255] + sine[((x - y) / 2 + t * 5) & 255];
            Rect(x, y, 2, 2, ramp[(v / 4 + t) & 63]);
        }
    }
    t++;
    Frame();
}
