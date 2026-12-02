// A small printf: %c %s %d %i %u %x %X %o %p %% and %f %e %g, with flags "-0+ #",
// width, precision, and the length modifiers hh h l ll z. Floating point is
// printed through long double scaling, which is plenty for OP_DEBUG output
// (it is not a correctly-rounded dtoa).
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *buf; size_t cap, len;   // snprintf target (buf == NULL: stream through putchar)
} sink_t;

static void emit(sink_t *s, char c) {
    if (s->buf) { if (s->len + 1 < s->cap) s->buf[s->len] = c; }
    else putchar((unsigned char)c);
    s->len++;
}
static void emit_n(sink_t *s, char c, int n) { while (n-- > 0) emit(s, c); }

static void pad_out(sink_t *s, const char *body, int blen, const char *prefix, int plen,
                    int width, int left, int zero) {
    int pad = width - blen - plen;
    if (!left && !zero) emit_n(s, ' ', pad);
    for (int i = 0; i < plen; i++) emit(s, prefix[i]);
    if (!left && zero) emit_n(s, '0', pad);
    for (int i = 0; i < blen; i++) emit(s, body[i]);
    if (left) emit_n(s, ' ', pad);
}

static int utoa_base(uint64_t v, char *out, int base, int upper) {
    char tmp[24]; int n = 0;
    const char *dig = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do { tmp[n++] = dig[v % (unsigned)base]; v /= (unsigned)base; } while (v);
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    return n;
}

static long double pow10_ld(int n) {
    long double r = 1.0L, b = 10.0L;
    unsigned e = n < 0 ? (unsigned)-n : (unsigned)n;
    while (e) { if (e & 1) r *= b; b *= b; e >>= 1; }
    return n < 0 ? 1.0L / r : r;
}

// Digits of |v| rounded to `ndig` significant digits. Returns the decimal exponent
// of the first digit, digits are written to out[0..ndig-1] as ASCII.
static int float_digits(long double v, int ndig, char *out) {
    if (v == 0.0L) { for (int i = 0; i < ndig; i++) out[i] = '0'; return 0; }
    int e10 = 0;
    long double x = v;
    // coarse then fine normalisation into [1,10)
    while (x >= 1e16L)  { x /= 1e16L;  e10 += 16; }
    while (x < 1e-16L)  { x *= 1e16L;  e10 -= 16; }
    while (x >= 10.0L)  { x /= 10.0L;  e10++; }
    while (x < 1.0L)    { x *= 10.0L;  e10--; }
    long double scaled = x * pow10_ld(ndig - 1) + 0.5L;
    uint64_t d = (uint64_t)scaled;
    if (d >= (uint64_t)pow10_ld(ndig)) { d /= 10; e10++; }
    for (int i = ndig - 1; i >= 0; i--) { out[i] = (char)('0' + d % 10); d /= 10; }
    return e10;
}

static int fmt_float(char *out, long double v, char conv, int prec, int alt) {
    int n = 0;
    if (v != v) { memcpy(out, "nan", 3); return 3; }
    if (v > 1e4000L) { memcpy(out, "inf", 3); return 3; }
    if (prec < 0) prec = 6;
    char dg[24];
    int upper = (conv == 'E' || conv == 'G');
    char lc = (char)(conv | 0x20);

    if (lc == 'g') {
        int P = prec == 0 ? 1 : (prec > 17 ? 17 : prec);
        int e10 = float_digits(v, P, dg);
        int nd = P;
        if (!alt) while (nd > 1 && dg[nd - 1] == '0') nd--;
        if (e10 < -4 || e10 >= P) {
            out[n++] = dg[0];
            if (nd > 1) { out[n++] = '.'; for (int i = 1; i < nd; i++) out[n++] = dg[i]; }
            out[n++] = upper ? 'E' : 'e';
            out[n++] = e10 < 0 ? '-' : '+';
            int ae = e10 < 0 ? -e10 : e10;
            if (ae < 10) out[n++] = '0';
            n += utoa_base((uint64_t)ae, out + n, 10, 0);
        } else if (e10 >= 0) {
            for (int i = 0; i <= e10; i++) out[n++] = i < nd ? dg[i] : '0';
            if (nd > e10 + 1) { out[n++] = '.'; for (int i = e10 + 1; i < nd; i++) out[n++] = dg[i]; }
        } else {
            out[n++] = '0'; out[n++] = '.';
            for (int i = 0; i < -e10 - 1; i++) out[n++] = '0';
            for (int i = 0; i < nd; i++) out[n++] = dg[i];
        }
    } else if (lc == 'e') {
        int P = (prec > 17 ? 17 : prec) + 1;
        int e10 = float_digits(v, P, dg);
        out[n++] = dg[0];
        if (P > 1) { out[n++] = '.'; for (int i = 1; i < P; i++) out[n++] = dg[i]; }
        out[n++] = upper ? 'E' : 'e';
        out[n++] = e10 < 0 ? '-' : '+';
        int ae = e10 < 0 ? -e10 : e10;
        if (ae < 10) out[n++] = '0';
        n += utoa_base((uint64_t)ae, out + n, 10, 0);
    } else { // 'f'
        if (prec > 9) prec = 9;
        long double scaled = v * pow10_ld(prec) + 0.5L;
        if (scaled >= 1.8e19L) { memcpy(out, "big", 3); return 3; }
        uint64_t d = (uint64_t)scaled;
        char tmp[32];
        int tn = utoa_base(d, tmp, 10, 0);
        while (tn <= prec) { memmove(tmp + 1, tmp, (size_t)tn); tmp[0] = '0'; tn++; }
        for (int i = 0; i < tn - prec; i++) out[n++] = tmp[i];
        if (prec > 0 || alt) out[n++] = '.';
        for (int i = tn - prec; i < tn; i++) out[n++] = tmp[i];
    }
    return n;
}

