/* krt.c — the freestanding runtime for the MxnOS kernel.
 *
 * WHY THIS FILE EXISTS
 * The KIRO compiler turns a .kiro program into C that expects a
 * normal computer: printf to a terminal, malloc from the operating
 * system, strdup, snprintf, and so on. A kernel IS the operating
 * system — there is nothing underneath it to provide those. So this
 * file provides every one of those functions from scratch, on bare
 * metal. The generated kernel.c is compiled UNCHANGED; only the
 * headers it includes are ours (see stdio.h etc. in this directory).
 *
 * WHAT EACH PART DOES
 *  - Serial port COM1 (0x3F8): every character the kernel prints is
 *    also sent here, so a boot can be checked from a log file.
 *  - VGA text screen (0xB8000, 80x25): writing a character here
 *    makes it appear on screen. This is "memory-mapped I/O".
 *  - Bump allocator: malloc hands out slices of one fixed 256 KB
 *    heap, one after another. free() does nothing — memory is never
 *    given back (M4 will build a real allocator on top of this).
 *  - printf family: a small formatter supporting %s %d %lld %c %%
 *    and %g (with %.Ng / %.*g). Number formatting is simplified:
 *    whole numbers print as integers (like the interpreter), other
 *    numbers print in fixed notation with up to 15 significant
 *    digits — no scientific notation. M1 only prints text, so this
 *    is enough; it will grow in later milestones.
 *  - PS/2 keyboard (M2): fgets() really reads the keyboard. It polls
 *    the keyboard controller's status port (0x64) until a byte is
 *    waiting, reads the scancode from the data port (0x60), and turns
 *    it into a letter with a small scancode-set-1 table (US layout:
 *    letters, digits, space, Enter, Backspace, Shift and Caps Lock).
 *    Each letter is echoed on the screen as it is typed. Polling is
 *    used, not interrupts — IRQ1 and an interrupt table are a later
 *    milestone. The controller translates the keyboard's scancode
 *    set 2 into set 1 for us (that translation is on by default).
 *  - 64-bit division is done with 32-bit operations only, so the
 *    kernel never needs libgcc (32-bit libgcc is not installed).
 *
 * WHAT IS NOT HERE YET
 *  - exit() halts the CPU. There is no process to return to.
 */
#include "krt.h"

/* ------------------------------------------------------------------ */
/* Small hardware helpers: read/write a CPU port (port I/O).          */
/* ------------------------------------------------------------------ */
static inline void outb(unsigned short port, unsigned char v) {
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port));
}

static inline unsigned char inb(unsigned short port) {
    unsigned char v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

/* ------------------------------------------------------------------ */
/* Serial port COM1 (0x3F8) — a second copy of everything printed,    */
/* so QEMU can save it to a log file.                                 */
/* ------------------------------------------------------------------ */
static int serial_ready = 0;

static void serial_init(void) {
    outb(0x3F8 + 1, 0x00);  /* disable interrupts */
    outb(0x3F8 + 3, 0x80);  /* enable DLAB (set baud rate divisor) */
    outb(0x3F8 + 0, 0x03);  /* divisor 3 -> 38400 baud */
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x03);  /* 8 bits, no parity, one stop bit */
    outb(0x3F8 + 2, 0xC7);  /* enable FIFO */
    outb(0x3F8 + 4, 0x0B);  /* IRQs on, RTS/DSR set */
    serial_ready = 1;
}

void serial_putc(char c) {
    if (!serial_ready) serial_init();
    while ((inb(0x3F8 + 5) & 0x20) == 0) {
        /* wait until the port is ready to take a character */
    }
    outb(0x3F8, (unsigned char)c);
}

/* ------------------------------------------------------------------ */
/* VGA text screen: memory at 0xB8000, 80 columns x 25 rows.          */
/* Each screen cell is two bytes: the character, then its colour.     */
/* 0x07 means light-grey text on a black background.                  */
/* ------------------------------------------------------------------ */
static unsigned short *vga = (unsigned short *)0xB8000;
static int vga_row = 0, vga_col = 0;
static const unsigned char vga_attr = 0x07;

