/* Renderer. The game is a set of still 800x600 screens: the backgrounds and tiles of a room are put together once at full size and
 * shrunk as one picture (no seams between tiles); each frame copies that and draws the moving things on it. */
#include "render.h"
#include "plat.h"
#include "ui.h"
#include <math.h>
#include <pthread.h>
#include <sys/resource.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static double zx = 0.6, zy = 0.6;            /* room -> screen */
static int ofx = 80, ofy = 0, vw = 480, vh = 360, mode;
static uint16_t* fb;
static uint16_t* layer;                      /* the shrunk still picture of layer_room */
static int layer_room = -1;
static int font_scale = 1; static uint16_t font_color = 0xFFFF;

static inline uint16_t pack(int r, int g, int b) { return (uint16_t)((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3); }
static inline void put(uint16_t* d, int r, int g, int b, int a) {          /* a: 0..255 */
    if (a >= 255) { *d = pack(r, g, b); return; }
    {
        unsigned v = *d; int dr = (v >> 8) & 0xF8, dg = (v >> 3) & 0xFC, db = (v << 3) & 0xF8;
        a += a >> 7;
        dr += ((r - dr) * a) >> 8; dg += ((g - dg) * a) >> 8; db += ((b - db) * a) >> 8;
        *d = pack(dr, dg, db);
    }
}
static int sround(double v) { return (int)floor(v + 0.5); }

void r_set_mode(int stretched) {
    int i, k;
    if (stretched == mode) return;
    mode = stretched;
    vw = stretched ? SCR_W : 480; vh = 360; zx = vw / 800.0; zy = vh / 600.0; ofx = (SCR_W - vw) / 2; ofy = 0;
    layer_room = -1;
    if (W.g) for (i = 0; i < W.g->nsprite; i++) for (k = 0; k < W.g->sprite[i].nf; k++) { GFrame* f = &W.g->sprite[i].f[k]; free(f->sc); f->sc = NULL; }
}
void r_room_to_screen(double x, double y, int* sx, int* sy) { *sx = ofx + sround(x * zx); *sy = ofy + sround(y * zy); }

/* a picture (BGRA) shrunk to dw x dh by area averaging, colours weighted by alpha */
static uint8_t* shrink(const uint8_t* src, int sw, int sh, int dw, int dh) {
    uint8_t* d = calloc((size_t)dw * dh, 4);
    double fx = (double)sw / dw, fy = (double)sh / dh;
    int x, y;
    if (!d) return NULL;
    for (y = 0; y < dh; y++) {
        double y0 = y * fy, y1 = (y + 1) * fy;
        int iy0 = (int)y0, iy1 = (int)ceil(y1);
        if (iy1 > sh) iy1 = sh;
        for (x = 0; x < dw; x++) {
            double x0 = x * fx, x1 = (x + 1) * fx;
            float wsum = 0, asum = 0, rs = 0, gs = 0, bs = 0;
            int ix0 = (int)x0, ix1 = (int)ceil(x1), sy, sx;
            if (ix1 > sw) ix1 = sw;
            for (sy = iy0; sy < iy1; sy++) {
                float wy = (float)((sy + 1 < y1 ? sy + 1 : y1) - (sy > y0 ? sy : y0));
                const uint8_t* row = src + (size_t)sy * sw * 4;
                for (sx = ix0; sx < ix1; sx++) {
                    float w = (float)((sx + 1 < x1 ? sx + 1 : x1) - (sx > x0 ? sx : x0)) * wy, a = row[sx * 4 + 3] * w;
                    wsum += w; asum += a;
                    bs += row[sx * 4] * a; gs += row[sx * 4 + 1] * a; rs += row[sx * 4 + 2] * a;
                }
            }
            if (asum > 0 && wsum > 0) {
                uint8_t* o = d + ((size_t)y * dw + x) * 4;
                o[0] = (uint8_t)(bs / asum + 0.5f); o[1] = (uint8_t)(gs / asum + 0.5f); o[2] = (uint8_t)(rs / asum + 0.5f); o[3] = (uint8_t)(asum / wsum + 0.5f);
            }
        }
    }
    return d;
}
/* a light unsharp mask on a shrunk picture: averaging softens pixel art and its baked-in lettering */
static void sharpen(uint8_t* d, int w, int h, int opaque) {
    uint8_t* src;
    int x, y, c;
    if (w < 3 || h < 3) return;
    src = malloc((size_t)w * h * 4);
    if (!src) return;
    memcpy(src, d, (size_t)w * h * 4);
    for (y = 1; y < h - 1; y++) for (x = 1; x < w - 1; x++) {
        const uint8_t* p = src + ((size_t)y * w + x) * 4;
        const uint8_t *n = p - (size_t)w * 4, *s = p + (size_t)w * 4;
        uint8_t* o = d + ((size_t)y * w + x) * 4;
        if (!opaque && (n[-1] < 255 || n[3] < 255 || n[7] < 255 || p[-1] < 255 || p[3] < 255 || p[7] < 255 || s[-1] < 255 || s[3] < 255 || s[7] < 255)) continue;   /* edges of cut-outs stay as they are */
        for (c = 0; c < 3; c++) {
            int acc = n[c - 4] + 2 * n[c] + n[c + 4] + 2 * p[c - 4] + 4 * p[c] + 2 * p[c + 4] + s[c - 4] + 2 * s[c] + s[c + 4];
            int v = p[c] + (p[c] * 16 - acc) / 24;
            o[c] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
    }
    free(src);
}

/* The same area average as shrink(), for the opaque 800x600 still picture, in integers: the screen sizes are simple fractions of the
 * room (3/5, 4/5), so each new pixel is a small whole-number mix of the old ones. Much faster on the device, same result.
 * NULL if the sizes are not that simple (the caller then uses shrink()). */
#define MAXTAP 4
static int gcd(int a, int b) { while (b) { int t = a % b; a = b; b = t; } return a; }
typedef struct { int first, n, w[MAXTAP]; } Span;
static int spans(Span* out, int src, int dst) {          /* returns the weights' total, 0 if it needs too many of them */
    int g = gcd(src, dst), one = dst / g, step = src / g, d, k;          /* an old pixel is `one` units wide, a new one `step` */
    for (d = 0; d < dst; d++) {
        int lo = d * step, hi = lo + step;
        out[d].first = lo / one; out[d].n = (hi - 1) / one - lo / one + 1;
        if (out[d].n > MAXTAP) return 0;
        for (k = 0; k < out[d].n; k++) {
            int a = (out[d].first + k) * one, b = a + one;
            out[d].w[k] = (b < hi ? b : hi) - (a > lo ? a : lo);
        }
    }
    return step;
}
static uint8_t* shrink_still(const uint8_t* src, int sw, int sh, int dw, int dh) {
    Span *ax = malloc(sizeof(Span) * (size_t)dw), *ay = malloc(sizeof(Span) * (size_t)dh);
    uint16_t* wide = NULL;
    uint8_t *d = NULL, *lut = NULL;
    int tx, ty, x, y, k, total;
    if (!ax || !ay) goto done;
    tx = spans(ax, sw, dw); ty = spans(ay, sh, dh); total = tx * ty;
    if (!tx || !ty || total > 256) goto done;
    wide = malloc(sizeof(uint16_t) * 3 * (size_t)dw * sh);
    lut = malloc((size_t)total * 255 + 1);
    d = malloc((size_t)dw * dh * 4);
    if (!wide || !lut || !d) { free(d); d = NULL; goto done; }
    for (k = 0; k <= total * 255; k++) lut[k] = (uint8_t)((2 * k + total) / (2 * total));
    for (y = 0; y < sh; y++) {                              /* across */
        const uint8_t* row = src + (size_t)y * sw * 4;
        uint16_t* o = wide + (size_t)y * dw * 3;
        for (x = 0; x < dw; x++, o += 3) {
            const uint8_t* p = row + ax[x].first * 4;
            unsigned b = 0, g = 0, r = 0;
            for (k = 0; k < ax[x].n; k++, p += 4) { unsigned w = (unsigned)ax[x].w[k]; b += p[0] * w; g += p[1] * w; r += p[2] * w; }
            o[0] = (uint16_t)b; o[1] = (uint16_t)g; o[2] = (uint16_t)r;
        }
    }
    for (y = 0; y < dh; y++) {                              /* then down */
        uint8_t* o = d + (size_t)y * dw * 4;
        const uint16_t* from = wide + (size_t)ay[y].first * dw * 3;
        for (x = 0; x < dw; x++, o += 4, from += 3) {
            const uint16_t* p = from;
            unsigned b = 0, g = 0, r = 0;
            for (k = 0; k < ay[y].n; k++, p += dw * 3) { unsigned w = (unsigned)ay[y].w[k]; b += p[0] * w; g += p[1] * w; r += p[2] * w; }
            o[0] = lut[b]; o[1] = lut[g]; o[2] = lut[r]; o[3] = 255;
        }
    }
done:
    free(ax); free(ay); free(wide); free(lut);
    return d;
}

/* a BGRA picture onto the frame at (dx, dy), clipped to the picture area */
static void blit(const uint8_t* src, int w, int h, int dx, int dy) {
    int x0 = dx < ofx ? ofx - dx : 0, x1 = dx + w > ofx + vw ? ofx + vw - dx : w;
    int y0 = dy < ofy ? ofy - dy : 0, y1 = dy + h > ofy + vh ? ofy + vh - dy : h, x, y;
    for (y = y0; y < y1; y++) {
        const uint8_t* p = src + ((size_t)y * w + x0) * 4;
        uint16_t* d = fb + (size_t)(dy + y) * SCR_W + dx + x0;
        for (x = x0; x < x1; x++, p += 4, d++) if (p[3]) put(d, p[2], p[1], p[0], p[3]);
    }
}

void r_sprite(int sprite, double frame, double x, double y) {
    GSprite* sp; GFrame* f; int nf, fi;
    if (sprite < 0 || sprite >= W.g->nsprite) return;
    sp = &W.g->sprite[sprite];
    nf = sp->nf;
    if (!sp->name || nf <= 0) return;
    fi = (int)floor(frame) % nf; if (fi < 0) fi += nf;
    f = &sp->f[fi];
    if (!f->sc) {
        const uint8_t* px = frame_pixels(f);
        if (!px) return;
        f->scw = sround(f->w * zx); if (f->scw < 1) f->scw = 1;
        f->sch = sround(f->h * zy); if (f->sch < 1) f->sch = 1;
        f->sc = shrink(px, f->w, f->h, f->scw, f->sch);
        if (!f->sc) return;
        sharpen(f->sc, f->scw, f->sch, 0);
        frame_release(f);
    }
    fb = plat_fb();
    blit(f->sc, f->scw, f->sch, ofx + sround((x - sp->ox) * zx), ofy + sround((y - sp->oy) * zy));
}

/* The port's one added button looks like the game's own: the two ends of a lettered button, with the plain strip inside the
 * left end repeated (turned round each time, so that the grain does not streak) to make up the width. */
void r_blank_button(int sprite, double x, double y, int w) {
    static uint8_t* sc;
    static int made_w, scw, sch;
    static double made_zx;
    GFrame* f;
    int sx, sy;
    if (sprite < 0 || sprite >= W.g->nsprite || W.g->sprite[sprite].nf <= 0) return;
    f = &W.g->sprite[sprite].f[0];
    if (!sc || made_w != w || made_zx != zx) {
        enum { END = 32, FROM = 20, SPAN = 12 };          /* columns: each end, and the plain strip */
        const uint8_t* px;
        uint8_t* art;
        int col, row;
        if (w < 2 * END || f->w < 2 * END || !(px = frame_pixels(f))) return;
        art = malloc((size_t)w * f->h * 4);
        if (!art) return;
        for (col = 0; col < w; col++) {
            int from = col, m = (col - END) % (2 * SPAN);
            if (col >= w - END) from = f->w - (w - col);
            else if (col >= END) from = FROM + (m < SPAN ? SPAN - 1 - m : m - SPAN);
            for (row = 0; row < f->h; row++) memcpy(art + ((size_t)row * w + col) * 4, px + ((size_t)row * f->w + from) * 4, 4);
        }
        frame_release(f);
        free(sc);
        scw = sround(w * zx); sch = sround(f->h * zy);
        sc = shrink(art, w, f->h, scw, sch);
        free(art);
        if (!sc) return;
        sharpen(sc, scw, sch, 0);
        made_w = w; made_zx = zx;
    }
    r_room_to_screen(x, y, &sx, &sy);
    fb = plat_fb();
    blit(sc, scw, sch, sx - scw / 2, sy - sch / 2);
}

/* ------------------------------------------------------------------ text */
void r_font(int size, int color) {
    font_scale = size >= 24 ? 2 : 1;
    font_color = pack(color & 255, (color >> 8) & 255, (color >> 16) & 255);
}
void r_text(double x, double y, const char* s) {
    int sx, sy;
    r_room_to_screen(x, y, &sx, &sy);
    ui_text(sx + 1, sy + 1, s, font_scale, 0x0000);
    ui_text(sx, sy, s, font_scale, font_color);
}

/* ------------------------------------------------------------------ the still picture */
static void over(uint8_t* canvas, int cw, int ch, const uint8_t* src, int sw, int sh, int sx, int sy, int w, int h, int dx, int dy) {
    int x, y;
    for (y = 0; y < h; y++) {
        if (sy + y < 0 || sy + y >= sh || dy + y < 0 || dy + y >= ch) continue;
        for (x = 0; x < w; x++) {
            const uint8_t* p;
            if (sx + x < 0 || sx + x >= sw || dx + x < 0 || dx + x >= cw) continue;
            p = src + ((size_t)(sy + y) * sw + sx + x) * 4;
            if (p[3]) memcpy(canvas + ((size_t)(dy + y) * cw + dx + x) * 4, p, 4);
        }
    }
}
static int cmp_tile(const void* a, const void* b) {
    const GTile* x = a; const GTile* y = b;
    if (x->depth != y->depth) return x->depth > y->depth ? -1 : 1;
    return x->id < y->id ? -1 : x->id > y->id;
}
static void build_layer(void) {
    GRoom* r = &W.g->room[W.room];
    int cw = r->w, ch = r->h, i, k;
    uint8_t* canvas = malloc((size_t)cw * ch * 4);
    uint8_t* small;
    GTile* tiles;
    if (!layer) layer = malloc(sizeof(uint16_t) * SCR_W * SCR_H);
    if (!canvas || !layer) { free(canvas); return; }
    {
        int c = r->drawbg ? (int)r->bgcolor : 0;
        uint8_t px[4];
        px[0] = (c >> 16) & 255; px[1] = (c >> 8) & 255; px[2] = c & 255; px[3] = 255;
        for (i = 0; i < cw * ch; i++) memcpy(canvas + (size_t)i * 4, px, 4);
    }
    for (k = 0; k < r->nbg; k++) {
        GRoomBg* rb = &r->bg[k];
        GBackground* b;
        int x, y, x0, y0;
        const uint8_t* px;
        if (!rb->visible || rb->fg || rb->bg < 0 || rb->bg >= W.g->nbg) continue;
        b = &W.g->bg[rb->bg];
        if (!b->name || b->w <= 0 || b->h <= 0 || !(px = frame_pixels(&b->f))) continue;
        x0 = rb->tileh ? rb->x % b->w - (rb->x % b->w > 0 ? b->w : 0) : rb->x;
        y0 = rb->tilev ? rb->y % b->h - (rb->y % b->h > 0 ? b->h : 0) : rb->y;
        for (y = y0; y < ch; y += b->h) {
            for (x = x0; x < cw; x += b->w) { over(canvas, cw, ch, px, b->w, b->h, 0, 0, b->w, b->h, x, y); if (!rb->tileh) break; }
            if (!rb->tilev) break;
        }
    }
    tiles = malloc(sizeof(GTile) * (size_t)(r->ntile ? r->ntile : 1));
    if (tiles) {
        memcpy(tiles, r->tile, sizeof(GTile) * (size_t)r->ntile);
        qsort(tiles, (size_t)r->ntile, sizeof(GTile), cmp_tile);
        for (k = 0; k < r->ntile; k++) {
            GTile* t = &tiles[k];
            GBackground* b;
            const uint8_t* px;
            if (t->bg < 0 || t->bg >= W.g->nbg) continue;
            b = &W.g->bg[t->bg];
            if (!b->name || !(px = frame_pixels(&b->f))) continue;
            over(canvas, cw, ch, px, b->w, b->h, t->tx, t->ty, (int)t->w, (int)t->h, t->x, t->y);
        }
        free(tiles);
    }
    /* the unpacked backgrounds are kept (about 24 MB for all of them): unpacking them again made each level start slow */
    small = shrink_still(canvas, cw, ch, vw, vh);
    if (!small) small = shrink(canvas, cw, ch, vw, vh);
    free(canvas);
    memset(layer, 0, sizeof(uint16_t) * SCR_W * SCR_H);
    if (small) {
        int x, y;
        sharpen(small, vw, vh, 1);
        for (y = 0; y < vh; y++) for (x = 0; x < vw; x++) {
            const uint8_t* p = small + ((size_t)y * vw + x) * 4;
            layer[(y + ofy) * SCR_W + x + ofx] = pack(p[2], p[1], p[0]);
        }
        free(small);
    }
    layer_room = W.room;
}

/* A background not seen yet (a new sky every five levels) takes a while to unpack, so all of them are unpacked ahead, on a thread
 * that only gets the time the game leaves over. */
static void* unpack_ahead(void* arg) {
    GGame* g = arg;
    int k;
    setpriority(PRIO_PROCESS, 0, 10);                   /* this thread only */
    for (k = 0; k < g->nbg; k++) if (g->bg[k].name) frame_pixels(&g->bg[k].f);
    return NULL;
}
static void unpack_ahead_start(void) {
    static int started;
    pthread_t t;
    if (started) return;
    started = 1;
    if (!pthread_create(&t, NULL, unpack_ahead, W.g)) pthread_detach(t);
}

/* ------------------------------------------------------------------ the frame */
static int cmp_item(const void* a, const void* b) {
    const Inst* x = *(Inst* const*)a; const Inst* y = *(Inst* const*)b;
    if (x->depth != y->depth) return x->depth > y->depth ? -1 : 1;
    return x->order < y->order ? -1 : x->order > y->order;
}
void engine_draw_instance(Inst* i);
void r_draw_world(void) {
    static Inst** list; static int cap;
    int k, n = 0;
    if (W.room < 0 || W.room >= W.g->nroom || !W.g->room[W.room].name) return;
    if (layer_room != W.room) { build_layer(); unpack_ahead_start(); }
    fb = plat_fb();
    if (layer) memcpy(fb, layer, sizeof(uint16_t) * SCR_W * SCR_H);
    if (W.ninst > cap) { cap = W.ninst * 2; list = realloc(list, sizeof(Inst*) * (size_t)cap); if (!list) exit(1); }
    for (k = 0; k < W.ninst; k++) if (!W.inst[k]->dead && W.inst[k]->visible) list[n++] = W.inst[k];
    qsort(list, (size_t)n, sizeof(Inst*), cmp_item);
    for (k = 0; k < n; k++) if (!list[k]->dead) engine_draw_instance(list[k]);
}
