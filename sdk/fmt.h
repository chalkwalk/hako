/* SPDX-License-Identifier: MIT */
/* A small snprintf for apps that format text every audio block: the C library's takes about
 * 50 us a call on this DSP (18,000 cycles: its general machinery, and software doubles for
 * %f), this one a few us. It knows what screens and lab text need:
 *
 *   %s %c %d %i %u %x %X %f %%, the flags - + 0 and space, a width and a precision
 *   (also as *), and the l and ll length letters are skipped (32-bit arguments only)
 *
 * %f is by integers, up to 4 decimals and 4e9 / 10^decimals; %g and %e go to the C
 * library's (slow, but exact: patches are saved with them); anything else is copied as it
 * is. Returns what snprintf would (the length wanted). An app that wants it everywhere
 * defines `#define snprintf fmt_snprintf` after its includes. */

#ifndef FMT_H
#define FMT_H

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdint.h>

static int fmt_vsnprintf(char *out, size_t size, const char *f, va_list ap)
{
    size_t n = 0;
#define FMT_PUT(ch) do { if (n + 1 < size) out[n] = (ch); n++; } while (0)
    for (; *f; f++) {
        char num[24], *p;
        const char *str;
        int left = 0, plus = 0, space = 0, zero = 0, width = 0, prec = -1, len, neg = 0, i;
        if (*f != '%') {
            FMT_PUT(*f);
            continue;
        }
        for (f++;; f++) {
            if (*f == '-') left = 1;
            else if (*f == '+') plus = 1;
            else if (*f == ' ') space = 1;
            else if (*f == '0') zero = 1;
            else break;
        }
        if (*f == '*') {
            width = va_arg(ap, int), f++;
            if (width < 0)
                left = 1, width = -width;
        } else
            for (; *f >= '0' && *f <= '9'; f++)
                width = 10 * width + (*f - '0');
        if (*f == '.') {
            prec = 0, f++;
            if (*f == '*')
                prec = va_arg(ap, int), f++;
            else
                for (; *f >= '0' && *f <= '9'; f++)
                    prec = 10 * prec + (*f - '0');
        }
        while (*f == 'l' || *f == 'h' || *f == 'z')
            f++;
        p = num + sizeof num;               /* digits are built from the end */
        *--p = 0;
        str = p;
        switch (*f) {
        case 'd': case 'i': case 'u': case 'x': case 'X': {
            uint32_t v;
            unsigned base = *f == 'x' || *f == 'X' ? 16 : 10;
            const char *digits = *f == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            if (*f == 'd' || *f == 'i') {
                int32_t s = va_arg(ap, int32_t);
                neg = s < 0;
                v = neg ? 0u - (uint32_t)s : (uint32_t)s;
            } else
                v = va_arg(ap, uint32_t);
            do
                *--p = digits[v % base];
            while (v /= base);
            for (i = (int)(num + sizeof num - 1 - p); i < prec; i++)
                *--p = '0';
            str = p;
            break;
        }
        case 'f': {
            double d = va_arg(ap, double);
            float x = (float)d;
            static const uint32_t scale[5] = { 1, 10, 100, 1000, 10000 };
            uint32_t v;
            int dec = prec < 0 ? 6 : prec, k = 0;
            if (dec > 4)
                dec = 4;
            if (!(x == x)) {
                str = "nan";
                break;
            }
            neg = x < 0;
            if (neg)
                x = -x;
            if (x * (float)scale[dec] > 4e9f)
                x = 4e9f / (float)scale[dec];
            v = (uint32_t)(x * (float)scale[dec] + 0.5f);
            do {
                *--p = (char)('0' + v % 10);
                v /= 10;
                if (++k == dec)
                    *--p = '.';
            } while (v || k <= dec);
            str = p;
            break;
        }
        case 'g': case 'e': {
            double d = va_arg(ap, double);
            if (prec < 0)
                snprintf(num, sizeof num, *f == 'g' ? "%g" : "%e", d);
            else
                snprintf(num, sizeof num, *f == 'g' ? "%.*g" : "%.*e", prec, d);
            if (num[0] == '-')
                neg = 1, str = num + 1;
            else
                str = num;
            break;
        }
        case 's':
            str = va_arg(ap, const char *);
            if (!str)
                str = "(null)";
            break;
        case 'c':
            num[0] = (char)va_arg(ap, int), num[1] = 0;
            str = num;
            break;
        case '%':
            str = "%";
            break;
        default:                            /* not ours: as it is */
            FMT_PUT('%');
            if (!*f)
                f--;
            else
                FMT_PUT(*f);
            continue;
        }
        if (*f == 's') {
            for (len = 0; str[len] && (prec < 0 || len < prec); len++)
                ;
        } else
            for (len = 0; str[len]; len++)
                ;
        {
            int sign = *f != 's' && *f != 'c' && *f != '%' && *f != 'u' && *f != 'x' && *f != 'X'
                       && (neg || plus || space);
            int pad = width - len - sign;
            int zeros = zero && !left && *f != 's' && *f != 'c' ? pad : 0;
            if (!left && !zeros)
                for (; pad > 0; pad--)
                    FMT_PUT(' ');
            if (sign)
                FMT_PUT(neg ? '-' : plus ? '+' : ' ');
            for (; zeros > 0; zeros--, pad--)
                FMT_PUT('0');
            for (i = 0; i < len; i++)
                FMT_PUT(str[i]);
            for (; pad > 0; pad--)
                FMT_PUT(' ');
        }
    }
    if (size)
        out[n < size ? n : size - 1] = 0;
#undef FMT_PUT
    return (int)n;
}

static int fmt_snprintf(char *out, size_t size, const char *f, ...)
{
    va_list ap;
    int n;
    va_start(ap, f);
    n = fmt_vsnprintf(out, size, f, ap);
    va_end(ap);
    return n;
}

#endif
