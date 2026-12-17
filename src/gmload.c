/* Game Maker 5.3A executable reader: the data sits at offset 1500000 of the runner, enciphered by a byte substitution built from a
 * seed. Layout and cipher were read out of the runner's own loaders (see Notes/FINDINGS.md). */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_BMP
#define STBI_SUPPORT_ZLIB
#include "../third_party/stb_image.h"
#include "gm.h"
#include <stdio.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>

#define DATA_AT 1500000L
#define DATA_MAGIC 1230500u

static const char* g_err;
static void* xcalloc(size_t n, size_t sz) { void* p = calloc(n ? n : 1, sz ? sz : 1); if (!p) { fprintf(stderr, "out of memory\n"); exit(1); } return p; }

uint8_t* gm_inflate(const uint8_t* z, long zn, long* outn) {
    int n = 0;
    char* r = stbi_zlib_decode_malloc_guesssize_headerflag((const char*)z, (int)zn, (int)(zn * 4 + 64), &n, 1);
    if (outn) *outn = r ? n : 0;
    return (uint8_t*)r;
}

/* Safe to call from two threads (the renderer unpacks backgrounds ahead of time): a picture is put together aside and then handed
 * over in one step; if both did the same one, the second copy is dropped.
 * a picture is a zlib'd BMP; with f->key the colour of its bottom left pixel is transparent (Game Maker 5) */
