#include "term.h"
#include "width.h"
#include <stdlib.h>
#include <string.h>

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(v, lo, hi) MAX(lo, MIN(v, hi))

enum { GROUND, ESC, ESC_INT, CSI, CSI_IGN, OSC, OSC_ESC, STR, STR_ESC };

static void *xcalloc(size_t n, size_t s) {
    void *p = calloc(n ? n : 1, s);
    if (!p) abort();
    return p;
}

// ---------- character width ----------
static int in_table(const uint32_t (*r)[2], int n, uint32_t c) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (c < r[m][0]) hi = m - 1;
        else if (c > r[m][1]) lo = m + 1;
        else return 1;
    }
    return 0;
}

static int width(uint32_t c) {
    if (c < 0x300) return 1;
    if (in_table(zero_w, sizeof zero_w / sizeof *zero_w, c)) return 0;
    return in_table(wide_w, sizeof wide_w / sizeof *wide_w, c) ? 2 : 1;
}

// ---------- lines ----------
static Cell blank(const Term *t) {  // erased cells keep the current background
    Cell c = {0};
    c.bg = t->cur.pen.bg;
    c.w = 1;
    return c;
}

static void fill(Cell *c, int n, Cell v) { while (n-- > 0) *c++ = v; }

static Line line_new(int cols) {
    Line l = { xcalloc(cols, sizeof(Cell)), cols, 0 };
    Cell z = {0};
    z.w = 1;
    fill(l.c, cols, z);
    return l;
}

static int cell_empty(const Cell *c) { return !c->cp && !c->bg && !(c->at & (A_INVERSE | A_UNDER)) && c->w == 1; }

static int used(const Line *l) {
    int n = l->n;
    while (n > 0 && cell_empty(&l->c[n - 1])) n--;
    return n;
}

static void hist_push(Term *t, Line l) {  // takes ownership
    if (t->hcap == 0) { free(l.c); t->dropped++; return; }
    int n = l.wrap ? l.n : used(&l);
    Cell *c = realloc(l.c, MAX(n, 1) * sizeof(Cell));
    if (c) l.c = c;
    l.n = n;
    if (t->hn == t->hcap) {
        free(t->hist[t->hhead].c);
        t->hist[t->hhead] = l;
        t->hhead = (t->hhead + 1) % t->hcap;
        t->dropped++;
    } else {
        t->hist[(t->hhead + t->hn++) % t->hcap] = l;
    }
}

static void hist_clear(Term *t) {
    for (int i = 0; i < t->hn; i++) free(t->hist[(t->hhead + i) % t->hcap].c);
    t->dropped += t->hn;
    t->hn = t->hhead = 0;
}

Line *term_line(Term *t, int i) {
    if (i < 0 || i >= t->hn + t->rows) return NULL;
    return i < t->hn ? &t->hist[(t->hhead + i) % t->hcap] : &t->scr[i - t->hn];
}

// ---------- lifecycle ----------
static void tabs_reset(Term *t) {
    free(t->tabs);
    t->tabs = xcalloc(t->cols, 1);
    for (int i = 8; i < t->cols; i += 8) t->tabs[i] = 1;
}

static Line *screen_new(int rows, int cols) {
    Line *s = xcalloc(rows, sizeof(Line));
    for (int i = 0; i < rows; i++) s[i] = line_new(cols);
    return s;
}

static void screen_free(Line *s, int rows) {
    for (int i = 0; i < rows; i++) free(s[i].c);
    free(s);
}

static void soft_reset(Term *t) {
    memset(&t->cur.pen, 0, sizeof(Cell));
    t->cur.pen.w = 1;
    t->cur.g[0] = t->cur.g[1] = 'B';
    t->cur.gl = t->cur.origin = t->cur.pend = 0;
    t->mode = (t->mode & M_ALT) | M_WRAP | M_CURSOR;
    t->top = 0;
    t->bot = t->rows - 1;
    t->curstyle = 0;
    t->saved[0] = t->saved[1] = t->cur;
    t->saved[0].x = t->saved[0].y = t->saved[1].x = t->saved[1].y = 0;
}

