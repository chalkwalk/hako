/* SPDX-License-Identifier: MIT */
/* A framebuffer in RAM for apps that draw more than text, sent to the panel a little at a
 * time so the audio keeps its deadline. Draw with the fb_* functions (they mark 16 × 16 px
 * tiles dirty), then call fb_flush(cycles) once per audio block: it sends the changed runs
 * of the dirty tiles' rows until the cycle budget is spent, and goes on from there next time.
 * The panel takes about 0.5 µs a pixel (LIDD writes), so a full repaint is about 40 ms of
 * writes, spread over the blocks.
 *
 * With FB_DMA defined, the LCD controller's DMA sends them instead (lcd.h lcd_dma): each call
 * copies the changed part of one band of tiles (at most 240 x 16) to a staging buffer, starts
 * the transfer and returns; the bus works while the CPU does the next block. The CPU's share
 * is then the compare and the copy. Whoever uses it polls lcd_dma_busy() often (app.h's
 * AUDIO_IDLE does, while waiting for a block), or a finished transfer is sent again.
 *
 * Include after lcd.h and text.h (for the 15 px font). Colours are lcd.h's BGR565
 * words. Coordinates are clipped to the screen. */

#define FB_TILE         16
#define FB_TX           (W / FB_TILE)       /* 15 */
#define FB_TY           (H / FB_TILE)       /* 20 */
#define FB_CLEAR        0xFFFFu             /* fb_text's bg: leave the background */

static uint16_t fb[W * H] NOINIT ALIGNED(8); /* what is wanted (pairs of pixels stored as words) */
static uint16_t fb_shown[W * H] NOINIT ALIGNED(8);  /* what the panel shows */
static uint8_t fb_dirty[FB_TY][FB_TX] ALIGNED(4);
static unsigned fb_next;                    /* the tile fb_flush goes on from */

#ifndef FB_CYCLES
#define FB_CYCLES()     TSCL
#endif

static void fb_mark(int x0, int y0, int x1, int y1)    /* inclusive, clipped */
{
    int tx, ty;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= W) x1 = W - 1;
    if (y1 >= H) y1 = H - 1;
    for (ty = y0 / FB_TILE; ty <= y1 / FB_TILE && x0 <= x1; ty++)
        for (tx = x0 / FB_TILE; tx <= x1 / FB_TILE; tx++)
            fb_dirty[ty][tx] = 1;
}

/* The panel's state is unknown (at start, after other drawing): send everything again. */
static void fb_invalidate(void)
{
    unsigned i;
    for (i = 0; i < W * H; i++)
        fb_shown[i] = ~fb[i];
    memset(fb_dirty, 1, sizeof fb_dirty);
}

static void fb_rect(int x, int y, int w, int h, uint16_t c)
{
    int x1 = x + w - 1, y1 = y + h - 1, i, j;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 >= W) x1 = W - 1;
    if (y1 >= H) y1 = H - 1;
    if (x > x1 || y > y1)
        return;
    for (j = y; j <= y1; j++) {             /* four pixels a store where they line up (fb is */
        uint16_t *p = fb + j * W;           /* written through to memory: stores are the cost) */
        uint32_t c2 = (uint32_t)c << 16 | c;
        uint64_t c4 = (uint64_t)c2 << 32 | c2, *q;
        i = x;
        while ((i & 3) && i <= x1)
            p[i++] = c;
        for (q = (uint64_t *)(p + i); i + 3 <= x1; i += 4)
            *q++ = c4;
        while (i <= x1)
            p[i++] = c;
    }
    fb_mark(x, y, x1, y1);
}

/* A row from x0 to x1 (inclusive), clipped: for the rings, without fb_rect's tile loops. */
static void fb_hspan(int x0, int x1, int y, uint16_t c)
{
    uint16_t *p;
    int i, t;
    if ((unsigned)y >= H)
        return;
    if (x0 < 0) x0 = 0;
    if (x1 >= W) x1 = W - 1;
    if (x0 > x1)
        return;
    p = fb + y * W;
    for (i = x0; i <= x1; i++)
        p[i] = c;
    for (t = x0 / FB_TILE; t <= x1 / FB_TILE; t++)
        fb_dirty[y / FB_TILE][t] = 1;
}

static void fb_pixel(int x, int y, uint16_t c)
{
    if ((unsigned)x < W && (unsigned)y < H) {
        fb[y * W + x] = c;
        fb_dirty[y / FB_TILE][x / FB_TILE] = 1;
    }
}

