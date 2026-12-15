// Lantern - survival horror: keep your light alive, fix the radio, live to see the rescue
// icon for the game menu:
//@ 0000000000000000
//@ 0000000880000000
//@ 0000008008000000
//@ 0000088888800000
//@ 00008eeeeee80000
//@ 00008ee66ee80000
//@ 00008e6666e80000
//@ 00008e6666e80000
//@ 00008ee66ee80000
//@ 00008eeeeee80000
//@ 0000088888800000
//@ 0000000000000000
//@ 0f0f000000000000
//@ 0000000000000f0f
//@ 0000000000000000
//@ 0000000000000000
//
// You wake by a dying campfire in a forest that is not on any map. Something lives
// in the dark between the trees. The radio tower could call for help, but someone
// took it apart and hid the pieces. Find them, fix the tower, and stay alive until
// the rescue comes at dawn.
//
//   WASD move        Shift run          mouse aim
//   left click  swing the axe (also chops wood from trees)
//   right click focus the lantern beam: it burns them, but eats fuel
//   Q lantern on/off     E use / pick up     F throw a flare
//   R refuel lantern     H eat     B salve     C craft     M map
//   Esc pause            F3 frames per second
//
// The game, file by file:
//   art.cl     the atlas tiles and palette (made by tools/lantern_art.py)
//   state.cl   constants and everything a game remembers
//   engine.cl  palette ramps, the atlas, drawing, light and shadow
//   world.cl   making a forest
//   actors.cl  you, the monsters, items, the night
//   render.cl  the scene in depth order, roofs, glowing things
//   ui.cl      HUD, menus, screens, keys
// Art: Kenney (www.kenney.nl), Tiny Town and Tiny Dungeon, CC0 - see LICENSE.txt.

#include "art.cl"
#include "state.cl"
#include "engine.cl"
#include "world.cl"
#include "actors.cl"
#include "render.cl"
#include "ui.cl"

void main() {
    Window("LANTERN", 640, 480);
    Seed(Ticks());
    Init();
    TitleSetup();
    fpsTick = Ticks();
    while (running) {
        int k = ScanKey();
        while (k) {
            HandleKey(k);
            k = ScanKey();
        }
        if (state == 0) {
            frameN++;
            gmin = 60;
            float a = frameN * 0.004;
            UpdateCam(startTX * 16 + 8 + Cos(a) * 30, startTY * 16 + 8 + Sin(a) * 20);
            for (int i = 0; i < nm; i++) {
                float ang = Atan2(mY[i] - startTY * 16, mX[i] - startTX * 16) + 0.002;
                mX[i] = startTX * 16 + 8 + Cos(ang) * 84;
                mY[i] = startTY * 16 + 14 + Sin(ang) * 64;
                mAng[i] = ang + 1.57;
            }
            if (nf > 0) fLife[0] = 3600;
            UpdateThings();
            RenderWorld(1);
            if (overlay == 4) DrawHelpPicture(); else DrawTitlePicture();
            Blit(0, 0, scr, 640, 480);
            if (overlay == 4) DrawHelpText(); else DrawTitleText();
        } else if (state == 1) {
            if (overlay == 0) Update();
            else frameN++;
            if (hurtT > 0 && !rampHurt) SetRamps(1);
            if (hurtT == 0 && rampHurt) SetRamps(0);
            UpdateCam(px, py - 8);
            RenderWorld(0);
            HudPicture();
            if (overlay == 1) DrawCraftPicture();
            else if (overlay == 2) DrawNotePicture();
            else if (overlay == 3) DrawMapPicture();
            else if (overlay == 4) DrawHelpPicture();
            else if (overlay == 5) Panel(110, 95, 100, 40);
            Blit(0, 0, scr, 640, 480);
            HudText();
            if (overlay == 1) DrawCraftText();
            else if (overlay == 2) DrawNote();
            else if (overlay == 3) DrawMapText();
            else if (overlay == 4) DrawHelpText();
            else if (overlay == 5) {
                TS(160 - TW("PAUSED", 2) / 2, 100, "PAUSED", Full(cWhite), 2);
                TS(124, 116, "Esc  go on", Full(cStone), 1);
                TS(124, 124, "Q    give up", Full(cStone), 1);
            }
        } else {
            frameN++;
            if (rampHurt) SetRamps(0);
            UpdateCam(px, py - 8);
            RenderWorld(0);
            DrawEndPicture();
            Blit(0, 0, scr, 640, 480);
            DrawEndText();
        }
        Frame();
        fpsCount++;
        if (Ticks() - fpsTick >= 1000) {
            fps = fpsCount;
            fpsCount = 0;
            fpsTick = Ticks();
            if (showFps) DebugLog(StrFmt("LANTERN fps %d", fps));
        }
    }
    Silence();
    PaletteReset();
    Exit();
}

main();