Term *term_new(int rows, int cols, int history) {
    Term *t = xcalloc(1, sizeof *t);
    t->rows = MAX(rows, 1);
    t->cols = MAX(cols, 2);
    t->hcap = MAX(history, 0);
    t->hist = xcalloc(t->hcap, sizeof(Line));
    t->main = t->scr = screen_new(t->rows, t->cols);
    t->alt = screen_new(t->rows, t->cols);
    tabs_reset(t);
    soft_reset(t);
    return t;
}

void term_free(Term *t) {
    hist_clear(t);
    screen_free(t->main, t->rows);
    screen_free(t->alt, t->rows);
    free(t->hist);
    free(t->tabs);
    free(t);
}

// ---------- resize, re-wrapping long lines on the main screen ----------
typedef struct { Line *v; int n, cap; } Lines;

static Line *lines_add(Lines *o, int cols) {
    if (o->n == o->cap) {
        o->cap = o->cap ? o->cap * 2 : 64;
        o->v = realloc(o->v, o->cap * sizeof(Line));
        if (!o->v) abort();
    }
    o->v[o->n] = line_new(cols);
    return &o->v[o->n++];
}

static void reflow(Term *t, int rows, int cols, Cursor *cur) {
    int last = cur->y;
    for (int i = t->rows - 1; i > last; i--)
        if (used(&t->main[i])) { last = i; break; }

    Lines o = {0};
    int x = 0, cy = -1, cx = 0, cont = 0;
    Line *dst = NULL;
    int want = cur->x + (cur->pend ? 1 : 0);
    int total = t->hn + last + 1;
    for (int i = 0; i < total; i++) {
        Line *src = i < t->hn ? &t->hist[(t->hhead + i) % t->hcap] : &t->main[i - t->hn];
        int here = i == t->hn + cur->y;
        int n = src->wrap ? src->n : used(src);
        // A wide character that didn't fit leaves one blank at the end of a wrapped line.
        if (src->wrap && n > 1 && cell_empty(&src->c[n - 1])) n--;
        if (!cont) { dst = lines_add(&o, cols); x = 0; }
        for (int k = 0; k < n; k++) {
            Cell c = src->c[k];
            if (c.w == 0) {
                if (here && k == want) { cy = o.n - 1; cx = MAX(x - 1, 0); }
                continue;
            }
            if (x + c.w > cols) { dst->wrap = 1; dst = lines_add(&o, cols); x = 0; }
            if (here && k == want) { cy = o.n - 1; cx = x; }
            dst->c[x] = c;
            if (c.w == 2) { Cell r = c; r.cp = r.mark = 0; r.w = 0; dst->c[x + 1] = r; }
            x += c.w;
        }
        if (here && cy < 0) { cy = o.n - 1; cx = x + MAX(want - n, 0); }
        cont = src->wrap;
    }
    int start = MIN(MAX(0, o.n - rows), cy);

    screen_free(t->main, t->rows);
    hist_clear(t);
    for (int i = 0; i < start; i++) hist_push(t, o.v[i]);
    t->main = xcalloc(rows, sizeof(Line));
    for (int r = 0; r < rows; r++)
        t->main[r] = start + r < o.n ? o.v[start + r] : line_new(cols);
    for (int i = start + rows; i < o.n; i++) free(o.v[i].c);
    free(o.v);

    cur->y = cy - start;
    cur->pend = cx >= cols;
    cur->x = MIN(cx, cols - 1);
}