static void vga_scroll(void) {
    int i;
    for (i = 0; i < 80 * 24; i++) vga[i] = vga[i + 80];
    for (i = 80 * 24; i < 80 * 25; i++)
        vga[i] = (unsigned short)((unsigned short)vga_attr << 8) | ' ';
    vga_row = 24;
}

void vga_putc(char c) {
    if (c == '\n') {
        vga_col = 0;
        vga_row++;
    } else if (c == '\r') {
        vga_col = 0;
    } else {
        vga[vga_row * 80 + vga_col] =
            (unsigned short)(((unsigned short)vga_attr << 8) | (unsigned char)c);
        vga_col++;
        if (vga_col >= 80) {
            vga_col = 0;
            vga_row++;
        }
    }
    if (vga_row >= 25) vga_scroll();
    serial_putc(c);  /* mirror every character to the serial log too */
}

void vga_puts(const char *s) {
    while (*s) vga_putc(*s++);
}

/* Erase the character just before the cursor (for Backspace):
   move the cursor back one cell and blank it out. */
static void vga_backspace(void) {
    if (vga_col > 0) {
        vga_col--;
    } else if (vga_row > 0) {
        vga_row--;
        vga_col = 79;
    } else {
        return;  /* already at the top-left corner — nothing to erase */
    }
    vga[vga_row * 80 + vga_col] =
        (unsigned short)(((unsigned short)vga_attr << 8) | ' ');
    serial_putc('\b');  /* keep the serial log in step with the screen */
}

/* ------------------------------------------------------------------ */
/* Bump allocator: one fixed heap, handed out slice by slice.         */
/* free() does nothing — memory is never returned (M4 fixes this).    */
/* Each block stores its size in the 8 bytes before it, so realloc    */
/* knows how much of the old block is real data.                      */
/* ------------------------------------------------------------------ */
#define KRT_HEAP_SIZE (256 * 1024)
static unsigned char krt_heap[KRT_HEAP_SIZE];
static size_t krt_heap_used = 0;

void *malloc(size_t n) {
    size_t total;
    void *p;
    if (n == 0) n = 1;
    total = (n + 8 + 7) & ~(size_t)7;  /* room for size + 8-byte align */
    if (krt_heap_used + total > KRT_HEAP_SIZE) {
        vga_puts("Error: out of kernel memory\n");
        for (;;) {
            __asm__ volatile("cli; hlt");
        }
    }
    p = krt_heap + krt_heap_used;
    *(size_t *)p = n;  /* remember the requested size */
    krt_heap_used += total;
    return (unsigned char *)p + 8;
}

void *calloc(size_t n, size_t sz) {
    size_t total = n * sz;
    void *p = malloc(total);
    memset(p, 0, total);
    return p;
}

void *realloc(void *p, size_t n) {
    void *np;
    size_t old;
    if (!p) return malloc(n);
    old = *(size_t *)((unsigned char *)p - 8);
    np = malloc(n);
    memcpy(np, p, old < n ? old : n);
    return np;  /* the old block is leaked — the bump allocator never frees */
}

void free(void *p) {
    (void)p;  /* nothing is ever freed; M4 builds a real allocator */
}

/* ------------------------------------------------------------------ */
/* Strings: small hand-written versions of the usual ones.            */
/* ------------------------------------------------------------------ */
size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

char *strcpy(char *d, const char *s) {
    char *r = d;
    while ((*d++ = *s++)) {
    }
    return r;
}

char *strcat(char *d, const char *s) {
    strcpy(d + strlen(d), s);
    return d;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

void *memcpy(void *d, const void *s, size_t n) {
    unsigned char *dd = d;
    const unsigned char *ss = s;
    while (n--) *dd++ = *ss++;
    return d;
}

void *memset(void *d, int c, size_t n) {
    unsigned char *dd = d;
    while (n--) *dd++ = (unsigned char)c;
    return d;
}

char *strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    memcpy(p, s, n);
    return p;
}

