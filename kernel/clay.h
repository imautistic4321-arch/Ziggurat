// clay.h - internals shared by the Clay compiler (clay.c) and its built-in
// function library (clay_lib.c).
#pragma once
#include "kernel.h"

enum { TY_VOID, TY_INT, TY_FLOAT, TY_PTR, TY_ARRAY, TY_STRUCT };

typedef struct Type Type;
typedef struct StructDef StructDef;

struct Type {
    int kind;
    int size, align;
    bool uns;
    bool is_static;          // one of the built-in types (lives forever)
    Type *base;              // pointer target / array element
    int len;                 // array length (-1 = not known yet)
    StructDef *st;
    Type *ptr_cache;
    bool is_str;             // C++ std::string (a u8* with value semantics)
};

typedef struct {
    char name[48];
    Type *type;
    int offset;
} Field;

struct StructDef {
    char name[48];
    Field *fields;
    int nfields, cap;
    int size, align;
    bool complete;
    bool is_union;
};

// Built-in functions receive their arguments as 8-byte values. a[n-1] is the
// first argument, a[0] the last (that is how they sit on the stack).
typedef i64 (*BiFn)(i64 *a, int n);
#define ARG(i)  (a[n - 1 - (i)])
#define FARG(i) (bits_to_f(a[n - 1 - (i)]))
#define SARG(i) ((const char *)a[n - 1 - (i)])

typedef struct {
    const char *name;
    BiFn fn;
    char ret;                // v i f s p
    const char *params;      // i f s p a, '|' starts optional ones, '.' = any number more
    const char *help;
} Builtin;

typedef struct {
    const char *name;
    i64 i;
    double f;
    bool isf;
} BiConst;

extern const Builtin clay_builtins[];
extern const int clay_nbuiltins;
extern const BiConst clay_consts[];
extern const int clay_nconsts;

static inline double bits_to_f(i64 v) { union { i64 i; double d; } u = { v }; return u.d; }
static inline i64 f_to_bits(double d) { union { double d; i64 i; } u = { d }; return u.i; }

// asm.c
typedef struct {
    void *user;
    // names that are not labels: 1 data address, 2 something to call (value is a
    // pointer cell holding the target), 3 a plain constant. 0 = unknown.
    int (*resolve)(void *user, const char *name, u64 *value);
    int entry;                 // offset of main / _start
} AsmEnv;
int asm_assemble(const char *src, int len, const char *file, int line0, AsmEnv *env, u8 **out, char *err, int errcap);

// clay_lib.c
void clay_lib_init(void);
Window *clay_window(void);           // the running task's drawing window (created on demand)
const char *clay_type_name(char c);
void clay_help(const char *topic);