void term_resize(Term *t, int rows, int cols) {
    rows = MAX(rows, 1);
    cols = MAX(cols, 2);
    if (rows == t->rows && cols == t->cols) return;
    int alt = t->mode & M_ALT;
    reflow(t, rows, cols, alt ? &t->saved[0] : &t->cur);

    // The alternate screen is just cropped or padded: full-screen programs redraw themselves.
    Line *a = screen_new(rows, cols);
    int shift = alt ? MAX(0, t->cur.y - rows + 1) : 0;
    for (int r = 0; r < rows && r + shift < t->rows; r++) {
        int n = MIN(cols, t->cols);
        memcpy(a[r].c, t->alt[r + shift].c, n * sizeof(Cell));
        if (a[r].c[n - 1].w == 2) { a[r].c[n - 1].cp = 0; a[r].c[n - 1].w = 1; }
    }
    screen_free(t->alt, t->rows);
    t->alt = a;
    t->scr = alt ? t->alt : t->main;
    if (alt) t->cur.y -= shift;

    t->rows = rows;
    t->cols = cols;
    t->top = 0;
    t->bot = rows - 1;
    tabs_reset(t);
    Cursor *cs[] = { &t->cur, &t->saved[0], &t->saved[1] };
    for (int i = 0; i < 3; i++) {
        cs[i]->x = CLAMP(cs[i]->x, 0, cols - 1);
        cs[i]->y = CLAMP(cs[i]->y, 0, rows - 1);
        if (cs[i]->x < cols - 1) cs[i]->pend = 0;
    }
}

// ---------- scrolling and editing ----------
static void scroll_up(Term *t, int top, int bot, int n, int keep) {  // keep: save into history
    n = MIN(n, bot - top + 1);
    while (n-- > 0) {
        Line l = t->scr[top];
        memmove(&t->scr[top], &t->scr[top + 1], (bot - top) * sizeof(Line));
        if (keep && top == 0 && !(t->mode & M_ALT)) { hist_push(t, l); l = line_new(t->cols); }
        fill(l.c, t->cols, blank(t));
        l.wrap = 0;
        t->scr[bot] = l;
    }
}

static void scroll_down(Term *t, int top, int bot, int n) {
    n = MIN(n, bot - top + 1);
    while (n-- > 0) {
        Line l = t->scr[bot];
        memmove(&t->scr[top + 1], &t->scr[top], (bot - top) * sizeof(Line));
        fill(l.c, t->cols, blank(t));
        l.wrap = 0;
        t->scr[top] = l;
        if (top > 0) t->scr[top - 1].wrap = 0;
    }
}

static void linefeed(Term *t) {
    if (t->cur.y == t->bot) scroll_up(t, t->top, t->bot, 1, 1);
    else if (t->cur.y < t->rows - 1) t->cur.y++;
}

// Overwriting half of a wide character must blank the other half.
static void split_wide(Line *l, int x) {
    if (x <= 0 || x >= l->n || l->c[x].w != 0) return;
    l->c[x - 1].cp = l->c[x].cp = l->c[x - 1].mark = 0;
    l->c[x - 1].w = l->c[x].w = 1;
}

static void erase(Term *t, int y, int a, int b) {  // [a, b)
    Line *l = &t->scr[y];
    a = CLAMP(a, 0, t->cols);
    b = CLAMP(b, a, t->cols);
    split_wide(l, a);
    split_wide(l, b);
    fill(l->c + a, b - a, blank(t));
    if (b == t->cols) l->wrap = 0;
}

static void insert_chars(Term *t, int n) {
    Line *l = &t->scr[t->cur.y];
    int x = t->cur.x;
    n = CLAMP(n, 0, t->cols - x);
    split_wide(l, x);
    split_wide(l, t->cols - n);
    memmove(l->c + x + n, l->c + x, (t->cols - x - n) * sizeof(Cell));
    fill(l->c + x, n, blank(t));
}

static void delete_chars(Term *t, int n) {
    Line *l = &t->scr[t->cur.y];
    int x = t->cur.x;
    n = CLAMP(n, 0, t->cols - x);
    split_wide(l, x);
    split_wide(l, x + n);
    memmove(l->c + x, l->c + x + n, (t->cols - x - n) * sizeof(Cell));
    fill(l->c + t->cols - n, n, blank(t));
    l->wrap = 0;
}