static int vformat(sink_t *s, const char *f, va_list ap) {
    for (; *f; f++) {
        if (*f != '%') { emit(s, *f); continue; }
        f++;
        int left = 0, zero = 0, plus = 0, space = 0, alt = 0;
        for (;; f++) {
            if (*f == '-') left = 1; else if (*f == '0') zero = 1; else if (*f == '+') plus = 1;
            else if (*f == ' ') space = 1; else if (*f == '#') alt = 1; else break;
        }
        int width = 0, prec = -1;
        if (*f == '*') { width = va_arg(ap, int); if (width < 0) { left = 1; width = -width; } f++; }
        else while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        if (*f == '.') {
            f++; prec = 0;
            if (*f == '*') { prec = va_arg(ap, int); f++; }
            else while (*f >= '0' && *f <= '9') prec = prec * 10 + (*f++ - '0');
        }
        int lng = 0;   // 0 int, 1 long, 2 long long, -1 short, -2 char, 3 size_t
        for (;; f++) {
            if (*f == 'l') lng = lng == 1 ? 2 : 1;
            else if (*f == 'h') lng = lng == -1 ? -2 : -1;
            else if (*f == 'z') lng = 3;
            else break;
        }
        char conv = *f;
        if (!conv) break;
        char body[64]; const char *bp = body; int blen = 0;
        char prefix[3]; int plen = 0;

        switch (conv) {
        case '%': emit(s, '%'); continue;
        case 'c': body[0] = (char)va_arg(ap, int); blen = 1; zero = 0; break;
        case 's': {
            const char *str = va_arg(ap, const char *);
            if (!str) str = "(null)";
            blen = (int)strlen(str);
            if (prec >= 0 && blen > prec) blen = prec;
            bp = str; zero = 0; break;
        }
        case 'd': case 'i': {
            int64_t v;
            if (lng == 2) v = va_arg(ap, long long);
            else if (lng == 1 || lng == 3) v = va_arg(ap, long);
            else v = va_arg(ap, int);
            if (lng == -1) v = (int16_t)v; else if (lng == -2) v = (int8_t)v;
            uint64_t u = v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
            if (v < 0) prefix[plen++] = '-'; else if (plus) prefix[plen++] = '+'; else if (space) prefix[plen++] = ' ';
            blen = utoa_base(u, body, 10, 0);
            if (prec >= 0) { zero = 0; while (blen < prec && blen < 60) { memmove(body + 1, body, (size_t)blen); body[0] = '0'; blen++; } }
            break;
        }
        case 'u': case 'x': case 'X': case 'o': case 'p': {
            uint64_t v;
            if (conv == 'p') { v = (uintptr_t)va_arg(ap, void *); alt = 1; conv = 'x'; }
            else if (lng == 2) v = va_arg(ap, unsigned long long);
            else if (lng == 1 || lng == 3) v = va_arg(ap, unsigned long);
            else v = va_arg(ap, unsigned int);
            if (lng == -1) v = (uint16_t)v; else if (lng == -2) v = (uint8_t)v;
            int base = conv == 'o' ? 8 : (conv == 'u' ? 10 : 16);
            if (alt && v && base == 16) { prefix[plen++] = '0'; prefix[plen++] = conv; }
            blen = utoa_base(v, body, base, conv == 'X');
            if (prec >= 0) { zero = 0; while (blen < prec && blen < 60) { memmove(body + 1, body, (size_t)blen); body[0] = '0'; blen++; } }
            break;
        }
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': {
            double dv = va_arg(ap, double);
            int neg = dv < 0 || (dv == 0 && 1.0 / dv < 0);
            long double v = neg ? -(long double)dv : (long double)dv;
            if (neg) prefix[plen++] = '-'; else if (plus) prefix[plen++] = '+'; else if (space) prefix[plen++] = ' ';
            blen = fmt_float(body, v, conv, prec, alt);
            if (dv != dv || v > 1e4000L) zero = 0;
            break;
        }
        default:   // unknown conversion: print it verbatim
            emit(s, '%'); emit(s, conv); continue;
        }
        pad_out(s, bp, blen, prefix, plen, width, left, zero && !left);
    }
    return (int)s->len;
}

int vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap) {
    sink_t s = { buf, cap, 0 };
    int n = vformat(&s, fmt, ap);
    if (buf && cap) buf[s.len < cap ? s.len : cap - 1] = '\0';
    return n;
}
int snprintf(char *buf, size_t cap, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, cap, fmt, ap);
    va_end(ap); return n;
}
int vprintf(const char *fmt, va_list ap) {
    sink_t s = { NULL, 0, 0 };
    return vformat(&s, fmt, ap);
}
int printf(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int n = vprintf(fmt, ap);
    va_end(ap); return n;
}
int kprintf(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    printf("[kernel] ");
    int n = vprintf(fmt, ap);
    va_end(ap); return n;
}
int puts(const char *s) { while (*s) putchar((unsigned char)*s++); putchar('\n'); return 0; }