const uint8_t* frame_pixels(GFrame* f) {
    long n = 0, k, count = (long)f->w * f->h;
    uint8_t* bmp; uint8_t* rgba = NULL;
    uint8_t* px = __atomic_load_n(&f->px, __ATOMIC_ACQUIRE);
    int w = 0, h = 0, comp = 0;
    if (px || !f->z) return px;
    px = xcalloc((size_t)count, 4);
    bmp = gm_inflate(f->z, f->zn, &n);
    if (bmp) rgba = stbi_load_from_memory(bmp, (int)n, &w, &h, &comp, 4);
    if (rgba && w == f->w && h == f->h) {
        const uint8_t* key = rgba + (size_t)(h - 1) * w * 4;
        for (k = 0; k < count; k++) {
            const uint8_t* s = rgba + k * 4; uint8_t* d = px + k * 4;
            if (f->key && s[0] == key[0] && s[1] == key[1] && s[2] == key[2]) continue;
            d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = 255;
        }
    } else fprintf(stderr, "picture of %dx%d could not be decoded\n", f->w, f->h);
    stbi_image_free(rgba); free(bmp);
    {
        uint8_t* first = NULL;
        if (__atomic_compare_exchange_n(&f->px, &first, px, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return px;
        free(px);
        return first;
    }
}
void frame_release(GFrame* f) { free(f->px); f->px = NULL; }

/* ------------------------------------------------------------------ reader */
typedef struct { const uint8_t* p; long n, pos; } Rd;
static uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t rd_u32(Rd* r) {
    uint32_t v;
    if (r->pos + 4 > r->n) { if (!g_err) g_err = "unexpected end of game data"; r->pos = r->n; return 0; }
    v = le32(r->p + r->pos); r->pos += 4;
    return v;
}
static int rd_i32(Rd* r) { return (int)rd_u32(r); }
static int rd_bool(Rd* r) { return rd_u32(r) != 0; }
static const uint8_t* rd_raw(Rd* r, long n) {
    const uint8_t* p = r->p + r->pos;
    if (n < 0 || n > r->n - r->pos) { if (!g_err) g_err = "unexpected end of game data"; r->pos = r->n; return r->p; }
    r->pos += n;
    return p;
}
static char* rd_str(Rd* r) {
    uint32_t n = rd_u32(r);
    const uint8_t* p = rd_raw(r, (long)n);
    char* s;
    if (g_err) return xcalloc(1, 1);
    s = xcalloc((size_t)n + 1, 1); memcpy(s, p, n);
    return s;
}
static const uint8_t* rd_block(Rd* r, long* n) { *n = (long)rd_u32(r); return rd_raw(r, *n); }
/* a count of things that follow: each takes at least 4 bytes, so anything larger is damage */
static int rd_count(Rd* r) {
    uint32_t n = rd_u32(r);
    if (n > 200000 || (long)n * 4 > r->n - r->pos) { if (!g_err) g_err = "bad count in game data"; return 0; }
    return (int)n;
}
static int want(Rd* r, uint32_t v, const char* what) {
    uint32_t got = rd_u32(r);
    if (got != v && !g_err) { static char m[96]; snprintf(m, sizeof m, "unsupported %s version %u (expected %u)", what, got, v); g_err = m; }
    return !g_err;
}
static void skip(Rd* r, int words) { while (words-- > 0 && !g_err) rd_u32(r); }

/* a picture entry: -1 = none, 10 = zlib'd BMP */
static void image(Rd* r, GFrame* f, int w, int h, int key) {
    int kind = rd_i32(r);
    f->w = w; f->h = h; f->key = key;
    if (kind == -1) return;
    if (kind != 10) { if (!g_err) g_err = "unsupported picture kind"; return; }
    f->z = rd_block(r, &f->zn);
}
static void skip_image(Rd* r) { GFrame f; memset(&f, 0, sizeof f); image(r, &f, 0, 0, 0); }

static void settings(Rd* r) {
    int i, n;
    want(r, 530, "settings");
    skip(r, 22);
    if (rd_u32(r) == 2) { skip_image(r); skip_image(r); }          /* own loading bar */
    if (rd_bool(r)) skip_image(r);                                  /* own loading picture */
    skip(r, 3);
    { long zn; rd_block(r, &zn); }                                  /* icon */
    skip(r, 4);                                                     /* error options */
    free(rd_str(r)); skip(r, 1); skip(r, 2); free(rd_str(r));       /* author, version, date, information */
    n = rd_count(r);
    for (i = 0; i < n && !g_err; i++) { free(rd_str(r)); free(rd_str(r)); }      /* constants (the game has none) */
}

/* resource list: version, count, then per slot: exists, name, data */
#define RES_LOOP(ver, what, count, array, type) \
    want(r, ver, what " list"); count = rd_count(r); array = xcalloc((size_t)count, sizeof(type)); \
    for (i = 0; i < count && !g_err; i++)

static void load_sounds(Rd* r, GGame* g) {
    int i;
    RES_LOOP(400, "sound", g->nsound, g->sound, GSound) {
        GSound* s = &g->sound[i];
        if (!rd_bool(r)) continue;
        s->name = rd_str(r); want(r, 440, "sound");
        s->kind = rd_i32(r); s->ext = rd_str(r);
        if (s->kind != -1) s->z = rd_block(r, &s->zn);
        skip(r, 3);
    }
}
static void load_sprites(Rd* r, GGame* g) {
    int i, k;
    RES_LOOP(400, "sprite", g->nsprite, g->sprite, GSprite) {
        GSprite* s = &g->sprite[i];
        if (!rd_bool(r)) continue;
        s->name = rd_str(r); want(r, 400, "sprite");
        s->w = rd_i32(r); s->h = rd_i32(r);
        s->bbl = rd_i32(r); s->bbr = rd_i32(r); s->bbb = rd_i32(r); s->bbt = rd_i32(r);
        s->transparent = rd_bool(r); skip(r, 1); s->precise = rd_bool(r); skip(r, 2);
        s->ox = rd_i32(r); s->oy = rd_i32(r);
        s->nf = rd_count(r);
        if (s->w < 0 || s->h < 0 || s->w > 2048 || s->h > 2048) { g_err = "bad sprite size"; return; }
        s->f = xcalloc((size_t)s->nf, sizeof(GFrame));
        for (k = 0; k < s->nf && !g_err; k++) image(r, &s->f[k], s->w, s->h, s->transparent);
    }
}
static void load_backgrounds(Rd* r, GGame* g) {
    int i;
    RES_LOOP(400, "background", g->nbg, g->bg, GBackground) {
        GBackground* b = &g->bg[i];
        if (!rd_bool(r)) continue;
        b->name = rd_str(r); want(r, 400, "background");
        b->w = rd_i32(r); b->h = rd_i32(r); b->transparent = rd_bool(r); skip(r, 2);
        if (b->w < 0 || b->h < 0 || b->w > 4096 || b->h > 4096) { g_err = "bad background size"; return; }
        if (rd_bool(r)) image(r, &b->f, b->w, b->h, b->transparent);
    }
}
/* the game has no paths, scripts, data files or time lines: only empty lists are accepted */
static void empty_list(Rd* r, uint32_t ver, const char* what) {
    int i, n;
    want(r, ver, what);
    n = rd_count(r);
    for (i = 0; i < n && !g_err; i++) if (rd_bool(r)) g_err = "this is a different game (it has resources Gormless Bubbling does not)";
}
static void actlist(Rd* r, GActList* al) {
    int i, k, n;
    want(r, 400, "action list");
    al->n = rd_count(r);
    al->a = xcalloc((size_t)al->n, sizeof(GAction));
    for (i = 0; i < al->n && !g_err; i++) {
        GAction* a = &al->a[i];
        want(r, 440, "action");
        a->lib = rd_i32(r); a->id = rd_i32(r); a->kind = rd_i32(r);
        a->allow_rel = rd_bool(r); a->question = rd_bool(r); a->apply_ok = rd_bool(r);
        a->exec = rd_i32(r); a->fname = rd_str(r); a->fcode = rd_str(r);
        a->nargs = rd_i32(r);
        n = rd_count(r);
        if (a->nargs < 0 || a->nargs > 8 || n > 8) { g_err = "unexpected argument count"; return; }
        for (k = 0; k < n; k++) a->argkind[k] = rd_i32(r);
        a->applies = rd_i32(r); a->relative = rd_bool(r);
        n = rd_count(r);
        if (n > 8) { g_err = "unexpected argument string count"; return; }
        for (k = 0; k < n; k++) a->arg[k] = rd_str(r);
        for (; k < 8; k++) a->arg[k] = xcalloc(1, 1);
        a->not_ = rd_bool(r);
    }
}
static void load_objects(Rd* r, GGame* g) {
    int i;
    RES_LOOP(400, "object", g->nobj, g->obj, GObject) {
        GObject* o = &g->obj[i];
        int type, types, cap = 0;
        uint32_t ver;
        if (!rd_bool(r)) continue;
        o->name = rd_str(r); ver = rd_u32(r);
        if (ver != 400 && ver != 430) { g_err = "unsupported object version"; return; }
        o->sprite = rd_i32(r); o->solid = rd_bool(r); o->visible = rd_bool(r); o->depth = rd_i32(r); o->persistent = rd_bool(r); o->parent = rd_i32(r);
        o->mask = ver == 430 ? rd_i32(r) : -1;
        types = rd_count(r);
        if (types > 20) { g_err = "bad event table"; return; }
        for (type = 0; type <= types && !g_err; type++) {
            for (;;) {
                int num = rd_i32(r);
                if (num < 0 || g_err) break;
                if (o->nev == cap) { cap = cap ? cap * 2 : 8; o->ev = realloc(o->ev, (size_t)cap * sizeof(GEvent)); if (!o->ev) exit(1); }
                o->ev[o->nev].type = type; o->ev[o->nev].num = num;
                actlist(r, &o->ev[o->nev].al);
                o->nev++;
            }
        }
    }
}
static void load_rooms(Rd* r, GGame* g) {
    int i, k, n;
    RES_LOOP(420, "room", g->nroom, g->room, GRoom) {
        GRoom* m = &g->room[i];
        if (!rd_bool(r)) continue;
        m->name = rd_str(r); want(r, 520, "room");
        m->caption = rd_str(r); m->w = rd_i32(r); m->h = rd_i32(r); skip(r, 3);          /* snap x, snap y, isometric */
        m->speed = rd_i32(r); m->persistent = rd_bool(r); m->bgcolor = rd_u32(r); m->drawbg = rd_bool(r); m->code = rd_str(r);
        m->nbg = rd_count(r); m->bg = xcalloc((size_t)m->nbg, sizeof(GRoomBg));
        for (k = 0; k < m->nbg && !g_err; k++) {
            GRoomBg* b = &m->bg[k];
            b->visible = rd_bool(r); b->fg = rd_bool(r); b->bg = rd_i32(r); b->x = rd_i32(r); b->y = rd_i32(r);
            b->tileh = rd_bool(r); b->tilev = rd_bool(r); b->hs = rd_i32(r); b->vs = rd_i32(r); b->stretch = rd_bool(r);
        }
        if (rd_bool(r)) { if (!g_err) g_err = "rooms with views are not supported"; return; }
        n = rd_count(r); for (k = 0; k < n && !g_err; k++) skip(r, 12);
        m->ninst = rd_count(r); m->inst = xcalloc((size_t)m->ninst, sizeof(GInst));
        for (k = 0; k < m->ninst && !g_err; k++) {
            GInst* t = &m->inst[k];
            t->x = rd_i32(r); t->y = rd_i32(r); t->obj = rd_i32(r); t->id = rd_u32(r); t->code = rd_str(r); skip(r, 1);
        }
        m->ntile = rd_count(r); m->tile = xcalloc((size_t)m->ntile, sizeof(GTile));
        for (k = 0; k < m->ntile && !g_err; k++) {
            GTile* t = &m->tile[k];
            t->x = rd_i32(r); t->y = rd_i32(r); t->bg = rd_i32(r); t->tx = rd_i32(r); t->ty = rd_i32(r);
            t->w = rd_u32(r); t->h = rd_u32(r); t->depth = rd_i32(r); t->id = rd_u32(r); skip(r, 1);
        }
        skip(r, 20);                                                                 /* editor settings */
    }
}

/* ------------------------------------------------------------------ cipher */
/* substitution table from the seed: 10000 swaps of neighbours, then inverted */
static void decipher(uint8_t* b, long n, uint32_t seed) {
    uint8_t t0[256], t1[256];
    int i;
    long k;
    for (i = 0; i < 256; i++) { t0[i] = (uint8_t)i; t1[i] = 0; }
    for (i = 1; i <= 10000; i++) {
        int j = (int)(((int64_t)i * seed) % 254) + 1;
        uint8_t x = t0[j]; t0[j] = t0[j + 1]; t0[j + 1] = x;
    }
    for (i = 1; i < 256; i++) t1[t0[i]] = (uint8_t)i;
    for (k = 0; k < n; k++) b[k] = t1[b[k]];
}

static uint8_t* read_whole(const char* path, long* n) {
    FILE* f = fopen(path, "rb");
    uint8_t* b;
    long fn;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); fn = ftell(f); fseek(f, 0, SEEK_SET);
    b = fn > 0 ? malloc((size_t)fn) : NULL;
    if (!b || fread(b, 1, (size_t)fn, f) != (size_t)fn) { fclose(f); free(b); return NULL; }
    fclose(f);
    *n = fn;
    return b;
}
/* the game exe inside a zip (stored or deflated), as a new buffer */
static uint8_t* exe_from_zip(const uint8_t* z, long zn, long* outn) {
    long e, cd, ncd, k, p;
    for (e = zn - 22; e >= 0 && e > zn - 70000; e--) if (le32(z + e) == 0x06054b50u) break;
    if (e < 0 || e > zn - 22 || le32(z + e) != 0x06054b50u) return NULL;
    ncd = z[e + 10] | z[e + 11] << 8; cd = (long)le32(z + e + 16);
    p = cd;
    for (k = 0; k < ncd && p + 46 <= zn; k++) {
        long method = z[p + 10] | z[p + 11] << 8, csize = (long)le32(z + p + 20), usize = (long)le32(z + p + 24), nl = z[p + 28] | z[p + 29] << 8, xl = z[p + 30] | z[p + 31] << 8, cl = z[p + 32] | z[p + 33] << 8, lh = (long)le32(z + p + 42);
        const char* nm = (const char*)z + p + 46;
        if (p + 46 + nl > zn) break;
        if (nl > 4 && !strncasecmp(nm + nl - 4, ".exe", 4)) {
            long d = lh + 30 + (z[lh + 26] | z[lh + 27] << 8) + (z[lh + 28] | z[lh + 29] << 8);
            if (lh < 0 || lh + 30 > zn || csize < 0 || d + csize > zn) return NULL;
            if (method == 0 && (usize < csize || usize <= 0)) return NULL;
            if (method == 0) { uint8_t* o = malloc((size_t)usize); if (o) { memcpy(o, z + d, (size_t)csize); *outn = usize; } return o; }
            if (method == 8) { int n = 0; uint8_t* o = (uint8_t*)stbi_zlib_decode_noheader_malloc((const char*)z + d, (int)csize, &n); if (o) *outn = n; return o; }
            return NULL;
        }
        p += 46 + nl + xl + cl;
    }
    return NULL;
}

static GGame* load_buffer(uint8_t* file, long fn, const char** err) {
    GGame* g;
    Rd r;
    int i, n;
    if (fn < DATA_AT + 64 || le32(file + DATA_AT) != DATA_MAGIC) { free(file); *err = "not Gormless Bubbling 1.00 (\"Gormless Bubbling.exe\" expected)"; return NULL; }
    decipher(file + DATA_AT + 9, fn - DATA_AT - 9, le32(file + DATA_AT + 4));       /* the byte after the seed stays as it is */
    r.p = file; r.n = fn; r.pos = DATA_AT + 8;
    g = xcalloc(1, sizeof *g);
    g->mem = file;
    skip(&r, 1); free(rd_str(&r));                          /* a registration block */
    want(&r, 1234321, "game"); want(&r, 530, "game");
    skip(&r, 1);                                            /* debug mode */
    g->gameid = rd_i32(&r);
    rd_raw(&r, 16);
    if (!g_err) settings(&r);
    if (!g_err) load_sounds(&r, g);
    if (!g_err) load_sprites(&r, g);
    if (!g_err) load_backgrounds(&r, g);
    if (!g_err) empty_list(&r, 420, "path list");
    if (!g_err) empty_list(&r, 400, "script list");
    if (!g_err) empty_list(&r, 440, "data file list");
    if (!g_err) empty_list(&r, 500, "time line list");
    if (!g_err) load_objects(&r, g);
    if (!g_err) load_rooms(&r, g);
    if (!g_err) {
        uint32_t ver;
        skip(&r, 2);                                        /* last instance id, last tile id */
        ver = rd_u32(&r);                                   /* game information */
        if (ver != 400 && ver != 430) g_err = "unsupported game information version";
        skip(&r, ver == 430 ? 2 : 1);
        { long zn; rd_block(&r, &zn); }
        want(&r, 500, "library code");
        n = rd_count(&r);
        for (i = 0; i < n && !g_err; i++) free(rd_str(&r));
        ver = rd_u32(&r);
        if (ver != 540 && ver != 500 && ver != 420) g_err = "unsupported room order version";
        g->nroomorder = rd_count(&r);
        g->roomorder = xcalloc((size_t)g->nroomorder, sizeof(int));
        for (i = 0; i < g->nroomorder && !g_err; i++) g->roomorder[i] = rd_i32(&r);
    }
    if (g_err) { *err = g_err; return NULL; }
    return g;
}

/* path: the exe itself, a zip holding it, or a folder with either */
GGame* gm_load_exe(const char* path, const char** err) {
    uint8_t* file = NULL; long fn = 0;
    char buf[1024];
    struct stat st;
    g_err = NULL; *err = NULL;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        DIR* d = opendir(path);
        struct dirent* de;
        char zipname[512] = "";
        buf[0] = 0;
        while (d && (de = readdir(d))) {
            size_t l = strlen(de->d_name);
            if (l <= 4) continue;
            if (!strcasecmp(de->d_name + l - 4, ".exe")) { snprintf(buf, sizeof buf, "%s/%s", path, de->d_name); if (!strncasecmp(de->d_name, "gormless", 8)) break; }
            if (!strcasecmp(de->d_name + l - 4, ".zip") && !zipname[0]) snprintf(zipname, sizeof zipname, "%s/%s", path, de->d_name);
        }
        if (d) closedir(d);
        if (!buf[0] && zipname[0]) snprintf(buf, sizeof buf, "%s", zipname);
        if (!buf[0]) { *err = "\"Gormless Bubbling.exe\" (or the zip it comes in) was not found"; return NULL; }
        path = buf;
    }
    file = read_whole(path, &fn);
    if (!file) { *err = "cannot read the game file"; return NULL; }
    if (fn > 4 && file[0] == 'P' && file[1] == 'K') {
        long n = 0; uint8_t* x = exe_from_zip(file, fn, &n);
        free(file);
        if (!x) { *err = "no game exe inside the zip"; return NULL; }
        file = x; fn = n;
    }
    return load_buffer(file, fn, err);
}