static void move_to(Term *t, int y, int x) {  // absolute, honours origin mode
    int lo = t->cur.origin ? t->top : 0, hi = t->cur.origin ? t->bot : t->rows - 1;
    t->cur.y = CLAMP(y + lo, lo, hi);
    t->cur.x = CLAMP(x, 0, t->cols - 1);
    t->cur.pend = 0;
}

static void put(Term *t, uint32_t cp) {
    Cursor *c = &t->cur;
    if (c->g[c->gl] == '0' && cp >= 0x60 && cp <= 0x7e) {  // DEC line drawing
        static const uint16_t dec[] = {
            0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0xb0, 0xb1, 0x2424, 0x240b, 0x2518,
            0x2510, 0x250c, 0x2514, 0x253c, 0x23ba, 0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c, 0x2524,
            0x2534, 0x252c, 0x2502, 0x2264, 0x2265, 0x3c0, 0x2260, 0xa3, 0xb7 };
        cp = dec[cp - 0x60];
    }
    int w = width(cp);
    if (w == 0) {
        int x = c->pend ? c->x : c->x - 1;
        if (x < 0) return;
        Line *l = &t->scr[c->y];
        if (l->c[x].w == 0 && x > 0) x--;
        if (l->c[x].cp && !l->c[x].mark) l->c[x].mark = cp;
        return;
    }
    if (t->mode & M_WRAP) {
        if (c->pend || c->x + w > t->cols) {
            t->scr[c->y].wrap = 1;
            c->x = 0;
            linefeed(t);
        }
    } else if (c->x + w > t->cols) {
        c->x = t->cols - w;
    }
    c->pend = 0;
    if (t->mode & M_INSERT) insert_chars(t, w);
    Line *l = &t->scr[c->y];
    split_wide(l, c->x);
    split_wide(l, c->x + w);
    Cell v = c->pen;
    v.cp = cp;
    v.mark = 0;
    v.w = (uint8_t)w;
    l->c[c->x] = v;
    if (w == 2) { v.cp = 0; v.w = 0; l->c[c->x + 1] = v; }
    t->lastcp = cp;
    if (c->x + w >= t->cols) { c->x = t->cols - 1; c->pend = 1; }
    else c->x += w;
}

// ---------- replies ----------
static void reply(Term *t, const char *s) {
    int n = (int)strlen(s);
    if (t->outn + n > (int)sizeof t->out) return;
    memcpy(t->out + t->outn, s, n);
    t->outn += n;
}

static void reply_int(Term *t, int v) {
    char b[12], *p = b + 11;
    *p = 0;
    do *--p = (char)('0' + v % 10); while (v /= 10);
    reply(t, p);
}

// ---------- modes ----------
static void show_alt(Term *t, int on, int clear) {
    if (!!(t->mode & M_ALT) != on) {
        t->mode ^= M_ALT;
        t->scr = on ? t->alt : t->main;
    }
    if (on && clear) for (int y = 0; y < t->rows; y++) erase(t, y, 0, t->cols);
}

static void set_mode(Term *t, int m, int on) {
#define BIT(b) (t->mode = on ? t->mode | (b) : t->mode & ~(b))
    int a = !!(t->mode & M_ALT);
    if (t->priv != '?') {
        if (m == 4) BIT(M_INSERT);
        if (m == 20) BIT(M_LNM);
        return;
    }
    switch (m) {
    case 1: BIT(M_APPCUR); break;
    case 6: t->cur.origin = on; move_to(t, 0, 0); break;
    case 7: BIT(M_WRAP); break;
    case 25: BIT(M_CURSOR); break;
    case 47: case 1047: show_alt(t, on, m == 1047); break;
    case 1048: if (on) t->saved[a] = t->cur; else t->cur = t->saved[a]; break;
    case 1049:
        if (on == a) break;
        if (on) { t->saved[0] = t->cur; show_alt(t, 1, 1); }
        else { show_alt(t, 0, 0); t->cur = t->saved[0]; }
        t->top = 0;
        t->bot = t->rows - 1;
        break;
    case 1000: case 1002: case 1003: BIT(M_MOUSE); break;
    case 1006: BIT(M_SGRMOUSE); break;
    case 2004: BIT(M_PASTE); break;
    }
#undef BIT
}

