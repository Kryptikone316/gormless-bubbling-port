/* game_save / game_load: the whole world (globals, instances with their variables, tiles, backgrounds, views) in one file.
 * Like Game Maker, both take effect at the end of the step. The format is private to this build (a version and the struct sizes are checked). */
#include "engine.h"
#include "render.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Inst* inst_restore(const Inst* raw);
void engine_clear_instances(void);
void gml_full_path(const char* name, char* out, size_t n);

static char pend_save[600], pend_load[600];
int sg_save(const char* name) { gml_full_path(name, pend_save, sizeof pend_save); return 1; }
int sg_load(const char* name) { gml_full_path(name, pend_load, sizeof pend_load); return 1; }

#define MAGIC 0x56534247u        /* "GBSV" */
#define VERSION 1u

void sg_write_val(FILE* f, Val v) {
    unsigned char t = (unsigned char)v.t;
    fwrite(&t, 1, 1, f);
    if (v.t == V_REAL) fwrite(&v.d, sizeof(double), 1, f);
    else { int n = v.s->len; fwrite(&n, sizeof n, 1, f); fwrite(v.s->s, 1, (size_t)n, f); }
}
int sg_read_val(FILE* f, Val* v) {
    unsigned char t;
    if (fread(&t, 1, 1, f) != 1) return 0;
    if (t == V_REAL) { double d; if (fread(&d, sizeof d, 1, f) != 1) return 0; *v = vreal(d); return 1; }
    { int n; char* b; if (fread(&n, sizeof n, 1, f) != 1 || n < 0 || n > (1 << 26)) return 0; b = malloc((size_t)n + 1); if (fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); return 0; } *v = vstr(str_new(b, n)); free(b); return 1; }
}
static void wname(FILE* f, int sym) { const char* n = sym_name(sym); int len = (int)strlen(n); fwrite(&len, sizeof len, 1, f); fwrite(n, 1, (size_t)len, f); }
static int rname(FILE* f, int* sym) {
    int len; char b[256];
    if (fread(&len, sizeof len, 1, f) != 1 || len <= 0 || len >= 256 || fread(b, 1, (size_t)len, f) != (size_t)len) return 0;
    b[len] = 0; *sym = sym_intern(b); return 1;
}

static void do_save(const char* path) {
    FILE* f = fopen(path, "wb");
    unsigned hdr[4] = { MAGIC, VERSION, (unsigned)sizeof(Inst), (unsigned)sizeof(View) };
    int k, n, ng = 0;
    if (!f) { gml_error("game_save: cannot write %s", path); return; }
    fwrite(hdr, sizeof hdr, 1, f);
    fwrite(&W.room, sizeof W.room, 1, f); fwrite(&W.room_w, sizeof(int), 1, f); fwrite(&W.room_h, sizeof(int), 1, f); fwrite(&W.room_speed, sizeof(int), 1, f);
    fwrite(&W.room_persistent, sizeof(int), 1, f); fwrite(&W.bgcolor, sizeof(unsigned), 1, f); fwrite(&W.drawbg, sizeof(int), 1, f); fwrite(&W.views_on, sizeof(int), 1, f);
    fwrite(W.view, sizeof W.view, 1, f); fwrite(W.back, sizeof W.back, 1, f);
    fwrite(&W.ntile, sizeof(int), 1, f); fwrite(W.tile, sizeof(Tile), (size_t)W.ntile, f);
    fwrite(&W.score, sizeof(double), 1, f); fwrite(&W.lives, sizeof(double), 1, f); fwrite(&W.health, sizeof(double), 1, f);
    fwrite(&W.show_score, sizeof(int), 1, f); fwrite(&W.show_lives, sizeof(int), 1, f); fwrite(&W.show_health, sizeof(int), 1, f);
    fwrite(&W.next_id, sizeof(int), 1, f); fwrite(&W.next_order, sizeof(uint32_t), 1, f);
    for (k = 0; k < W.ngvar; k++) if (W.ghas[k]) ng++;
    fwrite(&ng, sizeof ng, 1, f);
    for (k = 0; k < W.ngvar; k++) if (W.ghas[k]) { wname(f, k); sg_write_val(f, W.gvar[k]); }
    for (n = k = 0; k < W.ninst; k++) if (!W.inst[k]->dead) n++;
    fwrite(&n, sizeof n, 1, f);
    for (k = 0; k < W.ninst; k++) {
        Inst* i = W.inst[k], raw;
        int j, nv = 0;
        if (i->dead) continue;
        raw = *i; raw.vars = NULL; raw.vcap = raw.vcount = 0;
        fwrite(&raw, sizeof raw, 1, f);
        for (j = 0; j < i->vcap; j++) if (i->vars[j].key) nv++;
        fwrite(&nv, sizeof nv, 1, f);
        for (j = 0; j < i->vcap; j++) if (i->vars[j].key) { wname(f, i->vars[j].key - 1); sg_write_val(f, i->vars[j].v); }
    }
    fclose(f);
}

