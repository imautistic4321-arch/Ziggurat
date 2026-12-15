// Piano - play with your keyboard: A S D F G H J K L are the white keys,
// W E T Y U O P the black ones. Z/X change octave, R records, P plays back, Esc quits.
// You can also click the keys.
//@ ................
//@ 0000000000000000
//@ 0ff0f0ff0f0f0ff0
//@ 0ff0f0ff0f0f0ff0
//@ 0ff0f0ff0f0f0ff0
//@ 0ff000ff000f0ff0
//@ 0ff000ff000f0ff0
//@ 0ff000ff000f0ff0
//@ 0fff0fff0fff0ff0
//@ 0fff0fff0fff0ff0
//@ 0fff0fff0fff0ff0
//@ 0fff0fff0fff0ff0
//@ 0fff0fff0fff0ff0
//@ 0000000000000000
//@ ................
//@ ................

#define W 400
#define H 220
#define NW 10

// white keys: C D E F G A B C D E   black keys between them
u8 whiteKeys[] = "asdfghjkl;";
u8 blackKeys[] = "we.tyu.op.";
int whiteSemi[10] = { 0, 2, 4, 5, 7, 9, 11, 12, 14, 16 };
int blackSemi[10] = { 1, 3, -1, 6, 8, 10, -1, 13, 15, -1 };
u8 *names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
int octave = 4, current = -1, recording, playing;
int recSemi[400], recTime[400], nrec, recStart, playIdx, playStart;
float trail[24];

int Hz(int semi) {
    float f = 261.63 * Pow(2.0, (semi + (octave - 4) * 12) / 12.0);
    return (int)f;
}

int KeySemi() {
    for (int i = 0; i < NW; i++) {
        if (KeyDown(whiteKeys[i])) return whiteSemi[i];
        if (blackKeys[i] != '.' && KeyDown(blackKeys[i])) return blackSemi[i];
    }
    if (MouseBtn() & 1) {
        int mx = MouseX(), my = MouseY();
        int kw = W / NW;
        if (my >= 60 && my < 140) for (int i = 0; i < NW; i++) if (blackSemi[i] >= 0 && mx >= (i + 1) * kw - 12 && mx < (i + 1) * kw + 12) return blackSemi[i];
        if (my >= 60 && my < 200) return whiteSemi[Clamp(mx / kw, 0, NW - 1)];
    }
    return -1;
}

void Draw() {
    Clear(Rgb(30, 25, 40));
    u8 s[80];
    StrPrint(s, "octave %d   Z/X octave   R record   P play back", octave);
    Text(8, 8, s, LTGRAY, 1);
    if (recording) Text(8, 22, "* RECORDING", LTRED, 1);
    else if (playing) Text(8, 22, "> PLAYING", LTGREEN, 1);
    else { StrPrint(s, "%d notes recorded", nrec); Text(8, 22, s, DKGRAY, 1); }
    if (current >= 0) {
        StrPrint(s, "%s%d  %d Hz", names[current % 12], octave + current / 12, Hz(current));
        Text(W - TextW(s, 2) - 8, 18, s, YELLOW, 2);
    }
    // a little light trail of recent notes
    for (int i = 0; i < 24; i++) if (trail[i] > 0) Rect(W / 2 - 120 + i * 10, 44, 8, 8, Rgb(255, (int)(200 * trail[i]), 80));
    int kw = W / NW;
    for (int i = 0; i < NW; i++) {
        int on = current == whiteSemi[i];
        Rect(i * kw + 1, 60, kw - 2, 140, on ? YELLOW : WHITE);
        u8 c[2] = { ToUpper(whiteKeys[i]), 0 };
        Text(i * kw + kw / 2 - 4, 186, c, on ? RED : GRAY, 1);
    }
    for (int i = 0; i < NW; i++) {
        if (blackSemi[i] < 0 || i == NW - 1) continue;
        int on = current == blackSemi[i];
        Rect((i + 1) * kw - 12, 60, 24, 80, on ? ORANGE : BLACK);
        u8 c[2] = { ToUpper(blackKeys[i]), 0 };
        Text((i + 1) * kw - 4, 126, c, on ? BLACK : LTGRAY, 1);
    }
}

Window("Piano", W, H);
int last = -1;
while (1) {
    int k = ScanKey();
    if (k == KEY_ESC) { Silence(); Exit(); }
    if (k == 'z' && octave > 2) octave--;
    if (k == 'x' && octave < 6) octave++;
    if (k == 'r') { recording = !recording; playing = 0; if (recording) { nrec = 0; recStart = Ticks(); } }
    if (k == 'p' && nrec) { recording = 0; playing = 1; playIdx = 0; playStart = Ticks(); }
    int semi = KeySemi();
    if (playing) {
        int t = Ticks() - playStart;
        while (playIdx < nrec && recTime[playIdx] <= t) { semi = recSemi[playIdx]; last = -2; playIdx++; current = semi; }
        semi = current;
        if (playIdx >= nrec && t > recTime[nrec - 1] + 400) { playing = 0; semi = -1; }
    }
    if (semi != last) {
        if (semi >= 0) { Sound(Hz(semi)); trail[semi % 24] = 1; } else Silence();
        if (recording && nrec < 400) { recSemi[nrec] = semi; recTime[nrec] = Ticks() - recStart; nrec++; }
        last = semi;
    }
    current = semi;
    for (int i = 0; i < 24; i++) if (trail[i] > 0) trail[i] -= 0.02;
    Draw();
    Frame();
}