// ---------- CSI ----------
static int is_sub(const Term *t, int i) { return i < t->np && (t->sub >> i & 1); }

static uint32_t ext_colour(Term *t, int *i) {  // after 38/48/58
    int left = t->np - *i - 1;
    int *p = &t->par[*i + 1];
    if (left >= 2 && p[0] == 5) { *i += 2; return 1u << 24 | (p[1] & 255); }
    if (left >= 4 && p[0] == 2) {
        int skip = is_sub(t, *i + 1) && is_sub(t, *i + 5);  // 38:2::r:g:b has an extra field
        p += skip;
        *i += 4 + skip;
        return 2u << 24 | (uint32_t)(p[1] & 255) << 16 | (uint32_t)(p[2] & 255) << 8 | (p[3] & 255);
    }
    *i = t->np;
    return 0;
}

static void sgr(Term *t) {
    Cell *p = &t->cur.pen;
    if (!t->np) t->np = 1;
    for (int i = 0; i < t->np; i++) {
        int v = t->par[i];
        switch (v) {
        case 0: p->at = 0; p->fg = p->bg = 0; break;
        case 1: p->at |= A_BOLD; break;
        case 2: p->at |= A_DIM; break;
        case 3: p->at |= A_ITALIC; break;
        case 4: p->at |= A_UNDER; if (is_sub(t, i + 1) && !t->par[++i]) p->at &= ~A_UNDER; break;
        case 7: p->at |= A_INVERSE; break;
        case 8: p->at |= A_HIDDEN; break;
        case 9: p->at |= A_STRIKE; break;
        case 21: p->at |= A_UNDER; break;
        case 22: p->at &= ~(A_BOLD | A_DIM); break;
        case 23: p->at &= ~A_ITALIC; break;
        case 24: p->at &= ~A_UNDER; break;
        case 27: p->at &= ~A_INVERSE; break;
        case 28: p->at &= ~A_HIDDEN; break;
        case 29: p->at &= ~A_STRIKE; break;
        case 38: p->fg = ext_colour(t, &i); break;
        case 48: p->bg = ext_colour(t, &i); break;
        case 58: ext_colour(t, &i); break;
        case 39: p->fg = 0; break;
        case 49: p->bg = 0; break;
        default:
            if (v >= 30 && v <= 37) p->fg = 1u << 24 | (v - 30);
            else if (v >= 40 && v <= 47) p->bg = 1u << 24 | (v - 40);
            else if (v >= 90 && v <= 97) p->fg = 1u << 24 | (v - 82);
            else if (v >= 100 && v <= 107) p->bg = 1u << 24 | (v - 92);
        }
    }
}