static void fb_frame(int x, int y, int w, int h, uint16_t c)    /* a 1 px outline */
{
    fb_rect(x, y, w, 1, c);
    fb_rect(x, y + h - 1, w, 1, c);
    fb_rect(x, y, 1, h, c);
    fb_rect(x + w - 1, y, 1, h, c);
}

static void fb_line(int x0, int y0, int x1, int y1, uint16_t c)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (;;) {
        fb_pixel(x0, y0, c);
        if (x0 == x1 && y0 == y1)
            break;
        int e2 = 2 * e;                     /* both tests on the error before either step: */
        if (e2 >= dy) { e += dy; x0 += sx; }  /* with e changed between, some slopes never land */
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}

/* The rows of a ring between r_in and r (a disc for r_in 0): for row y, the pixels with
 * r_in² - r_in <= x² + y² <= r² + r are x in [-xo, xo] without (-xi, xi) (xi -1: none
 * left out). Only the ring's own pixels are visited, not the square around it. */
static int fb_ring_row(int y, int r, int r_in, int *xo, int *xi)
{
    int yy = y * y, ro = r * r + r, ri = r_in * r_in - r_in;
    if (yy > ro)
        return 0;
    while (*xo * *xo + yy > ro)
        --*xo;
    while ((*xo + 1) * (*xo + 1) + yy <= ro)
        ++*xo;
    if (yy >= ri)                           /* the hole doesn't reach this row */
        *xi = -1;
    else {
        if (*xi < 0)
            *xi = 0;
        while (*xi > 0 && *xi * *xi + yy >= ri)
            --*xi;
        while ((*xi + 1) * (*xi + 1) + yy < ri)
            ++*xi;
    }
    return 1;
}

/* A disc (r_in = 0) or a ring between r_in and r. */
static void fb_ring(int cx, int cy, int r, int r_in, uint16_t c)
{
    int y, xo = 0, xi = -1;
    for (y = -r; y <= r; y++) {
        if (!fb_ring_row(y, r, r_in, &xo, &xi))
            continue;
        if (xi < 0)
            fb_hspan(cx - xo, cx + xo, cy + y, c);
        else if (xi < xo) {
            fb_hspan(cx - xo, cx - xi - 1, cy + y, c);
            fb_hspan(cx + xi + 1, cx + xo, cy + y, c);
        }
    }
}

/* An arc of the ring between r_in and r: from angle a0 clockwise by span (radians, 0 = up,
 * span up to 2π). Points are tested against the two edges by cross products: no trig per
 * pixel, and only the ring's pixels are tested. */
static void fb_arc(int cx, int cy, int r, int r_in, float a0, float span, uint16_t c)
{
    /* the edges' directions in 1/65536ths: the tests are integer (a pixel at most differs
     * from the float test, on an edge) */
    int32_t ux = (int32_t)(65536.0f * sinf(a0)), uy = (int32_t)(-65536.0f * cosf(a0));
    int32_t vx = (int32_t)(65536.0f * sinf(a0 + span)), vy = (int32_t)(-65536.0f * cosf(a0 + span));
    int x, y, big = span > 3.14159265f, xo = 0, xi = -1, part, bx0 = -r, bx1 = r, by0 = -r, by1 = r;
    if (span <= 0)
        return;
    if (span >= 6.2831853f) {
        fb_ring(cx, cy, r, r_in, c);
        return;
    }
    if (!big) {                             /* a short arc: only the rows and columns around it */
        float e[4][2] = { { sinf(a0) * r, -cosf(a0) * r }, { sinf(a0) * r_in, -cosf(a0) * r_in },
                          { sinf(a0 + span) * r, -cosf(a0 + span) * r }, { sinf(a0 + span) * r_in, -cosf(a0 + span) * r_in } };
        float lo_x = e[0][0], hi_x = e[0][0], lo_y = e[0][1], hi_y = e[0][1];
        int k;
        for (k = 1; k < 4; k++) {
            if (e[k][0] < lo_x) lo_x = e[k][0];
            if (e[k][0] > hi_x) hi_x = e[k][0];
            if (e[k][1] < lo_y) lo_y = e[k][1];
            if (e[k][1] > hi_y) hi_y = e[k][1];
        }
        for (k = 0; k < 4; k++) {           /* up, right, down, left: the arc's widest where it passes one */
            float d = 1.5707963f * k - a0;
            while (d < 0)
                d += 6.2831853f;
            while (d >= 6.2831853f)
                d -= 6.2831853f;
            if (d <= span) {
                if (k == 0) lo_y = (float)-r;
                if (k == 1) hi_x = (float)r;
                if (k == 2) hi_y = (float)r;
                if (k == 3) lo_x = (float)-r;
            }
        }
        bx0 = (int)lo_x - 2, bx1 = (int)hi_x + 2, by0 = (int)lo_y - 2, by1 = (int)hi_y + 2;
    }
    for (y = by0 < -r ? -r : by0; y <= (by1 > r ? r : by1); y++) {
        if (!fb_ring_row(y, r, r_in, &xo, &xi))
            continue;
        if ((unsigned)(cy + y) >= H)
            continue;
        for (part = 0; part < (xi < 0 ? 1 : 2); part++) {
            int x0 = xi < 0 ? -xo : part ? xi + 1 : -xo, x1 = xi < 0 ? xo : part ? xo : -xi - 1;
            int32_t s0, s1;
            uint16_t *p = fb + (cy + y) * W + cx;
            int lo = W, hi = -1;
            if (x0 < bx0)
                x0 = bx0;
            if (x1 > bx1)
                x1 = bx1;
            s0 = ux * y - uy * x0, s1 = vx * y - vy * x0;   /* stepped along the row */
            for (x = x0; x <= x1; x++, s0 -= uy, s1 -= vy)
                /* s0 >= 0: clockwise of the start (screen y down); s1 <= 0: not past the end */
                if ((big ? (s0 >= 0 || s1 <= 0) : (s0 >= 0 && s1 <= 0)) && (unsigned)(cx + x) < W) {
                    p[x] = c;
                    if (cx + x < lo) lo = cx + x;
                    hi = cx + x;
                }
            if (hi >= 0)
                fb_mark(lo, cy + y, hi, cy + y);
        }
    }
}

