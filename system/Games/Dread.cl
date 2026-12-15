// Dread - a first-person shooter in the crypts under the ziggurat.
// W/S or Up/Down walk, A/D strafe, Left/Right turn, Space/Ctrl/click shoots,
// E opens doors and works the green exit panel, M shows the map, Esc quits.
//@ ...7........7...
//@ ..77........77..
//@ ..777......777..
//@ ...7777777777...
//@ ..777777777777..
//@ .77777777777777.
//@ .777cc7777cc777.
//@ .777cc7777cc777.
//@ .77777777777777.
//@ ..777770077777..
//@ ..777777777777..
//@ ...7f7f7f7f7f...
//@ ...7000000007...
//@ ....7f7f7f7f....
//@ .....777777.....
//@ ................

#define W 256
#define H 160
#define VW 512
#define VH 320
#define HUD 32
#define MS 24
#define MAXM 80

// ------------------------------------------------------------------ levels
// # stone  B brick  M metal  D door  X exit panel  P start
// h husk  w wisp  b brute  + health  a shells
u8 *maps[] = {
    // 1: the Undercroft
    "########################",
    "#P.....#...h...#.......#",
    "#......#.......#...+...#",
    "#..a...D.......D.......#",
    "#......#...w...#...h...#",
    "###D####.......####D####",
    "#......####D####.......#",
    "#..h...#.......#...a...#",
    "#......D...h...D.......#",
    "#..+...#.......#...h...#",
    "#......#...b...#.......#",
    "####D###.......###D#####",
    "#......####D####.......#",
    "#..w...#.......#...+...#",
    "#......D...a...D.......#",
    "#..h...#.......#...w...#",
    "#......#...h...#.......#",
    "####D######D########D###",
    "#......................#",
    "#..a.......h.......+...#",
    "#......................#",
    "#...h.......w......h...#",
    "#......................#",
    "###########X############",
    // 2: the Brick Halls
    "BBBBBBBBBBBBBBBBBBBBBBBB",
    "BP.........B...........B",
    "B.BBBBBBB..B..h....h...B",
    "B.B.....B..D...........B",
    "B.B..a..B..BBBBBDBBBBBBB",
    "B.B.....B..B...........B",
    "B.BBBDBBB..B..w..b..w..B",
    "B..........B...........B",
    "B..h....h..BBBBBBBBBD..B",
    "BBBBBDBBBBBB........B..B",
    "B..........D..+..h..B..B",
    "B..+...w...B........B..B",
    "B..........BBBBDBBBBB..B",
    "BBBBBBDBBBBB...........B",
    "B..........B..h.....a..B",
    "B..b.......D...........B",
    "B..........B..w.....h..B",
    "B...a......BBBBBBBBDBBBB",
    "BBBBBBBDBBBB...........B",
    "B..h...................B",
    "B.......w.......b......B",
    "B..+...............a...B",
    "B..........h...........B",
    "BBBBBBBBBBBBBBBBBBBBBXBB",
    // 3: the Iron Vault
    "MMMMMMMMMMMMMMMMMMMMMMMM",
    "MP.....M..........M....M",
    "M......M..h....h..M..a.M",
    "M..a...D..........D....M",
    "M......M..MM..MM..M..h.M",
    "MMMDMMMM..MM..MM..MMDMMM",
    "M.........w...........bM",
    "M..h...................M",
    "M....MM....MMMM....MM..M",
    "M....MM....M..M....MM..M",
    "M..+.......M.aM..w.....M",
    "M.....b....MDMM........M",
    "M..................h...M",
    "M....MM....MMMM....MM..M",
    "M....MM............MM..M",
    "M..w.......h.......+...M",
    "M.....................bM",
    "MMMMMMMMMMMDMMMMMMMMMMMM",
    "M......................M",
    "M..h....b.......w...h..M",
    "M..a................+..M",
    "M.......h......h.......M",
    "M..........b...........M",
    "MMMMMMMMMMMMMMMMMMMMMXMM" };
u8 *levelNames[] = { "The Undercroft", "The Brick Halls", "The Iron Vault" };
#define LEVELS 3

// ------------------------------------------------------------------ state
u8 buf[40960];            // 256 x 160 picture
u8 big[163840];           // 512 x 320, doubled for the window
u8 row2[512];
float zbuf[256];
u8 tex[5][1024];          // 32x32 wall textures
u8 spr[8][1024];          // 32x32 sprites, 255 = see-through
u8 shade[8][256];         // color darkened by distance
u8 grid[24][24];

