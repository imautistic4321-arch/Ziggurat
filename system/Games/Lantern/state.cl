// state.cl - Lantern's constants and everything a game remembers

#define MW 128
#define MH 128
#define WPX 2048
#define VW 320
#define VH 240
#define LGW 80
#define LGH 60
#define NCELL 4800
#define LEVELS 7

// ground and objects, one per 16x16 tile
#define T_GRASS 0
#define T_PATH 1
#define T_TREE 2
#define T_GRAVEL 3
#define T_WATER 4
#define T_FLOOR 5
#define T_FLOOR2 6
#define T_WALL 7
#define T_WALL2 8
#define T_DOOR 9
#define T_DOOR2 10
#define T_BUSH 11
#define T_PICKED 12
#define T_TOWER 13
#define T_GRAVE 14
#define NT 15
u8 sol[NT] = { 0, 0, 1, 0, 1, 0, 0, 1, 1, 0, 0, 0, 0, 1, 1 };
u8 opq[NT] = { 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0 };

#define MAXM 40
#define MAXI 220
#define MAXF 16
#define MAXQ 12
#define MAXP 220
#define MAXD 700

#define K_SHADE 0
#define K_CRAWL 1
#define K_WAIL 2

#define I_WOOD 0
#define I_CLOTH 1
#define I_FUEL 2
#define I_FOOD 3
#define I_BAND 4
#define I_FLARE 5
#define I_PART 6
#define I_NOTE 7

// colors that glow: they are not lit, they are light (palette 240..255)
#define E_FIRE 240
#define E_ORANGE 241
#define E_EMBER 242
#define E_EYE 243
#define E_REDEYE 244
#define E_BEAM 245
#define E_SMOKE 246
#define E_BLOOD 247
#define E_SPARK 248
#define E_LAMP 249
#define E_YELEYE 250
#define E_TOWER 251
#define E_PALE 252
#define E_STATIC1 253
#define E_STATIC2 254
#define E_SHADOW 255

// the world
u8 map[16384];
u8 tvar[16384];
u8 bid[16384];         // which building a tile belongs to, plus one (0: outside)
u8 seen[16384];

// pictures
u8 *atlasM;            // the atlas as palette entries (255: see-through)
u8 *matbuf;            // the view, before light
u8 *scr;               // the screen, 640x480
u8 *mapImg;
int cOutline; int cDark; int cWhite; int cRed; int cYellow; int cOrange; int cGreen; int cCyan;
int cWood; int cWoodD; int cStone; int cStoneD; int cBlue;

int camX; int camY;
int frameN;
int state;             // 0 title, 1 playing, 2 dead, 3 rescued
int overlay;           // 0 none, 1 craft, 2 note, 3 map, 4 help, 5 paused
int running = 1;
int showFps;
int fps; int fpsCount; int fpsTick;
int rampHurt;

// you
float px; float py; float face;
float hp; float sta; float food; float warm; float mind; float fuel;
int lanternOn; int focus; int swingT; int swingCd; int hurtT; int shakeT; int stepT; int moving;
int noise;
int invWood; int invCloth; int invFuel; int invFood; int invBand; int invFlare;
int parts; int notesFound; int noteOpen;
int repairT; int radioFixed;
float gmin; int dayN; int kills; int itemsGot; int playFrames;
int spawnT; float nearShade;
int wasNight;
u8 prompt[96];

// monsters, things on the ground, fires, flares, sparks
float mX[MAXM]; float mY[MAXM]; float mHP[MAXM]; float mAng[MAXM];
int mK[MAXM]; int mSt[MAXM]; int mTimer[MAXM]; int mCd[MAXM]; int mFl[MAXM]; int mSide[MAXM];
int nm;
int iX[MAXI]; int iY[MAXI]; int iK[MAXI]; int iN[MAXI];
int ni;
float fX[MAXF]; float fY[MAXF]; int fLife[MAXF];
int nf;
float qX[MAXQ]; float qY[MAXQ]; float qVX[MAXQ]; float qVY[MAXQ]; int qLife[MAXQ];
int nq;
float pX[MAXP]; float pY[MAXP]; float pVX[MAXP]; float pVY[MAXP]; int pLife[MAXP]; int pCol[MAXP];
int np;
int halX[4]; int halY[4]; int halT[4];

u8 msgs[256];
int msgT[4];

// light
u8 lsrc[NCELL];
u8 lbl[NCELL];
u8 vig[NCELL];
int lraw[NCELL];
int bay[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
float sinT[360];
float cosT[360];

// paths for the monsters
int fdist[16384];
int fstamp[16384];
int fq[16384];
int fid;
int ndx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
int ndy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
float fdx; float fdy;
float rx; float ry;

// buildings
int bX[8]; int bY[8]; int bW[8]; int bH[8]; int bStone[8];
int nb;
int doorX; int doorY;
int towerTX; int towerTY;
int towerX; int towerY;
int startTX; int startTY;

// what is drawn, sorted by where its feet are
int dk[MAXD]; int di[MAXD]; int dy_[MAXD];
int nd;

u8 *partNames[3] = { "radio antenna", "power cell", "transmitter valve" };
u8 *itemNames[8] = { "wood", "cloth", "a fuel barrel", "mushrooms", "a salve", "a flare", "a radio part", "a note" };
int itemTile[8] = { A_LOG, A_SACK, A_BARREL, A_SHROOMS, A_SALVE, A_TORCH, A_ROD, A_NOTE };
int partTile[3] = { A_ROD, A_DIAL, A_GEM };
u8 *notes[35] = {
    "STATION LOG, DAY 1",
    "The radio tower works. Odd readings from",
    "the trees after dark. Vale says animals.",
    "We keep the floodlights burning all night.",
    "",
    "STATION LOG, DAY 4",
    "Something stood at the edge of the light",
    "for an hour. Tall. Very still. When the",
    "generator coughed, it came closer.",
    "",
    "TO WHOEVER FINDS THIS",
    "They hate bright light. A lantern only holds",
    "them off. FOCUS the beam (right mouse) and",
    "they burn. Fire and flares keep them away.",
    "",
    "VALE'S JOURNAL",
    "I took the radio apart so nobody would call",
    "anyone here. Antenna, power cell, valve.",
    "I hid them in the cabins. Forgive me.",
    "",
    "SCRAWLED ON A WALL",
    "DO NOT TURN YOUR BACK ON THEM",
    "they only come in when you look away",
    "they wait at the edge of the light",
    "",
    "SUPPLY LIST",
    "Fuel barrels in the sheds. Cloth and wood make",
    "fires and flares (C). Eat when you can.",
    "The cold at night kills slower than they do.",
    "",
    "LAST ENTRY",
    "I hear them inside my head now. The dark",
    "talks. When your mind goes, the pale ones",
    "walk through walls. Stay in the light.",
    "",
};
u8 *helpLines[16] = {
    "WASD move, Shift run (it makes noise), mouse aims.",
    "Left click: axe. It also chops wood from trees.",
    "Right click: focus the lantern. The beam burns them,",
    "  but drinks fuel. Q turns the lantern off to hide.",
    "F flare, E use / pick up, R refuel, H eat, B salve.",
    "C craft: campfires, salves, flares. M map.",
    "",
    "Shades come at night. They wait at the edge of your",
    "light and strike when you look away. Face them.",
    "Fire and flares keep them back. Dawn burns them.",
    "Spiders nest in the buildings. Darkness eats your",
    "mind, and a broken mind sees pale things.",
    "",
    "Find the antenna, power cell and valve, fix the radio",
    "tower, then live until dawn.",
    "Esc closes this.",
};
