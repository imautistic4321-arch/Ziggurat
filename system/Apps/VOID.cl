// VOID - Cybernetic System Monitor

int particlesX[80];
int particlesY[80];
int particlesSpeed[80];

int frameCount = 0;
int fps = 0;
int lastTime = 0;
int tick = 0;

void Initialize()
{
    Seed(Ticks());

    for (int i = 0; i < 80; i++)
    {
        particlesX[i] = RandInt(0, 639);
        particlesY[i] = RandInt(0, 479);
        particlesSpeed[i] = RandInt(1, 4);
    }
}

void DrawParticles()
{
    for (int i = 0; i < 80; i++)
    {
        Pixel(particlesX[i], particlesY[i], DKGRAY);

        particlesY[i] += particlesSpeed[i];

        if (particlesY[i] > 479)
        {
            particlesY[i] = 0;
            particlesX[i] = RandInt(0, 639);
        }
    }
}

void DrawInterface()
{
    Clear(BLACK);

    DrawParticles();

    Rect(10, 10, 620, 460, GREEN);

    Text(25, 20, "VOID // SYSTEM MONITOR", LTCYAN, 2);

    Line(20, 48, 620, 48, GREEN);

    Text(25, 65, "SYSTEM STATUS", GREEN, 1);
    Text(25, 85, "ONLINE", LTGREEN, 2);

    Text(25, 130, "PROCESSOR", GREEN, 1);
    Text(25, 150, "x86_64 ARCHITECTURE", WHITE, 1);

    Text(25, 190, "MEMORY", GREEN, 1);

    Text(25, 230, "SYSTEM UPTIME", GREEN, 1);
    Text(25, 250, StrFmt("%d SECONDS", Uptime()), WHITE, 1);

    Text(25, 300, "SYSTEM VERSION", GREEN, 1);
    Text(25, 320, Version(), WHITE, 1);

    Text(25, 400, "[ ESC ] EXIT", LTGREEN, 1);

    Line(20, 380, 620, 380, GREEN);

    Text(25, 435, "VOID OPERATING ENVIRONMENT", DKGRAY, 1);
}

void main()
{
    Window("VOID // SYSTEM MONITOR", 640, 480);

    Initialize();

    while (1)
    {
        DrawInterface();

        if (ScanKey() == KEY_ESC)
            break;

        Frame();
    }
}

main();