struct Mob { float x, y, vx, vy, cool, hurt; int kind, hp, alive, alert, dead; };
// kind: 0 husk, 1 wisp, 2 brute, 3 health, 4 shells, 5 fireball
Mob mobs[80];
int nmobs;
int order[80];
float sdist[80];

float px, py, pa;
int hp, ammo, level, kills, total, score;
float shootCool, flash, hurtFlash, bob, msgTime;
u8 msg[64];
bool showMap;
int ceilC, floorC;

int Cube(int r, int g, int b) { return 16 + r * 36 + g * 6 + b; }

void Msg(u8 *s) { StrCpy(msg, s); msgTime = 2.5; }

// ------------------------------------------------------------------ art, all drawn by code
void InitShade() {
    for (int l = 0; l < 8; l++)
        for (int c = 0; c < 256; c++) {
            if (c < 16 || c > 231) { shade[l][c] = c; continue; }
            int v = c - 16, r = v / 36, g = (v / 6) % 6, b = v % 6;
            int k = 8 - l;
            shade[l][c] = Cube(r * k / 8, g * k / 8, b * k / 8);
        }
}

void T(int t, int x, int y, int c) { if (x >= 0 && y >= 0 && x < 32 && y < 32) tex[t][y * 32 + x] = c; }

void MakeTextures() {
    Seed(7);
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            int n = RandInt(0, 1);
            // stone: big offset blocks
            int bx = (x + ((y / 8) % 2) * 8) % 16, by = y % 8;
            int g = 2 + n;
            T(0, x, y, (bx == 0 || by == 0) ? Cube(1, 1, 1) : Cube(g, g, g - 1 + n));
            // brick
            int kx = (x + ((y / 4) % 2) * 4) % 8, ky = y % 4;
            T(1, x, y, (kx == 0 || ky == 0) ? Cube(2, 2, 2) : Cube(3 + n, 1, n));
            // metal panels with rivets
            int qx = x % 16, qy = y % 16;
            int m = Cube(1 + n, 2, 3);
            if (qx == 0 || qy == 0) m = Cube(0, 1, 2);
            if ((qx == 2 || qx == 13) && (qy == 2 || qy == 13)) m = Cube(4, 4, 5);
            T(2, x, y, m);
            // door: planks, iron bands, a handle
            int d = Cube(3, 2, n);
            if (x % 6 == 0) d = Cube(2, 1, 0);
            if (y == 6 || y == 25) d = Cube(2, 2, 2);
            if (x >= 24 && x <= 26 && y >= 14 && y <= 17) d = Cube(5, 4, 1);
            T(3, x, y, d);
            // exit panel: glowing green
            int e = Cube(0, 2 + n, 1);
            if (x < 2 || x > 29 || y < 2 || y > 29) e = Cube(1, 1, 1);
            T(4, x, y, e);
        }
    for (int i = 5; i < 27; i++) {
        T(4, i, i, Cube(3, 5, 3)); T(4, i + 1, i, Cube(3, 5, 3));
        T(4, 31 - i, i, Cube(3, 5, 3)); T(4, 30 - i, i, Cube(3, 5, 3));
    }
}

void S(int s, int x, int y, int c) { if (x >= 0 && y >= 0 && x < 32 && y < 32) spr[s][y * 32 + x] = c; }
void SRect(int s, int x, int y, int w, int h, int c) {
    for (int yy = y; yy < y + h; yy++) for (int xx = x; xx < x + w; xx++) S(s, xx, yy, c);
}
void SDisc(int s, int cx, int cy, int r, int c) {
    for (int dy = -r; dy <= r; dy++) for (int dx = -r; dx <= r; dx++) if (dx * dx + dy * dy <= r * r) S(s, cx + dx, cy + dy, c);
}

