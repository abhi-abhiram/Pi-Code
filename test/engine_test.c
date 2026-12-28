// Runs on a computer: cc -fsanitize=address,undefined -Iapp/src/main/c test/engine_test.c -o /tmp/t && /tmp/t
#include "../app/src/main/c/term.c"
#include <stdio.h>
static int fails, checks;
static void feed(Term *t, const char *s) { term_feed(t, (const uint8_t *)s, strlen(s)); }
static const char *row(Term *t, int i) {
    static char b[4][4096]; static int k; char *o = b[k = (k + 1) & 3], *p = o;
    Line *l = term_line(t, i);
    for (int x = 0; l && x < used(l); x++) { if (!l->c[x].w) continue; uint32_t c = l->c[x].cp ? l->c[x].cp : ' '; *p++ = c < 128 ? (char)c : '#'; }
    *p = 0; return o;
}
static void eqs(int line, const char *a, const char *b) { checks++; if (strcmp(a, b)) { fails++; printf("line %d: got \"%s\" want \"%s\"\n", line, a, b); } }
static void eqi(int line, long a, long b) { checks++; if (a != b) { fails++; printf("line %d: got %ld want %ld\n", line, a, b); } }
#define S(i, w) eqs(__LINE__, row(t, i), w)
#define I(a, b) eqi(__LINE__, (long)(a), (long)(b))
#define NEW(r, c) Term *t = term_new(r, c, 100)
int main(void) {
    { NEW(3, 10); feed(t, "hi\r\nyo"); S(0, "hi"); S(1, "yo"); I(t->cur.x, 2); term_free(t); }
    { NEW(3, 5); feed(t, "abcdefg"); S(0, "abcde"); S(1, "fg"); I(t->scr[0].wrap, 1);
      term_resize(t, 3, 10); S(0, "abcdefg"); I(t->cur.y, 0); I(t->cur.x, 7);
      term_resize(t, 3, 3); S(0, "abc"); S(1, "def"); S(2, "g"); I(t->cur.y, 2); I(t->cur.x, 1); term_free(t); }
    { NEW(3, 5); feed(t, "abcde"); I(t->cur.pend, 1); feed(t, "\r\nx"); S(1, "x"); I(t->scr[0].wrap, 0); term_free(t); }
    { NEW(2, 5); feed(t, "1\r\n2\r\n3\r\n4"); I(t->hn, 2); S(0, "1"); S(3, "4");
      term_resize(t, 4, 5); I(t->hn, 0); S(3, "4"); I(t->cur.y, 3); term_resize(t, 1, 5); I(t->hn, 3); S(3, "4"); term_free(t); }
    { NEW(3, 10); feed(t, "main\033[?1049h\033[Hvim"); S(0, "vim"); term_resize(t, 4, 12); feed(t, "\033[?1049l"); S(0, "main"); I(t->cur.x, 4); term_free(t); }
    { NEW(5, 10); feed(t, "a\r\nb\r\nc\r\nd\r\ne\033[2;4r\033[4;1H\n"); S(0, "a"); S(1, "c"); S(2, "d"); S(3, ""); S(4, "e"); I(t->hn, 0);
      feed(t, "\033[2;1H\033M"); S(1, ""); S(2, "c"); S(4, "e"); term_free(t); }
    { NEW(4, 10); feed(t, "a\r\nb\r\nc\033[1;1H\033[M"); S(0, "b"); I(t->hn, 0); feed(t, "\033[L"); S(0, ""); S(1, "b"); term_free(t); }
    { NEW(2, 10); feed(t, "abcdef\033[1;3H\033[2P"); S(0, "abef"); feed(t, "\033[2@"); S(0, "ab  ef"); feed(t, "\033[1K"); S(0, "    ef"); feed(t, "\033[X\033[K"); S(0, ""); term_free(t); }
    { NEW(2, 10); feed(t, "\033[1;38;2;1;2;3;48:5:200mx\033[38:2::9:8:7;4:0my\033[4:3mz\033[m."); Cell *c = t->scr[0].c;
      I(c[0].fg, 2u << 24 | 0x010203); I(c[0].bg, 1u << 24 | 200); I(c[0].at, A_BOLD); I(c[1].fg, 2u << 24 | 0x090807); I(c[1].at, A_BOLD); I(c[2].at, A_BOLD | A_UNDER); I(c[3].fg, 0); term_free(t); }
    { NEW(2, 4); feed(t, "ab\u4f60\u597d"); I(t->scr[0].c[2].w, 2); I(t->scr[0].c[3].w, 0); I(t->cur.y, 1); feed(t, "\033[1;4Hx"); I(t->scr[0].c[2].cp, 0); I(t->scr[0].c[2].w, 1); term_free(t); }
    { NEW(3, 5); feed(t, "abcd\u4f60z"); S(0, "abcd"); S(1, "#z"); term_resize(t, 3, 8); S(0, "abcd#z"); term_free(t); }
    { NEW(2, 9); feed(t, "e\u0301\u0928\u093f\xff\xe2\x82x"); I(t->scr[0].c[0].mark, 0x301); I(t->scr[0].c[1].cp, 0x928); term_free(t); }
    { NEW(3, 9); feed(t, "\033[2;3H\033[6n\033[5n\033[c\033]11;?\007"); t->out[t->outn] = 0; eqs(__LINE__, t->out, "\033[2;3R\033[0n\033[?62;22c\033]11;rgb:0000/0000/0000\033\\"); term_free(t); }
    { NEW(2, 9); feed(t, "\033(0lqk\033(B\033]0;title\033\\ok\033Pjunk\033\\!"); I(t->scr[0].c[0].cp, 0x250c); I(t->scr[0].c[1].cp, 0x2500); S(0, "###ok!"); term_free(t); }
    { NEW(2, 20); feed(t, "a\tb\033[3bc\033[2J\033[3J"); S(0, ""); term_free(t); }
    // Noise: must never read or write out of bounds, whatever arrives.
    srand(7);
    for (int run = 0; run < 400; run++) {
        NEW(1 + rand() % 12, 2 + rand() % 30);
        for (int i = 0; i < 300; i++) {
            char b[48]; int n = 0;
            switch (rand() % 6) {
            case 0: n = sprintf(b, "\033[%s%d;%d%c", rand() % 3 ? "" : "?", rand() % 40 * (rand() % 9 ? 1 : 2500), rand() % 40, "@ABCDEFGHIJKLMPSTXZ`abcdefghlmnrsu"[rand() % 33]); break;
            case 1: n = sprintf(b, "\033%c", "78DEHMc"[rand() % 7]); break;
            case 2: n = sprintf(b, "\033[?%dh\u4f60\u4f60", (int[]){1049, 47, 7, 6}[rand() % 4]); break;
            case 3: n = sprintf(b, "\033[?%dl\u0301", (int[]){1049, 47, 7, 6}[rand() % 4]); break;
            default: n = 1 + rand() % 40; for (int k = 0; k < n; k++) b[k] = (char)(rand() % 3 ? 32 + rand() % 95 : rand());
            }
            term_feed(t, (uint8_t *)b, n);
            if (rand() % 12 == 0) term_resize(t, 1 + rand() % 14, 2 + rand() % 40);
            if (t->cur.x < 0 || t->cur.x >= t->cols || t->cur.y < 0 || t->cur.y >= t->rows) { fails++; break; }
            for (int r = 0; r < t->rows; r++) if (t->scr[r].n != t->cols || (t->scr[r].c[t->cols - 1].w == 2)) { fails++; printf("bad row\n"); }
        }
        term_free(t);
    }
    printf("%d checks, %d failures\n", checks, fails);
    return !!fails;
}
