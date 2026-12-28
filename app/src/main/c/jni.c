// Bridge between Kotlin and C: the pseudo-terminal, the child process and grid snapshots.
// Kotlin does the locking: feed/snapshot/resize/text never run at the same time.
#include "term.h"
#include <asm/ioctls.h>
#include <asm/termbits.h>
#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define FN(ret, name) JNIEXPORT ret JNICALL Java_dev_lean_term_Native_##name
#define T(h) ((Term *)(intptr_t)(h))

FN(jlong, create)(JNIEnv *e, jclass k, jint rows, jint cols, jint history) {
    return (jlong)(intptr_t)term_new(rows, cols, history);
}

FN(void, destroy)(JNIEnv *e, jclass k, jlong h) { term_free(T(h)); }

static char *dup_str(JNIEnv *e, jstring s) {
    const char *u = (*e)->GetStringUTFChars(e, s, NULL);
    if (!u) return NULL;
    char *r = strdup(u);
    (*e)->ReleaseStringUTFChars(e, s, u);
    return r;
}

static void set_size(int fd, int rows, int cols) {
    struct winsize w = { (unsigned short)rows, (unsigned short)cols, 0, 0 };
    ioctl(fd, TIOCSWINSZ, &w);
}

// Starts cmd on a new pty. Returns pid << 32 | fd, or -errno.
FN(jlong, spawn)(JNIEnv *e, jclass k, jstring jcmd, jstring jcwd, jobjectArray jenv, jint rows, jint cols) {
    int fd = open("/dev/ptmx", O_RDWR | O_CLOEXEC | O_NOCTTY);
    if (fd < 0) return -errno;
    int unlock = 0, num = 0;
    struct termios tio;
    if (ioctl(fd, TIOCSPTLCK, &unlock) || ioctl(fd, TIOCGPTN, &num)) {
        int err = errno;
        close(fd);
        return -err;
    }
    if (ioctl(fd, TCGETS, &tio) == 0) {
        tio.c_iflag |= IUTF8;
        tio.c_iflag &= ~(IXON | IXOFF);  // Ctrl+S should not freeze the screen
        ioctl(fd, TCSETS, &tio);
    }
    set_size(fd, rows, cols);

    // Everything the child needs is allocated before fork(): afterwards only syscalls are safe.
    char name[24] = "/dev/pts/", digits[12];
    int i = 0, p = 9;
    do digits[i++] = (char)('0' + num % 10); while (num /= 10);
    while (i) name[p++] = digits[--i];
    name[p] = 0;
    char *cmd = dup_str(e, jcmd), *cwd = dup_str(e, jcwd);
    int n = (*e)->GetArrayLength(e, jenv);
    char **env = calloc(n + 1, sizeof *env);
    for (i = 0; env && i < n; i++) {
        jstring s = (*e)->GetObjectArrayElement(e, jenv, i);
        env[i] = dup_str(e, s);
        (*e)->DeleteLocalRef(e, s);
    }
    char *argv[] = { cmd, NULL };

    pid_t pid = cmd && cwd && env ? fork() : -1;
    int err = errno;
    if (pid == 0) {
        sigset_t none;
        memset(&none, 0, sizeof none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        signal(SIGPIPE, SIG_DFL);
        setsid();
        int s = open(name, O_RDWR);  // becomes the controlling terminal
        if (s < 0) _exit(126);
        dup2(s, 0);
        dup2(s, 1);
        dup2(s, 2);
        for (int f = 3; f < 1024; f++) close(f);
        if (chdir(cwd) && chdir("/")) _exit(126);
        execve(cmd, argv, env);
        _exit(127);
    }
    free(cmd);
    free(cwd);
    for (i = 0; env && i < n; i++) free(env[i]);
    free(env);
    if (pid < 0) {
        close(fd);
        return -err;
    }
    return (jlong)pid << 32 | fd;
}

FN(jint, read)(JNIEnv *e, jclass k, jint fd, jbyteArray buf) {
    char b[16384];
    int cap = (*e)->GetArrayLength(e, buf);
    ssize_t n;
    do n = read(fd, b, cap < (int)sizeof b ? (size_t)cap : sizeof b); while (n < 0 && errno == EINTR);
    if (n > 0) (*e)->SetByteArrayRegion(e, buf, 0, (jsize)n, (jbyte *)b);
    return (jint)n;
}

FN(void, write)(JNIEnv *e, jclass k, jint fd, jbyteArray buf) {
    char b[1024];
    int len = (*e)->GetArrayLength(e, buf);
    for (int off = 0; off < len;) {
        int n = len - off < (int)sizeof b ? len - off : (int)sizeof b;
        (*e)->GetByteArrayRegion(e, buf, off, n, (jbyte *)b);
        ssize_t w = write(fd, b, n);
        if (w < 0) { if (errno == EINTR) continue; return; }
        off += (int)w;
    }
}

FN(jint, waitFor)(JNIEnv *e, jclass k, jint pid) {
    int st = 0;
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

FN(void, close)(JNIEnv *e, jclass k, jint fd) { close(fd); }

// Returns bytes the terminal wants to send back (cursor reports...), or null.
FN(jbyteArray, feed)(JNIEnv *e, jclass k, jlong h, jbyteArray buf, jint n) {
    Term *t = T(h);
    uint8_t b[4096];
    for (int off = 0; off < n;) {
        int m = n - off < (int)sizeof b ? n - off : (int)sizeof b;
        (*e)->GetByteArrayRegion(e, buf, off, m, (jbyte *)b);
        term_feed(t, b, m);
        off += m;
    }
    if (!t->outn) return NULL;
    jbyteArray r = (*e)->NewByteArray(e, t->outn);
    if (r) (*e)->SetByteArrayRegion(e, r, 0, t->outn, (jbyte *)t->out);
    t->outn = 0;
    return r;
}

FN(void, resize)(JNIEnv *e, jclass k, jlong h, jint fd, jint rows, jint cols) {
    term_resize(T(h), rows, cols);
    if (fd >= 0) set_size(fd, rows, cols);
}

FN(void, palette)(JNIEnv *e, jclass k, jintArray c) {
    (*e)->GetIntArrayRegion(e, c, 0, 18, (jint *)term_palette);
}

static uint32_t dim(uint32_t c) {
    return 0xff000000u | ((c >> 16 & 255) * 6 / 10) << 16 | ((c >> 8 & 255) * 6 / 10) << 8 | (c & 255) * 6 / 10;
}

// out: 8 header ints, then 5 per cell: codepoint, combining mark, fg, bg, attributes | width << 8.
// off: how many lines the user has scrolled back.
FN(void, snapshot)(JNIEnv *e, jclass k, jlong h, jint off, jintArray out) {
    Term *t = T(h);
    if ((*e)->GetArrayLength(e, out) < 8 + t->rows * t->cols * 5) return;
    uint32_t *base = (*e)->GetPrimitiveArrayCritical(e, out, NULL), *o = base;
    if (!o) return;
    if (off > t->hn) off = t->hn;
    if (off < 0 || (t->mode & M_ALT)) off = 0;
    int cy = t->cur.y + off;
    o[0] = t->cur.x;
    o[1] = (t->mode & M_CURSOR) && cy < t->rows ? (uint32_t)cy : (uint32_t)-1;
    o[2] = t->mode & M_ALT ? 0 : t->hn;
    o[3] = t->dropped + t->hn;  // number of the first screen line, stable while output scrolls
    o[4] = t->mode;
    o[5] = t->curstyle;
    o[6] = off;
    o[7] = 0;
    o += 8;
    for (int r = 0; r < t->rows; r++) {
        Line *l = term_line(t, t->hn - off + r);
        for (int x = 0; x < t->cols; x++, o += 5) {
            if (x >= l->n) { o[0] = o[1] = 0; o[2] = T_FG; o[3] = T_BG; o[4] = 1 << 8; continue; }
            const Cell *c = &l->c[x];
            uint32_t f = c->fg;
            if ((c->at & A_BOLD) && f >> 24 == 1 && (f & 255) < 8) f += 8;
            uint32_t fg = term_rgb(f, T_FG), bg = term_rgb(c->bg, T_BG);
            if (c->at & A_DIM) fg = dim(fg);
            if (c->at & A_INVERSE) { uint32_t s = fg; fg = bg; bg = s; }
            o[0] = c->at & A_HIDDEN ? 0 : c->cp;
            o[1] = c->at & A_HIDDEN ? 0 : c->mark;
            o[2] = fg;
            o[3] = bg;
            o[4] = c->at | (uint32_t)c->w << 8;
        }
    }
    (*e)->ReleasePrimitiveArrayCritical(e, out, base, 0);
}

static int put16(jchar *s, int n, uint32_t c) {
    if (c < 0x10000) { s[n++] = (jchar)c; return n; }
    c -= 0x10000;
    s[n++] = (jchar)(0xd800 | c >> 10);
    s[n++] = (jchar)(0xdc00 | (c & 0x3ff));
    return n;
}

// Text from (r0, c0) to (r1, c1) inclusive, rows in the numbering of snapshot header [3].
FN(jstring, text)(JNIEnv *e, jclass k, jlong h, jint r0, jint c0, jint r1, jint c1) {
    Term *t = T(h);
    int a = r0 - (int)t->dropped, b = r1 - (int)t->dropped;
    if (a < 0) { a = 0; c0 = 0; }
    if (b >= t->hn + t->rows) { b = t->hn + t->rows - 1; c1 = t->cols - 1; }
    size_t cap = 1;
    for (int i = a; i <= b; i++) cap += (size_t)term_line(t, i)->n * 4 + 1;
    jchar *s = malloc(cap * sizeof *s);
    if (!s) return NULL;
    int n = 0;
    for (int i = a; i <= b; i++) {
        Line *l = term_line(t, i);
        int from = i == a ? c0 : 0, to = i == b && c1 < l->n - 1 ? c1 : l->n - 1, keep = n;
        for (int x = from < 0 ? 0 : from; x <= to; x++) {
            if (l->c[x].w == 0) continue;
            n = put16(s, n, l->c[x].cp ? l->c[x].cp : ' ');
            if (l->c[x].cp) keep = n;
            if (l->c[x].mark) keep = n = put16(s, n, l->c[x].mark);
        }
        if (!l->wrap || i == b) n = keep;  // trailing blanks aren't text
        if (i < b && !l->wrap) s[n++] = '\n';
    }
    jstring r = (*e)->NewString(e, s, n);
    free(s);
    return r;
}