/* ------------------------------------------------------------------ */
/* Numbers.                                                           */
/* ------------------------------------------------------------------ */
double fabs(double x) {
    return x < 0 ? -x : x;
}

double trunc(double x) {
    if (x > -9.0e18 && x < 9.0e18) {
        if (x >= 0) return (double)(long long)x;
        return -(double)(long long)(-x);
    }
    return x;
}

double strtod(const char *s, char **end) {
    double v = 0;
    int neg = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    if (*s == '.') {
        double f = 0.1;
        s++;
        while (*s >= '0' && *s <= '9') {
            v += (*s++ - '0') * f;
            f *= 0.1;
        }
    }
    if (*s == 'e' || *s == 'E') {
        int eneg = 0, e = 0;
        double p = 1;
        s++;
        if (*s == '-') {
            eneg = 1;
            s++;
        } else if (*s == '+') {
            s++;
        }
        while (*s >= '0' && *s <= '9') e = e * 10 + (*s++ - '0');
        while (e-- > 0) p *= 10;
        v = eneg ? v / p : v * p;
    }
    if (end) *end = (char *)s;
    return neg ? -v : v;
}

/* ------------------------------------------------------------------ */
/* Formatted output. Supports %s %d %lld %c %% and %g (with %.Ng /    */
/* %.*g). Whole numbers print as integers, like the interpreter.      */
/* 64-bit division is done with 32-bit operations only, so the        */
/* kernel never needs libgcc (32-bit libgcc is not installed).        */
/* ------------------------------------------------------------------ */

/* Divide a 64-bit value by 10 using only 32-bit division. */
static unsigned long long u64_div10(unsigned long long u, unsigned int *rem) {
    unsigned int hi = (unsigned int)(u >> 32);
    unsigned int lo = (unsigned int)(u & 0xffffffffu);
    unsigned int qhi = hi / 10;
    unsigned int r = hi % 10;
    /* (r:lo) / 10, done in two 16-bit halves so every step fits in 32 bits */
    unsigned int t1 = (r << 16) | (lo >> 16);
    unsigned int q1 = t1 / 10;
    r = t1 % 10;
    unsigned int t2 = (r << 16) | (lo & 0xffffu);
    unsigned int q2 = t2 / 10;
    *rem = t2 % 10;
    return ((unsigned long long)qhi << 32) +
           ((unsigned long long)q1 << 16) + q2;
}

static int fmt_u64(char *buf, unsigned long long v) {
    char tmp[24];
    int n = 0, i = 0;
    if (v == 0) {
        buf[0] = '0';
        buf[1] = 0;
        return 1;
    }
    while (v > 0) {
        unsigned int rem;
        v = u64_div10(v, &rem);
        tmp[n++] = (char)('0' + rem);
    }
    while (n > 0) buf[i++] = tmp[--n];
    buf[i] = 0;
    return i;
}

static int fmt_ll(char *buf, long long v) {
    if (v < 0) {
        /* -(v+1)+1 avoids overflow for the most negative value */
        unsigned long long u = (unsigned long long)(-(v + 1)) + 1;
        buf[0] = '-';
        return 1 + fmt_u64(buf + 1, u);
    }
    return fmt_u64(buf, (unsigned long long)v);
}

static unsigned long long pow10_int(int e) {
    unsigned long long r = 1;
    while (e-- > 0) r *= 10;
    return r;
}

/* A double as text, with `prec` significant digits (fixed notation,
 * no scientific notation). Whole numbers print as plain integers. */
