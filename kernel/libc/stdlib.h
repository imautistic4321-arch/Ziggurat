#pragma once
#include <stddef.h>
static inline int abs(int v) { return v < 0 ? -v : v; }
long long strtoll(const char *s, const char **end, int base);
static inline long strtol(const char *s, char **end, int base) { return (long)strtoll(s, (const char **)end, base); }
