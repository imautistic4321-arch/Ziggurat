// Temple3D - a spinning 3D ziggurat built from boxes: rotation, perspective,
// flat shading and the painter's algorithm, all in Clay.
// Left/Right change the spin, Up/Down tilt, Esc quits.
// icon for the game menu:
//@ 1111111111111111
//@ 1111111111111ee1
//@ 1111111111111ee1
//@ 1111111111111111
//@ 11111111ee111111
//@ 1111111e66e11111
//@ 111111eeeeee1111
//@ 11111e666666e111
//@ 1111eeeeeeeeee11
//@ 111e6666666666e1
//@ 11eeeeeeeeeeeeee
//@ 1e66666666666666
//@ 6666666666666666
//@ 6666666666666666
//@ 6666666666666666
//@ 6666666666666666

#define WW 320
#define WH 240
#define MAXF 64

struct Face {
    int layer;
    float z;
    int x[4];
    int y[4];
    int color;
};

Face faces[MAXF];
int order[MAXF];
int nf;
float angY = 0.6, angX = 0.45, spin = 0.012;
int ramp[4][8];       // 4 materials x 8 light levels
int corner[6][4] = {
    { 0, 2, 6, 4 }, { 1, 5, 7, 3 }, { 0, 4, 5, 1 },
    { 2, 3, 7, 6 }, { 0, 1, 3, 2 }, { 4, 6, 7, 5 },
};

void MakeRamp(int m, int r, int g, int b) {
    for (int i = 0; i < 8; i++) {
        float k = 0.25 + i * 0.11;
        ramp[m][i] = Rgb((int)(r * k), (int)(g * k), (int)(b * k));
    }
}

// layer: boxes are drawn in layer order (-1 = decide by depth), faces by depth inside
void AddBox(float cx, float cy, float cz, float sx, float sy, float sz, int mat, int layer) {
    float X[8], Y[8], Z[8];
    float cA = Cos(angY), sA = Sin(angY), cB = Cos(angX), sB = Sin(angX);
    for (int i = 0; i < 8; i++) {
        float x = cx + (i & 1 ? sx : -sx);
        float y = cy + ((i >> 1) & 1 ? sy : -sy);
        float z = cz + ((i >> 2) & 1 ? sz : -sz);
        float x1 = x * cA - z * sA, z1 = x * sA + z * cA;
        float y1 = y * cB + z1 * sB, z2 = z1 * cB - y * sB;
        X[i] = x1;
        Y[i] = y1;
        Z[i] = z2;
    }
    // box center after rotation
    float bx = 0, by = 0, bz = 0;
    for (int i = 0; i < 8; i++) { bx += X[i]; by += Y[i]; bz += Z[i]; }
    bx /= 8; by /= 8; bz /= 8;
    if (layer < 0) layer = bz > 0 ? -1 : 1;
    for (int f = 0; f < 6 && nf < MAXF; f++) {
        float fx = 0, fy = 0, fz = 0;
        for (int k = 0; k < 4; k++) {
            int v = corner[f][k];
            fx += X[v]; fy += Y[v]; fz += Z[v];
        }
        fx /= 4; fy /= 4; fz /= 4;
        float nx = fx - bx, ny = fy - by, nz = fz - bz;
        float len = Sqrt(nx * nx + ny * ny + nz * nz);
        nx /= len; ny /= len; nz /= len;
        // visible when the normal points toward the camera at z = -6
        if (nx * fx + ny * fy + nz * (fz + 6) >= 0) continue;
        float light = -(nx * -0.45 + ny * 0.75 + nz * -0.5);
        int lv = (int)((light + 1) * 3.9);
        if (lv < 0) lv = 0;
        if (lv > 7) lv = 7;
        Face *F = &faces[nf];
        F->z = fz;
        F->layer = layer;
        F->color = ramp[mat][lv];
        for (int k = 0; k < 4; k++) {
            int v = corner[f][k];
            float d = 6 + Z[v];
            F->x[k] = WW / 2 + (int)(X[v] * 260 / d);
            F->y[k] = WH / 2 + 20 - (int)(Y[v] * 260 / d);
        }
        nf++;
    }
}

void Scene() {
    nf = 0;
    AddBox(0, -0.75, 0, 1.6, 0.25, 1.6, 0, 0);
    AddBox(0, -0.25, 0, 1.15, 0.25, 1.15, 1, 2);
    AddBox(0, 0.25, 0, 0.7, 0.25, 0.7, 0, 3);
    AddBox(0, 0.62, 0, 0.3, 0.12, 0.3, 2, 4);
    // the stairway up the front
    AddBox(0, -0.35, -1.45, 0.18, 0.42, 0.25, 3, -1);
}

void Draw() {
    // far faces first
    for (int i = 0; i < nf; i++) order[i] = i;
    for (int i = 1; i < nf; i++) {
        int j = i, v = order[i];
        while (j > 0 && (faces[order[j - 1]].layer > faces[v].layer ||
               (faces[order[j - 1]].layer == faces[v].layer && faces[order[j - 1]].z < faces[v].z))) {
            order[j] = order[j - 1];
            j--;
        }
        order[j] = v;
    }
    // sky gradient and sand
    for (int y = 0; y < WH; y += 4) Rect(0, y, WW, 4, y < 150 ? 17 + y / 50 : 136 + (y - 150) / 46);
    Disc(260, 40, 14, YELLOW);
    for (int i = 0; i < nf; i++) {
        Face *F = &faces[order[i]];
        Tri(F->x[0], F->y[0], F->x[1], F->y[1], F->x[2], F->y[2], F->color);
        Tri(F->x[0], F->y[0], F->x[2], F->y[2], F->x[3], F->y[3], F->color);
    }
    Text(6, WH - 12, "Left/Right spin  Up/Down tilt", WHITE);
}

Window("Temple 3D", WW, WH);
MakeRamp(0, 240, 200, 120);
MakeRamp(1, 230, 150, 80);
MakeRamp(2, 250, 230, 160);
MakeRamp(3, 170, 100, 60);
while (1) {
    if (ScanKey() == KEY_ESC) Exit();
    if (KeyDown(KEY_LEFT)) spin -= 0.001;
    if (KeyDown(KEY_RIGHT)) spin += 0.001;
    if (KeyDown(KEY_UP) && angX < 1.2) angX += 0.02;
    if (KeyDown(KEY_DOWN) && angX > -0.2) angX -= 0.02;
    angY += spin;
    Scene();
    Draw();
    Frame();
}