/* Text in the 15 px font at scale 1 or 2; bg FB_CLEAR leaves the background. Returns the
 * width drawn. */
static int fb_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int scale)
{
    int x0 = x;
    for (; *s; s++) {
        unsigned ch = (unsigned char)*s, col, r, w;
        if (ch < 0x20 || ch > 0x7E)
            ch = '?';
        ch -= 0x20;
        w = FONT15_W[ch];
        if (x >= 0 && y >= 0 && x + scale * ((int)w + 1) <= W && y + scale * FONT15_H <= H) {
            uint16_t *p = fb + y * W + x;   /* on screen: straight into fb */
            for (col = 0; col <= w; col++) {
                unsigned bits = col < w ? FONT15_COLS[ch][col] : 0;
                for (r = 0; r < FONT15_H; r++) {
                    uint16_t *q;
                    if (!(bits >> r & 1) && bg == FB_CLEAR)
                        continue;
                    q = p + scale * (r * W + col);
                    q[0] = bits >> r & 1 ? fg : bg;
                    if (scale == 2)
                        q[1] = q[W] = q[W + 1] = q[0];
                }
            }
            fb_mark(x, y, x + scale * ((int)w + 1) - 1, y + scale * FONT15_H - 1);
            x += scale * (w + 1);
            continue;
        }
        for (col = 0; col <= w; col++)
            for (r = 0; r < FONT15_H; r++) {
                int on = col < w && FONT15_COLS[ch][col] >> r & 1;
                if (on || bg != FB_CLEAR) {
                    uint16_t c = on ? fg : bg;
                    if (scale == 1)
                        fb_pixel(x + col, y + r, c);
                    else
                        fb_rect(x + scale * col, y + scale * r, scale, scale, c);
                }
            }
        x += scale * (w + 1);
    }
    return x - x0;
}

static int fb_text_width(const char *s, int scale)
{
    int n = 0;
    for (; *s; s++) {
        unsigned ch = (unsigned char)*s;
        n += FONT15_W[(ch < 0x20 || ch > 0x7E ? '?' : ch) - 0x20] + 1;
    }
    return n * scale;
}

static void fb_text_centre(int cx, int y, const char *s, uint16_t fg, uint16_t bg, int scale)
{
    fb_text(cx - fb_text_width(s, scale) / 2, y, s, fg, bg, scale);
}

#ifdef FB_DMA
#if defined(__GNUC__)
typedef uint64_t __attribute__((may_alias)) fb_u64;   /* (pixels read 4 at a time: GCC's strict aliasing) */
#else
typedef uint64_t fb_u64;
#endif
static uint16_t fb_stage[W * FB_TILE] NOINIT ALIGNED(64);  /* what the DMA reads: one band's box */
static unsigned fb_dma_n, fb_dma_px;        /* transfers started, pixels in them */
static unsigned fb_more, fb_dma_idle;       /* a transfer started since all was sent; ones started by fb_idle */
static unsigned fb_dma_put_off;             /* calls that sent nothing for want of time */
static unsigned fb_dma_split;               /* bands sent in parts (the rest waited) */
static uint32_t fb_px16 = 720;              /* a pixel's copy and start, learned: cycles x 16 (the worst seen, easing down) */
#ifndef FB_DMA_MIN
#define FB_DMA_MIN      40000u              /* a band's compare at worst (~0.1 ms): less, and nothing is looked at */
#endif
#define FB_DMA_FIXED    3000u               /* a transfer's own cost, whatever its size (the window, the start) */
#define FB_CMP_TILE     2500u               /* a dirty tile's compare at worst (16 rows) */

