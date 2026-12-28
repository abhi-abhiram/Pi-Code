// Terminal engine: bytes in, grid of cells out. No I/O, no threads.
#pragma once
#include <stddef.h>
#include <stdint.h>

enum { A_BOLD = 1, A_DIM = 2, A_ITALIC = 4, A_UNDER = 8, A_INVERSE = 16, A_HIDDEN = 32, A_STRIKE = 64 };

enum {  // mode bits, shared with Kotlin
    M_APPCUR = 1, M_PASTE = 2, M_MOUSE = 4, M_SGRMOUSE = 8, M_ALT = 16,
    M_WRAP = 32, M_INSERT = 64, M_CURSOR = 128, M_LNM = 256
};

// Colour: 0 = default, 1<<24 | index, 2<<24 | rgb
typedef struct {
    uint32_t cp, mark, fg, bg;  // cp 0 = blank; mark = one combining character
    uint8_t at, w;              // w: 1 normal, 2 wide, 0 right half of a wide cell
} Cell;

typedef struct { Cell *c; int n; int wrap; } Line;  // wrap: continues on the next line

typedef struct { int x, y, pend, origin, g[2], gl; Cell pen; } Cursor;

typedef struct {
    int rows, cols;
    Line *main, *alt, *scr;       // scr points at whichever is shown
    Line *hist; int hcap, hn, hhead;
    uint32_t dropped;             // history lines discarded so far
    Cursor cur, saved[2];         // saved[0] main, saved[1] alt
    int top, bot, mode, curstyle;
    uint8_t *tabs;
    uint32_t lastcp;
    // parser
    int st; char inter, priv;
    int par[32], np; uint32_t sub; // sub: bit i set if par[i] was joined by ':'
    uint32_t u; int un; uint32_t umin;
    char osc[256]; int oscn;
    // replies for the program (cursor reports etc.)
    char out[1024]; int outn;
} Term;

Term *term_new(int rows, int cols, int history);
void term_free(Term *t);
void term_feed(Term *t, const uint8_t *b, size_t n);
void term_resize(Term *t, int rows, int cols);
Line *term_line(Term *t, int i);  // 0..hn-1 history, then the screen; NULL if outside
uint32_t term_rgb(uint32_t colour, uint32_t dflt);

extern uint32_t term_palette[18];  // 16 ANSI colours, then default text and background (ARGB)
#define T_FG term_palette[16]
#define T_BG term_palette[17]