static int do_load(const char* path) {
    FILE* f = fopen(path, "rb");
    unsigned hdr[4];
    int k, n, ng, ok = 0;
    Inst* raw = malloc(sizeof(Inst));
    if (!f) { free(raw); return 0; }
    if (fread(hdr, sizeof hdr, 1, f) != 1 || hdr[0] != MAGIC || hdr[1] != VERSION || hdr[2] != sizeof(Inst) || hdr[3] != sizeof(View)) { gml_error("game_load: %s is not a save of this version", path); goto done; }
    engine_clear_instances();
    if (fread(&W.room, sizeof(int), 1, f) != 1) goto done;
    fread(&W.room_w, sizeof(int), 1, f); fread(&W.room_h, sizeof(int), 1, f); fread(&W.room_speed, sizeof(int), 1, f);
    fread(&W.room_persistent, sizeof(int), 1, f); fread(&W.bgcolor, sizeof(unsigned), 1, f); fread(&W.drawbg, sizeof(int), 1, f); fread(&W.views_on, sizeof(int), 1, f);
    fread(W.view, sizeof W.view, 1, f); fread(W.back, sizeof W.back, 1, f);
    if (fread(&n, sizeof(int), 1, f) != 1 || n < 0 || n > 10000000) goto done;
    if (n > W.captile) { W.captile = n; W.tile = realloc(W.tile, (size_t)n * sizeof(Tile)); }
    W.ntile = n; if (n && fread(W.tile, sizeof(Tile), (size_t)n, f) != (size_t)n) goto done;
    fread(&W.score, sizeof(double), 1, f); fread(&W.lives, sizeof(double), 1, f); fread(&W.health, sizeof(double), 1, f);
    fread(&W.show_score, sizeof(int), 1, f); fread(&W.show_lives, sizeof(int), 1, f); fread(&W.show_health, sizeof(int), 1, f);
    fread(&W.next_id, sizeof(int), 1, f); fread(&W.next_order, sizeof(uint32_t), 1, f);
    for (k = 0; k < W.ngvar; k++) if (W.ghas[k]) { vfree(W.gvar[k]); W.gvar[k] = vreal(0); W.ghas[k] = 0; }
    if (fread(&ng, sizeof ng, 1, f) != 1 || ng < 0 || ng > 1000000) goto done;
    for (k = 0; k < ng; k++) { int sym; Val v; if (!rname(f, &sym) || !sg_read_val(f, &v)) goto done; global_set(sym, v); }
    if (fread(&n, sizeof n, 1, f) != 1 || n < 0 || n > 10000000) goto done;
    for (k = 0; k < n; k++) {
        Inst* i; int j, nv;
        if (fread(raw, sizeof *raw, 1, f) != 1) goto done;
        i = inst_restore(raw);
        if (fread(&nv, sizeof nv, 1, f) != 1 || nv < 0 || nv > 100000) goto done;
        for (j = 0; j < nv; j++) { int sym; Val v; if (!rname(f, &sym) || !sg_read_val(f, &v)) goto done; inst_var_set(i, sym, v); }
    }
    ok = 1;
done:
    free(raw); fclose(f);
    return ok;
}

/* called by the engine between steps */
void sg_process_pending(void) {
    if (pend_save[0]) { char p[600]; snprintf(p, sizeof p, "%s", pend_save); pend_save[0] = 0; do_save(p); }
    if (pend_load[0]) {
        char p[600]; snprintf(p, sizeof p, "%s", pend_load); pend_load[0] = 0;
        if (!do_load(p)) gml_error("game_load: could not load %s", p);
    }
}
