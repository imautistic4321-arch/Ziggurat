#pragma once
double k_pow(double x, double y);
static inline double pow(double x, double y) { return k_pow(x, y); }
static inline double ldexp(double x, int e) {
    while (e > 0) { x *= 2.0; e--; }
    while (e < 0) { x *= 0.5; e++; }
    return x;
}