void MakeSprites() {
    MemSet(spr, 255, 8 * 1024);
    // 0 husk: hunched and grey-green, red eyes
    SRect(0, 6, 15, 4, 10, Cube(2, 2, 1));
    SRect(0, 22, 15, 4, 10, Cube(2, 2, 1));
    SRect(0, 10, 14, 12, 12, Cube(2, 3, 1));
    SRect(0, 11, 26, 4, 6, Cube(1, 2, 1));
    SRect(0, 17, 26, 4, 6, Cube(1, 2, 1));
    SDisc(0, 16, 9, 5, Cube(2, 3, 2));
    SRect(0, 13, 7, 2, 2, Cube(5, 0, 0));
    SRect(0, 18, 7, 2, 2, Cube(5, 0, 0));
    SRect(0, 13, 12, 7, 1, Cube(1, 0, 0));
    SRect(0, 13, 17, 6, 1, Cube(1, 2, 0));
    // 1 wisp: a floating ember with eyes
    SDisc(1, 16, 16, 11, Cube(3, 0, 4));
    SDisc(1, 16, 17, 8, Cube(5, 2, 0));
    SDisc(1, 16, 18, 4, Cube(5, 5, 2));
    SRect(1, 11, 12, 3, 3, Cube(0, 0, 0));
    SRect(1, 19, 12, 3, 3, Cube(0, 0, 0));
    S(1, 6, 4, Cube(5, 3, 0)); S(1, 25, 6, Cube(5, 3, 0)); S(1, 16, 2, Cube(5, 4, 1));
    // 2 brute: huge, red, horned
    SRect(2, 3, 13, 5, 13, Cube(3, 0, 0));
    SRect(2, 24, 13, 5, 13, Cube(3, 0, 0));
    SRect(2, 7, 12, 18, 15, Cube(4, 1, 1));
    SRect(2, 9, 26, 6, 6, Cube(3, 1, 0));
    SRect(2, 17, 26, 6, 6, Cube(3, 1, 0));
    SDisc(2, 16, 8, 6, Cube(4, 1, 0));
    SRect(2, 8, 1, 2, 5, Cube(5, 5, 4));
    SRect(2, 22, 1, 2, 5, Cube(5, 5, 4));
    SRect(2, 12, 6, 3, 2, Cube(5, 5, 0));
    SRect(2, 17, 6, 3, 2, Cube(5, 5, 0));
    SRect(2, 12, 11, 8, 2, Cube(1, 0, 0));
    SRect(2, 10, 16, 12, 1, Cube(3, 0, 0));
    // 3 remains: a dark puddle with bones
    for (int y = 26; y < 32; y++) for (int x = 4; x < 28; x++)
        if ((x - 16) * (x - 16) / 4 + (y - 29) * (y - 29) * 6 <= 36) S(3, x, y, Cube(2, 0, 0));
    SRect(3, 10, 28, 8, 1, Cube(5, 5, 4));
    SRect(3, 18, 29, 5, 1, Cube(5, 5, 4));
    // 4 health: white box, red cross
    SRect(4, 9, 18, 14, 14, Cube(5, 5, 5));
    SRect(4, 14, 20, 4, 10, Cube(5, 0, 0));
    SRect(4, 11, 23, 10, 4, Cube(5, 0, 0));
    // 5 shells: a crate of red cartridges
    SRect(5, 7, 24, 18, 8, Cube(2, 1, 0));
    for (int i = 0; i < 4; i++) { SRect(5, 9 + i * 4, 17, 3, 7, Cube(4, 0, 0)); SRect(5, 9 + i * 4, 22, 3, 2, Cube(5, 4, 1)); }
    // 6 fireball
    SDisc(6, 16, 16, 7, Cube(5, 2, 0));
    SDisc(6, 16, 16, 4, Cube(5, 5, 3));
}

// ------------------------------------------------------------------ the world
int Solid(float x, float y) {
    int ix = (int)x, iy = (int)y;
    if (x < 0 || y < 0 || ix >= MS || iy >= MS) return 1;
    return grid[iy][ix] != 0;
}

void AddMob(float x, float y, int kind) {
    if (nmobs >= MAXM) return;
    Mob *m = &mobs[nmobs++];
    m->x = x; m->y = y; m->vx = 0; m->vy = 0; m->kind = kind;
    m->alive = 1; m->alert = 0; m->dead = 0; m->hurt = 0;
    m->cool = RandFloat() + 0.5;
    m->hp = 1;
    if (kind == 0) m->hp = 30;
    if (kind == 1) m->hp = 20;
    if (kind == 2) m->hp = 120;
    if (kind <= 2) total++;
}