static void csi(Term *t, char f) {
    Cursor *c = &t->cur;
    int p0 = t->par[0], p1 = t->par[1];
    int n = MAX(p0, 1);
    if (t->inter) {
        if (t->inter == ' ' && f == 'q') t->curstyle = p0;
        if (t->inter == '!' && f == 'p') soft_reset(t);
        return;
    }
    if (t->priv && !strchr("hlcnJK", f)) return;
    int in = c->y >= t->top && c->y <= t->bot, a = !!(t->mode & M_ALT);
    switch (f) {
    case '@': c->pend = 0; insert_chars(t, n); break;
    case 'A': c->y = MAX(c->y - n, c->y >= t->top ? t->top : 0); c->pend = 0; break;
    case 'B': case 'e': c->y = MIN(c->y + n, c->y <= t->bot ? t->bot : t->rows - 1); c->pend = 0; break;
    case 'C': case 'a': c->x = MIN(c->x + n, t->cols - 1); c->pend = 0; break;
    case 'D': c->x = MAX(c->x - n, 0); c->pend = 0; break;
    case 'E': c->y = MIN(c->y + n, c->y <= t->bot ? t->bot : t->rows - 1); c->x = c->pend = 0; break;
    case 'F': c->y = MAX(c->y - n, c->y >= t->top ? t->top : 0); c->x = c->pend = 0; break;
    case 'G': case '`': c->x = MIN(n, t->cols) - 1; c->pend = 0; break;
    case 'H': case 'f': move_to(t, n - 1, MAX(p1, 1) - 1); break;
    case 'd': move_to(t, n - 1, c->x); break;
    case 'I': while (n-- > 0 && c->x < t->cols - 1) do c->x++; while (c->x < t->cols - 1 && !t->tabs[c->x]); break;
    case 'Z': while (n-- > 0 && c->x > 0) do c->x--; while (c->x > 0 && !t->tabs[c->x]); c->pend = 0; break;
    case 'J':
        c->pend = 0;
        if (p0 == 3) { if (!a) hist_clear(t); break; }
        if (p0 == 0) {
            erase(t, c->y, c->x, t->cols);
            for (int y = c->y + 1; y < t->rows; y++) erase(t, y, 0, t->cols);
        } else if (p0 == 1) {
            erase(t, c->y, 0, c->x + 1);
            for (int y = 0; y < c->y; y++) erase(t, y, 0, t->cols);
        } else if (p0 == 2) {
            for (int y = 0; y < t->rows; y++) erase(t, y, 0, t->cols);
        }
        break;
    case 'K':
        c->pend = 0;
        if (p0 <= 2) erase(t, c->y, p0 == 0 ? c->x : 0, p0 == 1 ? c->x + 1 : t->cols);
        break;
    case 'L': if (in) { scroll_down(t, c->y, t->bot, n); c->x = c->pend = 0; } break;
    case 'M': if (in) { scroll_up(t, c->y, t->bot, n, 0); c->x = c->pend = 0; } break;
    case 'P': c->pend = 0; delete_chars(t, n); break;
    case 'S': scroll_up(t, t->top, t->bot, n, 1); break;
    case 'T': if (t->np <= 1) scroll_down(t, t->top, t->bot, n); break;
    case 'X': c->pend = 0; erase(t, c->y, c->x, c->x + MIN(n, t->cols)); break;
    case 'b': if (t->lastcp) for (n = MIN(n, t->rows * t->cols); n > 0; n--) put(t, t->lastcp); break;
    case 'c':
        if (t->priv == '>') reply(t, "\033[>1;10;0c");
        else if (!t->priv && !p0) reply(t, "\033[?62;22c");
        break;
    case 'g':
        if (p0 == 0) t->tabs[c->x] = 0;
        if (p0 == 3) memset(t->tabs, 0, t->cols);
        break;
    case 'h': case 'l':
        if (t->priv && t->priv != '?') break;
        for (int i = 0; i < t->np; i++) set_mode(t, t->par[i], f == 'h');
        break;
    case 'm': sgr(t); break;
    case 'n':
        if (p0 == 5) reply(t, "\033[0n");
        if (p0 == 6) {
            reply(t, t->priv ? "\033[?" : "\033[");
            reply_int(t, c->y - (c->origin ? t->top : 0) + 1);
            reply(t, ";");
            reply_int(t, c->x + 1);
            reply(t, "R");
        }
        break;
    case 'r': {
        int lo = n - 1, hi = (p1 && p1 < t->rows ? p1 : t->rows) - 1;
        if (lo < hi) { t->top = lo; t->bot = hi; move_to(t, 0, 0); }
        break;
    }
    case 's': t->saved[a] = *c; break;
    case 'u': *c = t->saved[a]; break;
    }
}

