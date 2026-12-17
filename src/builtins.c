/* The built-in GML functions the game's code uses (its logic is otherwise drag and drop actions, see engine.c). */
#include "engine.h"
#include "render.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BI(n) static Val bi_##n(Inst* self, Inst* other, int argc, Val* a)
#define NUM(i) (argc > (i) ? vnum(a[i]) : 0.0)
#define INT(i) ((int)floor(NUM(i) + 0.5))
#define UNUSED (void)self; (void)other; (void)argc; (void)a

int sg_save(const char* name); int sg_load(const char* name);

static uint32_t rng_s = 2463534242u;
static double rnd01(void) { rng_s ^= rng_s << 13; rng_s ^= rng_s >> 17; rng_s ^= rng_s << 5; return (rng_s >> 8) / 16777216.0; }
double gml_rand01(void) { return rnd01(); }
void gml_seed(uint32_t s) { rng_s = s ? s : 1; }

/* file names from the game are kept inside the save folder */
void gml_full_path(const char* name, char* out, size_t n) {
    const char* base = name;
    const char* p;
    for (p = name; *p; p++) if (*p == '/' || *p == '\\' || *p == ':') base = p + 1;
    snprintf(out, n, "%s/%s", W.save_dir, base);
}

BI(random) { UNUSED; return vreal(rnd01() * NUM(0)); }
BI(floor) { UNUSED; return vreal(floor(NUM(0))); }
BI(string) { UNUSED; return argc ? vtostr(a[0]) : vstr_c(""); }
BI(string_length) { UNUSED; Val s; int n; if (!argc) return vreal(0); s = vtostr(a[0]); n = s.s->len; vfree(s); return vreal(n); }
BI(string_copy) {
    Val s, r; int from = INT(1) - 1, count = INT(2);
    UNUSED;
    if (!argc) return vstr_c("");
    s = vtostr(a[0]);
    if (from < 0) from = 0;
    if (from > s.s->len) from = s.s->len;
    if (count < 0) count = 0;
    if (count > s.s->len - from) count = s.s->len - from;
    r = vstr(str_new(s.s->s + from, count));
    vfree(s);
    return r;
}
BI(sound_play) { UNUSED; snd_play(INT(0), 0); return vreal(0); }
BI(sound_loop) { UNUSED; snd_play(INT(0), 1); return vreal(0); }
BI(sound_stop) { UNUSED; snd_stop(INT(0)); return vreal(0); }
BI(sound_isplaying) { UNUSED; return vreal(snd_is_playing(INT(0))); }
/* the game's F7 / F8 ask for a file: the port has one save slot */
BI(get_save_filename) { UNUSED; return vstr_c("manual.sav"); }
BI(get_open_filename) { char p[600]; FILE* f; UNUSED; gml_full_path("manual.sav", p, sizeof p); f = fopen(p, "rb"); if (!f) return vstr_c(""); fclose(f); return vstr_c("manual.sav"); }
BI(game_save) { Val s; UNUSED; if (argc) { s = vtostr(a[0]); sg_save(s.s->s); vfree(s); } return vreal(0); }
BI(game_load) { Val s; UNUSED; if (argc) { s = vtostr(a[0]); sg_load(s.s->s); vfree(s); } return vreal(0); }

static const Builtin table[] = {
#define F(n, mn, mx) { #n, mn, mx, bi_##n }
    F(random, 1, 1), F(floor, 1, 1), F(string, 1, 1), F(string_length, 1, 1), F(string_copy, 3, 3),
    F(sound_play, 1, 1), F(sound_loop, 1, 1), F(sound_stop, 1, 1), F(sound_isplaying, 1, 1),
    F(get_save_filename, 2, 2), F(get_open_filename, 2, 2), F(game_save, 1, 1), F(game_load, 1, 1),
};
const Builtin* builtin_find(const char* name) {
    size_t i;
    for (i = 0; i < sizeof table / sizeof *table; i++) if (!strcmp(table[i].name, name)) return &table[i];
    return NULL;
}

/* Gormless Bubbling has no scripts */
GmlCode* engine_script_code(int idx) { (void)idx; return NULL; }