void LoadLevel(int n) {
    nmobs = 0; kills = 0; total = 0;
    for (int y = 0; y < MS; y++) {
        u8 *row = maps[n * MS + y];
        for (int x = 0; x < MS; x++) {
            int c = row[x];
            grid[y][x] = 0;
            if (c == '#') grid[y][x] = 1;
            if (c == 'B') grid[y][x] = 2;
            if (c == 'M') grid[y][x] = 3;
            if (c == 'D') grid[y][x] = 4;
            if (c == 'X') grid[y][x] = 5;
            if (c == 'P') { px = x + 0.5; py = y + 0.5; pa = 0; }
            if (c == 'h') AddMob(x + 0.5, y + 0.5, 0);
            if (c == 'w') AddMob(x + 0.5, y + 0.5, 1);
            if (c == 'b') AddMob(x + 0.5, y + 0.5, 2);
            if (c == '+') AddMob(x + 0.5, y + 0.5, 3);
            if (c == 'a') AddMob(x + 0.5, y + 0.5, 4);
        }
    }
    ceilC = n == 0 ? Cube(2, 2, 2) : n == 1 ? Cube(2, 1, 1) : Cube(1, 2, 2);
    floorC = n == 0 ? Cube(3, 2, 1) : n == 1 ? Cube(3, 2, 2) : Cube(2, 3, 3);
    u8 s[64];
    StrPrint(s, "Level %d: %s", n + 1, levelNames[n]);
    Msg(s);
}

void MoveP(float dx, float dy) {
    float r = 0.22;
    if (!Solid(px + dx + (dx > 0 ? r : -r), py)) px += dx;
    if (!Solid(px, py + dy + (dy > 0 ? r : -r))) py += dy;
}
void MoveM(Mob *m, float dx, float dy) {
    float r = 0.25;
    if (!Solid(m->x + dx + (dx > 0 ? r : -r), m->y)) m->x += dx;
    if (!Solid(m->x, m->y + dy + (dy > 0 ? r : -r))) m->y += dy;
}

int Sight(float x0, float y0, float x1, float y1) {
    float dx = x1 - x0, dy = y1 - y0;
    float d = Sqrt(dx * dx + dy * dy);
    int n = (int)(d * 6) + 1;
    for (int i = 1; i < n; i++) {
        float t = (float)i / n;
        if (Solid(x0 + dx * t, y0 + dy * t)) return 0;
    }
    return 1;
}

float WallDist(float ang) {
    float cx = Cos(ang), cy = Sin(ang);
    for (float d = 0.05; d < 30; d += 0.05) if (Solid(px + cx * d, py + cy * d)) return d;
    return 30;
}

// ------------------------------------------------------------------ fighting
void Damage(int d) {
    if (hp <= 0) return;
    hp -= d;
    hurtFlash = 0.35;
    Beep(160, 60);
    if (hp <= 0) { hp = 0; Play("T90 O3 E4 C4 <A2"); }
}

void Hurt(Mob *m, int dmg) {
    if (dmg < 3) dmg = 3;
    m->hp -= dmg;
    m->hurt = 0.12;
    m->alert = 1;
    if (m->hp <= 0 && m->alive) {
        m->alive = 0;
        m->dead = 1;
        kills++;
        score += m->kind == 2 ? 300 : m->kind == 1 ? 150 : 100;
        Beep(m->kind == 2 ? 50 : 80, 140);
    }
}

void Shoot() {
    if (shootCool > 0) return;
    if (ammo <= 0) { Beep(140, 40); shootCool = 0.35; Msg("out of shells"); return; }
    ammo--;
    shootCool = 0.7;
    flash = 0.1;
    Beep(70, 90);
    for (int p = 0; p < 7; p++) {
        float ang = pa + (RandFloat() - 0.5) * 0.14;
        float ca = Cos(ang), sa = Sin(ang);
        float bd = WallDist(ang);
        int best = -1;
        for (int i = 0; i < nmobs; i++) {
            Mob *m = &mobs[i];
            if (!m->alive || m->kind > 2) continue;
            float dx = m->x - px, dy = m->y - py;
            float along = dx * ca + dy * sa;
            if (along <= 0 || along >= bd) continue;
            float side = FAbs(dy * ca - dx * sa);
            float rad = m->kind == 2 ? 0.45 : 0.32;
            if (side < rad) { best = i; bd = along; }
        }
        if (best >= 0) Hurt(&mobs[best], 13 - (int)bd);
    }
    // the noise wakes everything that can see you
    for (int i = 0; i < nmobs; i++) {
        Mob *m = &mobs[i];
        if (m->alive && m->kind <= 2 && !m->alert && Sight(m->x, m->y, px, py)) m->alert = 1;
    }
}

