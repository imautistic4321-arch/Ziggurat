// Fire - the classic demoscene flame: heat rises, cools and flickers.
// Space toggles the fuel, Up/Down change how hot it burns, Esc quits.
//@ ................
//@ .......4........
//@ ......44........
//@ ......444...4...
//@ ...4..4644..44..
//@ ...44.46644.44..
//@ ..444466e6644644
//@ ..44666eee66464.
//@ .4466eeeeee6664.
//@ .466eeefffee664.
//@ .46eeefffffee64.
//@ .46eeffffffee64.
//@ ..6eeefffffee6..
//@ ..66eeeeeeee66..
//@ ...666666666....
//@ ................

#define FW 160
#define FH 100
#define S 2
u8 heat[16000];
u8 frame[64000];
int ramp[64];
int fuel = 1, power = 60;

Window("Fire", FW * S, FH * S);
// black -> red -> orange -> yellow -> white
for (int i = 0; i < 64; i++) {
    int r = Min(255, i * 12), g = i < 20 ? 0 : Min(255, (i - 20) * 9), b = i < 46 ? 0 : (i - 46) * 14;
    ramp[i] = Rgb(r, g, Min(b, 255));
}
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) Exit();
    if (k == ' ') fuel = !fuel;
    if (k == KEY_UP && power < 64) power += 4;
    if (k == KEY_DOWN && power > 20) power -= 4;
    for (int x = 0; x < FW; x++) heat[(FH - 1) * FW + x] = fuel ? RandInt(power - 20, power) : 0;
    for (int y = 0; y < FH - 1; y++)
        for (int x = 0; x < FW; x++) {
            int below = (y + 1) * FW;
            int xl = x > 0 ? x - 1 : x, xr = x < FW - 1 ? x + 1 : x;
            int v = (heat[below + xl] + heat[below + x] + heat[below + xr] + heat[Min(FH - 1, y + 2) * FW + x]) / 4;
            if (v > 0 && RandInt(0, 3) == 0) v--;
            heat[y * FW + x] = v;
        }
    for (int y = 0; y < FH; y++) {
        int o = y * S * FW * S;
        for (int x = 0; x < FW; x++) {
            int c = ramp[Min(63, heat[y * FW + x])];
            frame[o + x * 2] = c; frame[o + x * 2 + 1] = c;
        }
        MemCpy(&frame[o + FW * S], &frame[o], FW * S);
    }
    Blit(0, 0, frame, FW * S, FH * S);
    Text(4, 4, fuel ? "Space: put it out" : "Space: light it", LTGRAY, 1);
    Frame();
}
