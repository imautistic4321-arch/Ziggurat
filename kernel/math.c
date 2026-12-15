// math.c - the floating point math Clay programs need, plus a random generator.
#include "kernel.h"

#define PI 3.14159265358979323846

double k_sqrt(double x) {
    double r;
    __asm__("sqrtsd %1, %0" : "=x"(r) : "x"(x));
    return r;
}

double k_fabs(double x) { return x < 0 ? -x : x; }

double k_floor(double x) {
    if (x >= 9.2e18 || x <= -9.2e18 || x != x) return x;
    i64 i = (i64)x;
    if ((double)i > x) i--;
    return (double)i;
}

double k_ceil(double x) {
    double f = k_floor(x);
    return f < x ? f + 1 : f;
}

double k_fmod(double x, double y) {
    if (y == 0) return 0;
    double q = x / y;
    q = q < 0 ? k_ceil(q) : k_floor(q);
    return x - q * y;
}

// sin on [-pi/4, pi/4] and cos on the same range, Taylor to x^13
static double sin_k(double x) {
    double x2 = x * x;
    return x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72 * (1 - x2 / 110 * (1 - x2 / 156))))));
}

static double cos_k(double x) {
    double x2 = x * x;
    return 1 - x2 / 2 * (1 - x2 / 12 * (1 - x2 / 30 * (1 - x2 / 56 * (1 - x2 / 90 * (1 - x2 / 132)))));
}

double k_sin(double x) {
    if (x != x) return x;
    double q = k_floor(x / (PI / 2) + 0.5);
    double r = x - q * (PI / 2);
    int quad = (int)((i64)q & 3);
    switch (quad) {
    case 0: return sin_k(r);
    case 1: return cos_k(r);
    case 2: return -sin_k(r);
    default: return -cos_k(r);
    }
}

double k_cos(double x) { return k_sin(x + PI / 2); }

double k_tan(double x) {
    double c = k_cos(x);
    return c == 0 ? 1e300 : k_sin(x) / c;
}

double k_atan(double x) {
    bool neg = x < 0;
    if (neg) x = -x;
    bool inv = x > 1;
    if (inv) x = 1 / x;
    // reduce further: atan(x) = atan(c) + atan((x - c) / (1 + x c)) with c = 0.5
    double off = 0;
    if (x > 0.4) {
        off = 0.46364760900080611621;   // atan(0.5)
        x = (x - 0.5) / (1 + x * 0.5);
    }
    double x2 = x * x, term = x, sum = 0;
    for (int i = 0; i < 24; i++) {
        sum += term / (2 * i + 1);
        term *= -x2;
    }
    double r = sum + off;
    if (inv) r = PI / 2 - r;
    return neg ? -r : r;
}

double k_atan2(double y, double x) {
    if (x > 0) return k_atan(y / x);
    if (x < 0) return y >= 0 ? k_atan(y / x) + PI : k_atan(y / x) - PI;
    if (y > 0) return PI / 2;
    if (y < 0) return -PI / 2;
    return 0;
}

double k_exp(double x) {
    if (x > 709) return 1e308;
    if (x < -745) return 0;
    // e^x = 2^k * e^r, r in [-ln2/2, ln2/2]
    double ln2 = 0.69314718055994530942;
    double k = k_floor(x / ln2 + 0.5);
    double r = x - k * ln2;
    double sum = 1, term = 1;
    for (int i = 1; i < 20; i++) {
        term *= r / i;
        sum += term;
    }
    i64 ki = (i64)k;
    while (ki > 0) { sum *= 2; ki--; }
    while (ki < 0) { sum /= 2; ki++; }
    return sum;
}

double k_log(double x) {
    if (x <= 0) return -1e308;
    // x = m * 2^e with m in [1, 2)
    union { double d; u64 u; } b = { x };
    int e = (int)((b.u >> 52) & 0x7FF) - 1023;
    b.u = (b.u & 0x000FFFFFFFFFFFFFull) | 0x3FF0000000000000ull;
    double m = b.d;
    if (m > 1.41421356) { m /= 2; e++; }
    // ln(m) = 2 atanh((m-1)/(m+1))
    double s = (m - 1) / (m + 1), s2 = s * s, term = s, sum = 0;
    for (int i = 0; i < 30; i++) {
        sum += term / (2 * i + 1);
        term *= s2;
    }
    return 2 * sum + e * 0.69314718055994530942;
}

double k_pow(double x, double y) {
    if (y == 0) return 1;
    if (x == 0) return 0;
    double yi = k_floor(y);
    if (yi == y && yi > -1e9 && yi < 1e9) {
        i64 n = (i64)yi;
        bool inv = n < 0;
        if (inv) n = -n;
        double r = 1, b = x;
        while (n) {
            if (n & 1) r *= b;
            b *= b;
            n >>= 1;
        }
        return inv ? 1 / r : r;
    }
    if (x < 0) return 0;
    return k_exp(y * k_log(x));
}

// xorshift64*
static u64 rng_state = 0x9E3779B97F4A7C15ull;

u64 k_rand(void) {
    u64 x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 0x2545F4914F6CDD1Dull;
}

void k_srand(u64 seed) {
    rng_state = seed ? seed : 0x9E3779B97F4A7C15ull;
}
