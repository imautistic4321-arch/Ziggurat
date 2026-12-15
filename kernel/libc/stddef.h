// libc/ - just enough of the C library headers for stb_image (image.c) inside the kernel
#pragma once
typedef unsigned long long size_t;
typedef long long ptrdiff_t;
#ifndef NULL
#define NULL ((void *)0)
#endif