static void esc(Term *t, char f) {
    Cursor *c = &t->cur;
    int a = !!(t->mode & M_ALT);
    if (t->inter) {
        if (t->inter == '(' || t->inter == ')') c->g[t->inter - '('] = f;
        if (t->inter == '#' && f == '8') {  // alignment test: fill with E
            Cell e = {0};
            e.cp = 'E';
            e.w = 1;
            for (int y = 0; y < t->rows; y++) { fill(t->scr[y].c, t->cols, e); t->scr[y].wrap = 0; }
        }
        return;
    }
    switch (f) {
    case '7': t->saved[a] = *c; break;
    case '8': *c = t->saved[a]; break;
    case 'D': linefeed(t); c->pend = 0; break;
    case 'E': linefeed(t); c->x = c->pend = 0; break;
    case 'H': t->tabs[c->x] = 1; break;
    case 'M':
        if (c->y == t->top) scroll_down(t, t->top, t->bot, 1);
        else if (c->y > 0) c->y--;
        c->pend = 0;
        break;
    case 'c':
        show_alt(t, 0, 0);
        soft_reset(t);
        for (int y = 0; y < t->rows; y++) erase(t, y, 0, t->cols);
        c->x = c->y = 0;
        tabs_reset(t);
        break;
    }
}

static void reply_colour(Term *t, const char *which, uint32_t c) {
    char s[] = "rgb:0000/0000/0000\033\\";
    for (int i = 0; i < 3; i++) {
        uint32_t v = c >> (16 - 8 * i) & 255;
        s[4 + 5 * i] = s[6 + 5 * i] = "0123456789abcdef"[v >> 4];
        s[5 + 5 * i] = s[7 + 5 * i] = "0123456789abcdef"[v & 15];
    }
    reply(t, which);
    reply(t, s);
}

static void osc_done(Term *t) {  // programs ask 10/11 to pick a light or dark theme
    t->osc[t->oscn] = 0;
    if (!strcmp(t->osc, "10;?")) reply_colour(t, "\033]10;", T_FG);
    if (!strcmp(t->osc, "11;?")) reply_colour(t, "\033]11;", T_BG);
}

// ---------- parser ----------
static void control(Term *t, uint8_t b) {
    Cursor *c = &t->cur;
    switch (b) {
    case 8: if (c->x > 0) c->x--; c->pend = 0; break;
    case 9: if (c->x < t->cols - 1) do c->x++; while (c->x < t->cols - 1 && !t->tabs[c->x]); break;
    case 10: case 11: case 12: linefeed(t); c->pend = 0; if (t->mode & M_LNM) c->x = 0; break;
    case 13: c->x = c->pend = 0; break;
    case 14: c->gl = 1; break;
    case 15: c->gl = 0; break;
    }
}

static void utf8(Term *t, uint8_t b) {
    if (t->un) {
        if ((b & 0xc0) == 0x80) {
            t->u = t->u << 6 | (b & 0x3f);
            if (--t->un == 0)
                put(t, t->u < t->umin || t->u > 0x10ffff || t->u >> 11 == 0x1b ? 0xfffd : t->u);
            return;
        }
        t->un = 0;
        put(t, 0xfffd);  // truncated; b starts something new
    }
    if (b < 0x80) { if (b != 0x7f) put(t, b); }
    else if (b >= 0xc2 && b <= 0xdf) { t->u = b & 0x1f; t->un = 1; t->umin = 0x80; }
    else if (b >= 0xe0 && b <= 0xef) { t->u = b & 0x0f; t->un = 2; t->umin = 0x800; }
    else if (b >= 0xf0 && b <= 0xf4) { t->u = b & 0x07; t->un = 3; t->umin = 0x10000; }
    else put(t, 0xfffd);
}