static int fmt_double(char *buf, double x, int prec) {
    int pos = 0;
    int digits, exp10, int_digits, i;
    double m;
    unsigned long long scaled;
    char ds[16];
    int nd = 0;

    if (x == 0) {
        buf[0] = '0';
        buf[1] = 0;
        return 1;
    }
    if (x < 0) {
        buf[pos++] = '-';
        x = -x;
    }
    if (x != x) {  /* NaN */
        buf[pos++] = 'n';
        buf[pos++] = 'a';
        buf[pos++] = 'n';
        buf[pos] = 0;
        return pos;
    }
    if (x == trunc(x) && x < 9.0e15) {
        return pos + fmt_u64(buf + pos, (unsigned long long)x);
    }

    digits = prec > 0 ? prec : 6;
    if (digits > 15) digits = 15;
    if (digits < 1) digits = 1;

    /* scale to m in [1, 10): value = m * 10^exp10 */
    m = x;
    exp10 = 0;
    while (m >= 10.0) {
        m /= 10.0;
        exp10++;
    }
    while (m < 1.0) {
        m *= 10.0;
        exp10--;
    }
    scaled = (unsigned long long)(m * (double)pow10_int(digits - 1) + 0.5);
    if (scaled >= pow10_int(digits)) {
        unsigned int rem;
        scaled = u64_div10(scaled, &rem);
        exp10++;
    }
    /* digits of `scaled`, most significant first, exactly `digits` long */
    {
        unsigned long long tmp = scaled;
        char rev[16];
        if (tmp == 0) {
            rev[nd++] = '0';
        } else {
            while (tmp > 0) {
                unsigned int rem;
                tmp = u64_div10(tmp, &rem);
                rev[nd++] = (char)('0' + rem);
            }
        }
        for (i = 0; i < digits; i++) ds[i] = '0';
        for (i = 0; i < nd && i < digits; i++) ds[digits - 1 - i] = rev[i];
    }

    int_digits = exp10 + 1;  /* digits before the decimal point */
    if (int_digits <= 0) {
        buf[pos++] = '0';
        buf[pos++] = '.';
        for (i = 0; i < -int_digits; i++) buf[pos++] = '0';
        for (i = 0; i < digits; i++) buf[pos++] = ds[i];
    } else if (int_digits >= digits) {
        for (i = 0; i < digits; i++) buf[pos++] = ds[i];
        for (i = 0; i < int_digits - digits; i++) buf[pos++] = '0';
    } else {
        for (i = 0; i < int_digits; i++) buf[pos++] = ds[i];
        buf[pos++] = '.';
        for (i = int_digits; i < digits; i++) buf[pos++] = ds[i];
    }
    /* trim trailing zeros after the point, and the point if empty */
    {
        int dot = -1;
        for (i = 0; i < pos; i++)
            if (buf[i] == '.') dot = i;
        if (dot >= 0) {
            while (pos > dot + 1 && buf[pos - 1] == '0') pos--;
            if (pos == dot + 1) pos--;  /* nothing after the point */
        }
    }
    buf[pos] = 0;
    return pos;
}

typedef struct {
    char *buf;
    size_t pos;
    size_t cap;
} BufOut;

static void buf_outc(void *ctx, char c) {
    BufOut *b = ctx;
    if (b->pos + 1 < b->cap) {
        b->buf[b->pos++] = c;
        b->buf[b->pos] = '\0';
    }
}

static void vga_outc(void *ctx, char c) {
    (void)ctx;
    vga_putc(c);
}

static int fmt_core(void (*out)(void *, char), void *ctx,
                    const char *fmt, va_list ap) {
    int count = 0;
    for (; *fmt; fmt++) {
        char buf[64];
        int n, i;
        if (*fmt != '%') {
            out(ctx, *fmt);
            count++;
            continue;
        }
        fmt++;
        /* precision: .17 or .* */
        {
            int prec = -1;
            if (*fmt == '.') {
                fmt++;
                if (*fmt == '*') {
                    prec = va_arg(ap, int);
                    fmt++;
                } else {
                    prec = 0;
                    while (*fmt >= '0' && *fmt <= '9')
                        prec = prec * 10 + (*fmt++ - '0');
                }
            }
            if (*fmt == 's') {
                const char *s = va_arg(ap, const char *);
                if (!s) s = "(null)";
                for (; *s; s++) {
                    out(ctx, *s);
                    count++;
                }
            } else if (*fmt == 'd') {
                n = fmt_ll(buf, va_arg(ap, int));
                for (i = 0; i < n; i++) {
                    out(ctx, buf[i]);
                    count++;
                }
            } else if (*fmt == 'l' && fmt[1] == 'l' && fmt[2] == 'd') {
                fmt += 2;
                n = fmt_ll(buf, va_arg(ap, long long));
                for (i = 0; i < n; i++) {
                    out(ctx, buf[i]);
                    count++;
                }
            } else if (*fmt == 'c') {
                out(ctx, (char)va_arg(ap, int));
                count++;
            } else if (*fmt == '%') {
                out(ctx, '%');
                count++;
            } else if (*fmt == 'g') {
                n = fmt_double(buf, va_arg(ap, double), prec < 0 ? 6 : prec);
                for (i = 0; i < n; i++) {
                    out(ctx, buf[i]);
                    count++;
                }
            } else {
                out(ctx, '%');
                out(ctx, *fmt);
                count += 2;
            }
        }
    }
    return count;
}