void Use() {
    int cx = (int)(px + Cos(pa) * 1.1), cy = (int)(py + Sin(pa) * 1.1);
    if (cx < 0 || cy < 0 || cx >= MS || cy >= MS) return;
    if (grid[cy][cx] == 4) { grid[cy][cx] = 0; Beep(220, 50); Beep(330, 50); return; }
    if (grid[cy][cx] == 5) {
        level++;
        if (level < LEVELS) {
            Play("T160 O4 C8 E8 G8 >C4");
            LoadLevel(level);
        }
    }
}

void UpdateMobs(float dt) {
    for (int i = 0; i < nmobs; i++) {
        Mob *m = &mobs[i];
        if (m->hurt > 0) m->hurt -= dt;
        if (!m->alive) continue;
        float dx = px - m->x, dy = py - m->y;
        float d = Sqrt(dx * dx + dy * dy) + 0.0001;
        if (m->kind == 5) {
            m->x += m->vx * dt; m->y += m->vy * dt;
            if (Solid(m->x, m->y)) m->alive = 0;
            else if (d < 0.4) { m->alive = 0; Damage(10); }
            continue;
        }
        if (m->kind == 3 || m->kind == 4) {
            if (d < 0.6) {
                if (m->kind == 3 && hp < 100) { hp = Min(100, hp + 25); m->alive = 0; Msg("health +25"); Beep(660, 40); }
                if (m->kind == 4 && ammo < 50) { ammo = Min(50, ammo + 8); m->alive = 0; Msg("shells +8"); Beep(500, 40); }
            }
            continue;
        }
        if (hp <= 0) continue;
        if (!m->alert && d < 14 && Sight(m->x, m->y, px, py)) m->alert = 1;
        if (!m->alert) continue;
        m->cool -= dt;
        float speed = m->kind == 0 ? 1.3 : m->kind == 1 ? 1.6 : 0.9;
        float reach = m->kind == 1 ? 4.0 : m->kind == 2 ? 1.0 : 0.8;
        if (d > reach) MoveM(m, dx / d * speed * dt, dy / d * speed * dt);
        else if (m->kind == 1 && d < 2.5) MoveM(m, -dx / d * speed * dt, -dy / d * speed * dt);
        if (m->cool <= 0) {
            if (m->kind == 1) {
                if (d < 11 && Sight(m->x, m->y, px, py)) {
                    AddMob(m->x, m->y, 5);
                    Mob *f = &mobs[nmobs - 1];
                    f->vx = dx / d * 3.2; f->vy = dy / d * 3.2;
                    Beep(900, 25);
                }
                m->cool = 2.0;
            } else if (d <= reach + 0.2) {
                Damage(m->kind == 2 ? 15 : 6);
                m->cool = m->kind == 2 ? 1.4 : 1.0;
            }
        }
    }
}

// ------------------------------------------------------------------ drawing
void BufRect(int x, int y, int w, int h, int c) {
    for (int yy = Max(y, 0); yy < Min(y + h, H); yy++)
        for (int xx = Max(x, 0); xx < Min(x + w, W); xx++) buf[yy * W + xx] = c;
}
void BufDisc(int cx, int cy, int r, int c) {
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (dx * dx + dy * dy <= r * r) {
                int x = cx + dx, y = cy + dy;
                if (x >= 0 && y >= 0 && x < W && y < H) buf[y * W + x] = c;
            }
}

int SprOf(Mob *m) {
    if (!m->alive) return 3;
    if (m->kind == 3) return 4;
    if (m->kind == 4) return 5;
    if (m->kind == 5) return 6;
    return m->kind;
}