/* Whether a tile from band ty down waits to be sent. */
static int fb_bands_dirty(unsigned ty)
{
    unsigned tx;
    for (; ty < FB_TY; ty++)
        for (tx = 0; tx < FB_TX; tx++)
            if (fb_dirty[ty][tx])
                return 1;
    return 0;
}

/* The next flush from the first band from ty down that waits (what the player is changing first:
 * the rest keeps its place, dirty). The first dirty one, not ty: a flush with little budget looks
 * at one band a call, so set to ty each pass it looked at a clean one and never got further (a
 * knob's ring 3 bands down waited 0.4 s, 2026-11-21). */
static void fb_first(unsigned ty)
{
    unsigned tx;
    for (; ty < FB_TY; ty++)
        for (tx = 0; tx < FB_TX; tx++)
            if (fb_dirty[ty][tx]) {
                fb_next = ty * FB_TX;
                return;
            }
}

/* Whether anything waits to be sent: 75 words */
static int fb_any_dirty(void)
{
    const uint32_t *d = (const uint32_t *)fb_dirty;
    unsigned i, any = 0;
    for (i = 0; i < sizeof fb_dirty / 4; i++)
        any |= d[i];
    return any != 0;
}

/* 1 when all is on the panel. Otherwise at most one transfer is started: the box round the
 * changed pixels of the next band (row of tiles) that has any, or as many of its rows as fit
 * `budget` cycles at the learned cost a pixel; the other rows stay dirty for the next call.
 * Until 2026-11-15 a whole band went whatever the budget: up to 0.47 ms where 0.05-0.2 was
 * given, at a page change at 70 % (perf_check's late blocks). The call returns at once while
 * a transfer runs. */