int printf(const char *fmt, ...) {
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = fmt_core(vga_outc, (void *)0, fmt, ap);
    va_end(ap);
    return n;
}

int fprintf(void *stream, const char *fmt, ...) {
    va_list ap;
    int n;
    (void)stream;  /* errors go to the same screen as everything else */
    va_start(ap, fmt);
    n = fmt_core(vga_outc, (void *)0, fmt, ap);
    va_end(ap);
    return n;
}

int vfprintf(void *stream, const char *fmt, va_list ap) {
    (void)stream;
    return fmt_core(vga_outc, (void *)0, fmt, ap);
}

int snprintf(char *buf, size_t n, const char *fmt, ...) {
    va_list ap;
    BufOut b;
    int r;
    b.buf = buf;
    b.pos = 0;
    b.cap = n;
    if (n > 0) buf[0] = '\0';
    va_start(ap, fmt);
    r = fmt_core(buf_outc, &b, fmt, ap);
    va_end(ap);
    return r;
}

/* ------------------------------------------------------------------ */
/* Streams and the rest: stubs that are honest about M1's limits.     */
/* ------------------------------------------------------------------ */
void *stdin = (void *)0;
void *stdout = (void *)0;
void *stderr = (void *)0;

int fflush(void *stream) {
    (void)stream;
    return 0;  /* nothing is buffered, so nothing to flush */
}

/* ------------------------------------------------------------------ */
/* PS/2 keyboard (M2) — how a key press becomes a letter.             */
/*                                                                    */
/* The keyboard controller has two ports:                             */
/*   0x60 = data port:   a scancode waits here when a key is pressed  */
/*                       (a "make" code) or released (the same code   */
/*                       + 0x80, a "break" code).                     */
/*   0x64 = status port: bit 0 set means the data port has a byte     */
/*                       waiting; bit 5 set means it came from the    */
/*                       mouse, not the keyboard.                     */
/* The controller translates the keyboard's own scancode set 2 into   */
/* set 1 for us (that translation is on by default), so the codes     */
/* below are scancode set 1 — the table every simple OS uses.         */
/*                                                                    */
/* Polling, not interrupts: fgets() just waits, reading the status    */
/* port until a byte is ready. Interrupts (IRQ1) would need an IDT    */
/* and an interrupt handler — that is a later milestone, not M2.      */
/*                                                                    */
/* What is NOT handled (honestly): arrow keys and other extended      */
/* keys (they arrive with a 0xE0 prefix and are skipped); Tab, Esc,   */
/* Ctrl, Alt and the F-keys (no letter, so ignored); the Caps Lock    */
/* LED is not lit. Left and right Shift are tracked separately, so  */
/* holding one while releasing the other still works.               */
/* ------------------------------------------------------------------ */
#define KB_DATA_PORT   0x60
#define KB_STATUS_PORT 0x64

/* Scancode set 1 -> ASCII, US layout. 0 means "no letter". Letters
   stay lowercase in both tables; kb_getc() flips the case when
   Shift or Caps Lock says so. */