void DrawSprites(float dirx, float diry, float plx, float ply) {
    int n = 0;
    for (int i = 0; i < nmobs; i++) {
        Mob *m = &mobs[i];
        int vis = m->alive || (m->dead && m->kind != 1);
        if (!vis) continue;
        sdist[i] = (m->x - px) * (m->x - px) + (m->y - py) * (m->y - py);
        int j = n;
        while (j > 0 && sdist[order[j - 1]] < sdist[i]) { order[j] = order[j - 1]; j--; }
        order[j] = i;
        n++;
    }
    float inv = 1.0 / (plx * diry - dirx * ply);
    for (int k = 0; k < n; k++) {
        Mob *m = &mobs[order[k]];
        float sx = m->x - px, sy = m->y - py;
        float tx = inv * (diry * sx - dirx * sy);
        float ty = inv * (-ply * sx + plx * sy);
        if (ty <= 0.15) continue;
        int scx = (int)((W / 2) * (1 + tx / ty));
        float scale = 1.0;
        if (m->kind == 2 && m->alive) scale = 1.3;
        if (m->kind == 5) scale = 0.5;
        int size = (int)(H / ty * scale);
        if (size < 2) continue;
        int vy = H / 2 + (int)(H / ty * 0.5) - size;
        if (m->kind == 1 && m->alive) vy -= (int)(H / ty * (0.2 + 0.08 * Sin(Ticks() / 250.0 + m->x)));
        if (m->kind == 5) vy = H / 2 - size / 2;
        int x0 = scx - size / 2;
        int si = SprOf(m);
        int l = (int)(ty * 0.9);
        if (l > 7) l = 7;
        if (m->kind == 5) l = 0;
        int white = m->hurt > 0 && m->alive;
        int xa = Max(x0, 0), xb = Min(x0 + size, W), ya = Max(vy, 0), yb = Min(vy + size, H);
        for (int xs = xa; xs < xb; xs++) {
            if (ty >= zbuf[xs]) continue;
            int u = (xs - x0) * 32 / size;
            for (int ys = ya; ys < yb; ys++) {
                int c = spr[si][((ys - vy) * 32 / size) * 32 + u];
                if (c == 255) continue;
                buf[ys * W + xs] = white ? 231 : shade[l][c];
            }
        }
    }
}

void DrawGun() {
    int kick = flash > 0 ? 6 : 0;
    int gx = W / 2 - 14 + (int)(Sin(bob) * 5), gy = H - 44 + (int)(FAbs(Cos(bob)) * 3) + kick;
    if (flash > 0) { BufDisc(gx + 14, gy - 6, 10, Cube(5, 3, 0)); BufDisc(gx + 14, gy - 6, 6, Cube(5, 5, 3)); }
    BufRect(gx + 5, gy, 8, 44, Cube(1, 1, 1));
    BufRect(gx + 15, gy, 8, 44, Cube(1, 1, 1));
    BufRect(gx + 6, gy + 1, 2, 42, Cube(3, 3, 3));
    BufRect(gx + 16, gy + 1, 2, 42, Cube(3, 3, 3));
    BufRect(gx + 1, gy + 22, 26, 22, Cube(3, 1, 0));
    BufRect(gx + 3, gy + 25, 22, 3, Cube(4, 2, 1));
    BufRect(gx + 3, gy + 32, 22, 2, Cube(2, 1, 0));
    // crosshair
    buf[(H / 2) * W + W / 2] = Cube(5, 5, 0);
    buf[(H / 2) * W + W / 2 - 2] = Cube(5, 5, 0);
    buf[(H / 2) * W + W / 2 + 2] = Cube(5, 5, 0);
}

void DrawMap() {
    int s = 3, ox = 4, oy = 4;
    BufRect(ox - 1, oy - 1, MS * s + 2, MS * s + 2, Cube(0, 0, 0));
    for (int y = 0; y < MS; y++)
        for (int x = 0; x < MS; x++) {
            int g = grid[y][x];
            if (!g) continue;
            int c = g == 4 ? Cube(3, 2, 0) : g == 5 ? Cube(0, 5, 1) : Cube(2, 2, 2);
            BufRect(ox + x * s, oy + y * s, s, s, c);
        }
    for (int i = 0; i < nmobs; i++) {
        Mob *m = &mobs[i];
        if (!m->alive || m->kind > 2) continue;
        BufRect(ox + (int)(m->x * s) - 1, oy + (int)(m->y * s) - 1, 2, 2, Cube(5, 0, 0));
    }
    BufRect(ox + (int)(px * s) - 1, oy + (int)(py * s) - 1, 3, 3, Cube(5, 5, 0));
    BufRect(ox + (int)((px + Cos(pa)) * s), oy + (int)((py + Sin(pa)) * s), 1, 1, Cube(5, 5, 0));
}