static int fb_flush(uint32_t budget)
{
    unsigned looked;
    uint32_t t0 = FB_CYCLES();
    if (lcd_dma_busy())
        return 0;
    if (budget < FB_DMA_MIN) {
        /* Less than a whole band's compare: the next band still, when its own dirty tiles'
         * compare and a few rows fit. At 80-90 % the flush had 0.05 ms a pass and the waits
         * less than 0.2: a turned knob's three tiles waited up to 0.6 s for a longer wait,
         * though they cost 0.03 ms to look at and a row 0.01 to send (2026-11-21). */
        unsigned ty = fb_next / FB_TX % FB_TY, tx, n = 0;
        for (tx = 0; tx < FB_TX; tx++)
            n += fb_dirty[ty][tx] != 0;
        if (!n && !fb_any_dirty())
            return fb_more = 0, 1;
        if (!n || budget < FB_DMA_FIXED + n * FB_CMP_TILE + 4u * n * FB_TILE * fb_px16 / 16u) {
            fb_more = 1, fb_dma_put_off++;  /* (fb_idle looks for it in the wait) */
            return 0;
        }
    }
    for (looked = 0; looked < FB_TY; looked++) {
        unsigned ty = fb_next / FB_TX % FB_TY, tx, row, x0 = W, x1 = 0, y0 = H, y1 = 0, w, h, y, fit;
        uint32_t spent, t1;
        if (looked && FB_CYCLES() - t0 + FB_DMA_MIN > budget) {
            /* Bands drawn again the same cost their compare and send nothing: at a page change
             * 0.52 ms went that way where 0.25 was given, and the next block came late
             * (2026-11-16). The rest waits for the next call. */
            fb_next = ty * FB_TX, fb_more = 1, fb_dma_put_off++;
            return 0;
        }
        fb_next = (ty + 1) % FB_TY * FB_TX;
        for (tx = 0; tx < FB_TX; tx++) {
            if (!fb_dirty[ty][tx])
                continue;
            fb_dirty[ty][tx] = 0;           /* (all of it goes now, or is marked again below) */
            for (row = 0; row < FB_TILE; row++) {
                unsigned yy = ty * FB_TILE + row, xs = tx * FB_TILE, a, b;
                const uint16_t *want = fb + yy * W, *shown = fb_shown + yy * W;
                const fb_u64 *w8 = (const fb_u64 *)(want + xs), *s8 = (const fb_u64 *)(shown + xs);
                if (!((w8[0] ^ s8[0]) | (w8[1] ^ s8[1]) | (w8[2] ^ s8[2]) | (w8[3] ^ s8[3])))
                    continue;               /* (the row in one test: a pixel at a time, a band took 0.4 ms) */
                for (a = xs; want[a] == shown[a]; a++)
                    ;
                for (b = xs + FB_TILE - 1; want[b] == shown[b]; b--)
                    ;
                x0 = a < x0 ? a : x0, x1 = b > x1 ? b : x1;
                y0 = yy < y0 ? yy : y0, y1 = yy > y1 ? yy : y1;
            }
        }
        if (x0 > x1)
            continue;                       /* drawn again the same: nothing to send */
        x0 &= ~1u, x1 |= 1u;                /* whole words: the copy's pairs, the DMA's 4-byte rows */
        w = x1 - x0 + 1, h = y1 - y0 + 1;
        spent = FB_CYCLES() - t0;           /* the rows that fit what is left (a division a call) */
        fit = budget > spent + FB_DMA_FIXED ? (unsigned)((budget - spent - FB_DMA_FIXED) * 16u / (w * fb_px16 + 1)) : 0;
        if (fit < h) {                      /* the rest of the box waits: its tiles dirty again */
            for (tx = x0 / FB_TILE; tx <= x1 / FB_TILE; tx++)
                fb_dirty[ty][tx] = 1;
            fb_next = ty * FB_TX;           /* (and this band goes on next) */
            fb_more = 1;
            if (!fit) {
                fb_dma_put_off++;
                return 0;
            }
            h = fit, fb_dma_split++;
        }
        t1 = FB_CYCLES();
        for (y = 0; y < h; y++) {           /* (clean tiles inside the box already match) */
            const uint32_t *src = (const uint32_t *)(fb + (y0 + y) * W + x0);
            uint32_t *st = (uint32_t *)(fb_stage + y * w), *sh = (uint32_t *)(fb_shown + (y0 + y) * W + x0);
            unsigned i;
            for (i = 0; i < w / 2; i++)
                st[i] = sh[i] = src[i];
        }
        lcd_dma(fb_stage, x0, y0, w, h);
        t1 = FB_CYCLES() - t1;              /* learn: up at once to the worst, down slowly */
        t1 = t1 > FB_DMA_FIXED ? (t1 - FB_DMA_FIXED) * 16u / (w * h) : 0;
        fb_px16 = t1 > fb_px16 ? t1 : fb_px16 - (fb_px16 - t1) / 32u;
        fb_dma_n++, fb_dma_px += w * h, fb_more = 1;
        return 0;
    }
    fb_more = 0;
    return 1;
}

/* While the app waits (app.h's app_idle_hook, through the app): the next band, or what of it
 * fits `budget` cycles, as soon as one is done, so a big change keeps the bus busy instead of
 * one band a block. Nothing to do costs one test. */
static void fb_idle(uint32_t budget)
{
    unsigned n = fb_dma_n;
    if (fb_more && !lcd_dma_busy()) {
        fb_flush(budget);
        fb_dma_idle += fb_dma_n - n;
    }
}
#else
/* Send changed pixels until about `budget` cycles have passed; 1 when all is sent. Each
 * dirty tile's rows are compared with what the panel shows, and each row's changed span
 * is written as one window. */
static int fb_flush(uint32_t budget)
{
    uint32_t t0 = FB_CYCLES();
    unsigned looked;
    for (looked = 0; looked < FB_TX * FB_TY; looked++) {
        unsigned t = fb_next, tx = t % FB_TX, ty = t / FB_TX, row;
        if (fb_dirty[ty][tx]) {
            for (row = 0; row < FB_TILE; row++) {
                unsigned y = ty * FB_TILE + row, x0 = tx * FB_TILE, a, b, i;
                const uint16_t *want = fb + y * W;
                uint16_t *shown = fb_shown + y * W;
                for (a = x0; a < x0 + FB_TILE && want[a] == shown[a]; a++)
                    ;
                if (a == x0 + FB_TILE)
                    continue;
                for (b = x0 + FB_TILE - 1; want[b] == shown[b]; b--)
                    ;
                lcd_window(a, y, b - a + 1, 1);
                for (i = a; i <= b; i++)
                    dcs_data(shown[i] = want[i]);
                if (FB_CYCLES() - t0 > budget)
                    return 0;               /* this tile stays dirty: its sent rows now match */
            }
            fb_dirty[ty][tx] = 0;
        }
        fb_next = (fb_next + 1) % (FB_TX * FB_TY);
        if (FB_CYCLES() - t0 > budget)
            return 0;
    }
    return 1;
}
#endif