static const char kb_plain[0x59] = {
    0,    0,    '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b', 0,
    'q', 'w',  'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n', 0,   'a', 's',
    'd', 'f',  'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0,   '\\', 'z', 'x', 'c', 'v',
    'b', 'n',  'm', ',', '.', '/', 0,   0,   0,   ' ', 0,   0,   0,   0,   0,   0,
    0,   0,    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,    0,   0,   0,   0,   0,   0,   0
};

static const char kb_shifted[0x59] = {
    0,    0,    '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b', 0,
    'q', 'w',  'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '{', '}', '\n', 0,   'a', 's',
    'd', 'f',  'g', 'h', 'j', 'k', 'l', ':', '"', '~', 0,   '|',  'z', 'x', 'c', 'v',
    'b', 'n',  'm', '<', '>', '?', 0,   0,   0,   ' ', 0,   0,   0,   0,   0,   0,
    0,   0,    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,    0,   0,   0,   0,   0,   0,   0
};

static int kb_shift_l = 0;  /* left Shift is held down */
static int kb_shift_r = 0;  /* right Shift is held down */
static int kb_caps = 0;     /* Caps Lock is toggled on */

/* Read one raw scancode byte from the keyboard, waiting for it.
   Mouse bytes (status bit 5) are thrown away. */
static unsigned char kb_read_code(void) {
    unsigned char status, code;
    for (;;) {
        status = inb(KB_STATUS_PORT);
        if ((status & 0x01) == 0) continue;  /* nothing waiting yet */
        code = inb(KB_DATA_PORT);
        if (status & 0x20) continue;         /* mouse, not keyboard */
        return code;
    }
}

/* One key press as an ASCII character ('\n' for Enter, '\b' for
   Backspace), or 0 for keys that have no letter. Blocks until a key
   is pressed. */
static int kb_getc(void) {
    for (;;) {
        unsigned char code = kb_read_code();
        if (code == 0xE0) {
            /* Extended key (arrows, right Ctrl/Alt, ...): the next
               byte is its real code, and M2 ignores those keys. */
            (void)kb_read_code();
            continue;
        }
        if (code & 0x80) {
            /* Break code — a key was RELEASED. Only Shift matters. */
            if (code == 0xAA) kb_shift_l = 0;
            if (code == 0xB6) kb_shift_r = 0;
            continue;
        }
        switch (code) {
            case 0x2A: kb_shift_l = 1; continue;  /* left Shift down */
            case 0x36: kb_shift_r = 1; continue;  /* right Shift down */
            case 0x3A: kb_caps = !kb_caps; continue;  /* Caps Lock */
            case 0x1C: return '\n';               /* Enter */
            case 0x0E: return '\b';               /* Backspace */
            default: break;
        }
        if (code >= 0x59) continue;  /* outside our table */
        {
            int shift = kb_shift_l || kb_shift_r;
            char c = shift ? kb_shifted[code] : kb_plain[code];
            if (c >= 'a' && c <= 'z' && (shift ^ kb_caps))
                c = (char)(c - 'a' + 'A');  /* Shift XOR Caps = capital */
            if (c) return (unsigned char)c;
        }
        /* a key with no letter (Ctrl, Alt, F-keys, ...) — wait for the next */
    }
}

char *fgets(char *buf, int n, void *stream) {
    int i = 0;
    (void)stream;  /* the keyboard is the only input there is */
    if (n <= 0) return buf;
    for (;;) {
        int c = kb_getc();  /* waits for a key */
        if (c == '\n') {
            if (i < n - 1) buf[i++] = '\n';
            vga_putc('\n');  /* echo the Enter, also to the serial log */
            break;
        }
        if (c == '\b') {
            if (i > 0) {
                i--;
                vga_backspace();  /* erase one letter from the screen */
            }
            continue;
        }
        if (i < n - 1) {
            buf[i++] = (char)c;
            vga_putc((char)c);  /* echo the letter as it is typed */
        }
        /* if the line is full, extra keys are swallowed silently */
    }
    buf[i] = '\0';
    return buf;
}

void exit(int code) {
    (void)code;
    vga_puts("\n[halted]\n");
    for (;;) {
        __asm__ volatile("cli; hlt");
    }
}