static void step(Term *t, uint8_t b) {
    if (b < 0x20 && t->un) { t->un = 0; put(t, 0xfffd); }
    if (t->st < OSC) {
        if (b == 0x1b) { t->st = ESC; t->inter = t->priv = 0; return; }
        if (b == 0x18 || b == 0x1a) { t->st = GROUND; return; }
        if (b < 0x20) { control(t, b); return; }
    }
    switch (t->st) {
    case GROUND: utf8(t, b); break;
    case ESC:
    case ESC_INT:
        if (b < 0x30) { t->inter = (char)b; t->st = ESC_INT; break; }
        t->st = GROUND;
        if (!t->inter) {
            if (b == '[') { t->st = CSI; t->np = 0; t->sub = 0; memset(t->par, 0, sizeof t->par); break; }
            if (b == ']') { t->st = OSC; t->oscn = 0; break; }
            if (b == 'P' || b == 'X' || b == '^' || b == '_') { t->st = STR; break; }
        }
        if (b < 0x7f) esc(t, (char)b);
        break;
    case CSI:
        if (b >= '0' && b <= '9') {
            if (!t->np) t->np = 1;
            int *p = &t->par[t->np - 1];
            *p = MIN(*p * 10 + (b - '0'), 99999);
        } else if (b == ';' || b == ':') {
            if (!t->np) t->np = 1;
            if (t->np == 32) { t->st = CSI_IGN; break; }
            if (b == ':') t->sub |= 1u << t->np;
            t->np++;
        } else if (b >= '<' && b <= '?') {
            if (t->np) t->st = CSI_IGN; else t->priv = (char)b;
        } else if (b < 0x30) {
            t->inter = (char)b;
        } else {
            t->st = GROUND;
            if (b < 0x7f) csi(t, (char)b);
        }
        break;
    case CSI_IGN: if (b >= 0x40) t->st = GROUND; break;
    case OSC:
        if (b == 7) { osc_done(t); t->st = GROUND; }
        else if (b == 0x1b) t->st = OSC_ESC;
        else if (b == 0x18 || b == 0x1a) t->st = GROUND;
        else if (t->oscn < (int)sizeof t->osc - 1) t->osc[t->oscn++] = (char)b;
        break;
    case OSC_ESC:
    case STR_ESC:
        if (t->st == OSC_ESC) osc_done(t);
        t->st = GROUND;
        if (b != '\\') { t->st = ESC; t->inter = t->priv = 0; step(t, b); }
        break;
    case STR:
        if (b == 0x1b) t->st = STR_ESC;
        else if (b == 0x18 || b == 0x1a) t->st = GROUND;
        break;
    }
}

void term_feed(Term *t, const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) step(t, b[i]);
}

// ---------- colours ----------
uint32_t term_palette[18] = {
    0xff1c1c1c, 0xffff6b6b, 0xff7ee787, 0xfff2cc60, 0xff6cb6ff, 0xffd2a8ff, 0xff56d4dd, 0xffc9c9c9,
    0xff6e6e6e, 0xffff9492, 0xffa5f3ad, 0xffffe08a, 0xff9ecbff, 0xffe2c5ff, 0xff8ae9f0, 0xffffffff,
    0xffe4e4e4, 0xff000000 };

uint32_t term_rgb(uint32_t c, uint32_t dflt) {
    if (c >> 24 == 2) return 0xff000000u | (c & 0xffffff);
    if (c >> 24 != 1) return dflt;
    c &= 255;
    if (c < 16) return term_palette[c];
    if (c >= 232) { c = 8 + (c - 232) * 10; return 0xff000000u | c << 16 | c << 8 | c; }
    c -= 16;
    uint32_t r = c / 36, g = c / 6 % 6, b = c % 6;
#define L(v) ((v) ? 55 + (v) * 40 : 0)
    return 0xff000000u | L(r) << 16 | L(g) << 8 | L(b);
}