void Render() {
    float dirx = Cos(pa), diry = Sin(pa);
    float plx = -diry * 0.66, ply = dirx * 0.66;
    // ceiling and floor fade toward the horizon
    for (int y = 0; y < H; y++) {
        int c;
        if (y < H / 2) c = shade[1 + y * 6 / (H / 2)][ceilC];
        else c = shade[1 + (H - 1 - y) * 6 / (H / 2)][floorC];
        MemSet(&buf[y * W], c, W);
    }
    for (int x = 0; x < W; x++) {
        float cam = 2.0 * x / W - 1;
        float rdx = dirx + plx * cam, rdy = diry + ply * cam;
        int mx = (int)px, my = (int)py;
        float ddx = rdx == 0 ? 1000000.0 : FAbs(1 / rdx);
        float ddy = rdy == 0 ? 1000000.0 : FAbs(1 / rdy);
        int sx = 1, sy = 1;
        float sdx = (mx + 1.0 - px) * ddx, sdy = (my + 1.0 - py) * ddy;
        if (rdx < 0) { sx = -1; sdx = (px - mx) * ddx; }
        if (rdy < 0) { sy = -1; sdy = (py - my) * ddy; }
        int side = 0, hit = 0, steps = 0;
        while (!hit && steps < 64) {
            if (sdx < sdy) { sdx += ddx; mx += sx; side = 0; }
            else { sdy += ddy; my += sy; side = 1; }
            if (mx < 0 || my < 0 || mx >= MS || my >= MS) hit = 1;
            else hit = grid[my][mx];
            steps++;
        }
        float dist = side == 0 ? sdx - ddx : sdy - ddy;
        if (dist < 0.05) dist = 0.05;
        zbuf[x] = dist;
        int lh = (int)(H / dist);
        int y0 = H / 2 - lh / 2;
        float wx = side == 0 ? py + dist * rdy : px + dist * rdx;
        wx -= Floor(wx);
        int tx = (int)(wx * 32);
        if ((side == 0 && rdx > 0) || (side == 1 && rdy < 0)) tx = 31 - tx;
        int t = hit - 1;
        if (t < 0 || t > 4) t = 0;
        int l = (int)(dist * 0.9) + side;
        if (l > 7) l = 7;
        if (t == 4) l = side;
        u8 *tc = &tex[t][0];
        u8 *sh = &shade[l][0];
        int ya = Max(y0, 0), yb = Min(y0 + lh, H);
        float step = 32.0 / lh;
        float tp = (ya - y0) * step;
        for (int y = ya; y < yb; y++) {
            buf[y * W + x] = sh[tc[((int)tp & 31) * 32 + tx]];
            tp += step;
        }
    }
    DrawSprites(dirx, diry, plx, ply);
    if (hp > 0) DrawGun();
    if (showMap) DrawMap();
}

void Present() {
    for (int y = 0; y < H; y++) {
        int o = y * W;
        for (int x = 0; x < W; x++) { int c = buf[o + x]; row2[x * 2] = c; row2[x * 2 + 1] = c; }
        MemCpy(&big[(y * 2) * VW], row2, VW);
        MemCpy(&big[(y * 2 + 1) * VW], row2, VW);
    }
    Blit(0, 0, big, VW, VH);
    if (hurtFlash > 0) for (int i = 0; i < 4; i++) Box(i, i, VW - 2 * i, VH - 2 * i, RED);
    if (msgTime > 0) {
        int w = TextW(msg, 2);
        Text((VW - w) / 2, 24, msg, YELLOW, 2);
    }
    if (hp <= 0) {
        Text((VW - TextW("YOU DIED", 5)) / 2, 110, "YOU DIED", RED, 5);
        Text((VW - TextW("Enter tries the level again, Esc quits", 1)) / 2, 170, "Enter tries the level again, Esc quits", WHITE, 1);
    }
    // status bar
    Rect(0, VH, VW, HUD, DKGRAY);
    Rect(0, VH, VW, 1, LTGRAY);
    u8 s[64];
    StrPrint(s, "HEALTH %d", hp);
    Text(8, VH + 4, s, hp > 50 ? LTGREEN : hp > 25 ? YELLOW : LTRED, 2);
    StrPrint(s, "SHELLS %d", ammo);
    Text(196, VH + 4, s, ammo > 5 ? WHITE : LTRED, 2);
    StrPrint(s, "LEVEL %d", level + 1);
    Text(376, VH + 4, s, LTCYAN, 2);
    StrPrint(s, "kills %d/%d   score %d   E opens doors and the exit   M map", kills, total, score);
    Text(8, VH + 22, s, LTGRAY, 1);
    Frame();
}

// ------------------------------------------------------------------ screens
void Title() {
    Play("T80 O3 D2 F4 E4 D2 <A2");
    while (1) {
        Clear(BLACK);
        for (int i = 0; i < 40; i++) Rect(RandInt(0, VW), RandInt(200, VH), 2, 2, i % 2 ? RED : ORANGE);
        Text((VW - TextW("DREAD", 8)) / 2, 60, "DREAD", RED, 8);
        Text((VW - TextW("the crypts under the ziggurat", 2)) / 2, 140, "the crypts under the ziggurat", ORANGE, 2);
        Text(88, 200, "W S or Up Down   walk      A D     strafe", LTGRAY, 1);
        Text(88, 214, "Left Right       turn      Space   shoot", LTGRAY, 1);
        Text(88, 228, "E   doors and the green exit      M   map", LTGRAY, 1);
        if ((Ticks() / 500) % 2) Text((VW - TextW("press Enter", 2)) / 2, 280, "press Enter", YELLOW, 2);
        Frame();
        int k = ScanKey();
        if (k == KEY_ESC) Exit();
        if (k == KEY_ENTER || k == ' ') return;
    }
}

void Victory() {
    Play("T140 O4 C8 E8 G8 >C4 <G8 >C2");
    while (1) {
        Clear(BLACK);
        Text((VW - TextW("YOU ESCAPED", 5)) / 2, 90, "YOU ESCAPED", LTGREEN, 5);
        u8 s[64];
        StrPrint(s, "score %d", score);
        Text((VW - TextW(s, 3)) / 2, 160, s, YELLOW, 3);
        Text((VW - TextW("Enter plays again, Esc quits", 1)) / 2, 230, "Enter plays again, Esc quits", WHITE, 1);
        Frame();
        int k = ScanKey();
        if (k == KEY_ESC) Exit();
        if (k == KEY_ENTER) return;
    }
}

// ------------------------------------------------------------------ main loop
Window("Dread", VW, VH + HUD);
InitShade();
MakeTextures();
MakeSprites();
while (1) {
    Title();
    level = 0; score = 0; hp = 100; ammo = 20;
    LoadLevel(0);
    int last = Ticks();
    while (level < LEVELS) {
        int k;
        while ((k = ScanKey())) {
            if (k == KEY_ESC) Exit();
            if (k == 'm' || k == 'M') showMap = !showMap;
            if (hp > 0 && (k == 'e' || k == 'E')) Use();
            if (hp > 0 && k == ' ') Shoot();          // a quick tap always fires
            if (hp <= 0 && k == KEY_ENTER) { hp = 100; ammo = Max(ammo, 20); score = Max(0, score - 200); LoadLevel(level); }
        }
        if (level >= LEVELS) break;
        int now = Ticks();
        float dt = (now - last) / 1000.0;
        last = now;
        if (dt > 0.05) dt = 0.05;
        if (hp > 0) {
            float turn = 2.6 * dt, speed = 3.2 * dt;
            if (KeyDown(KEY_LEFT)) pa -= turn;
            if (KeyDown(KEY_RIGHT)) pa += turn;
            float fx = Cos(pa), fy = Sin(pa), mvx = 0, mvy = 0;
            if (KeyDown('w') || KeyDown(KEY_UP)) { mvx += fx; mvy += fy; }
            if (KeyDown('s') || KeyDown(KEY_DOWN)) { mvx -= fx; mvy -= fy; }
            if (KeyDown('a')) { mvx += fy; mvy -= fx; }
            if (KeyDown('d')) { mvx -= fy; mvy += fx; }
            if (mvx != 0 || mvy != 0) { MoveP(mvx * speed, mvy * speed); bob += dt * 9; }
            if (KeyDown(' ') || KeyDown(KEY_CTRL) || (MouseBtn() & 1)) Shoot();
        }
        if (shootCool > 0) shootCool -= dt;
        if (flash > 0) flash -= dt;
        if (hurtFlash > 0) hurtFlash -= dt;
        if (msgTime > 0) msgTime -= dt;
        UpdateMobs(dt);
        Render();
        Present();
    }
    Victory();
}
