/* The engine (Game Maker 5.3A behaviour): instances, events, the step, collisions, rooms and views. */
#include "engine.h"
#include "plat.h"
#include "render.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEG2RAD (M_PI / 180.0)
World W;
double gml_rand01(void);
int sg_save(const char* name); int sg_load(const char* name);
static void change_object(Inst* old, int obj, int perform);
static void byobj_add(Inst* i);
static void id_table_set(int id, Inst* i);
static int inst_has_point(Inst* i, int px, int py);
int engine_room_next(int cur);
int obj_instance_count(int obj);
Inst* coll_obj(Inst* self, double x, double y, int obj);
Inst* coll_solid(Inst* self, double x, double y);
static unsigned long* touch_ver;           /* per object: bumped whenever one of its instances moves, resizes, is created or destroyed */
static unsigned long touch_gen = 1;        /* bumped with every change of the two above: a grid checked at this value is current */
static unsigned long solid_ver;            /* the same for the set of solid instances */

/* ------------------------------------------------------------------ object tables */
typedef struct { int n; GEvent** ev; unsigned mask; } ObjEv;        /* the events an object reacts to: its own plus the inherited ones */
static ObjEv* oev;
static void build_isa(void);
static void build_event_tables(void) {
    GGame* g = W.g;
    build_isa();
    int o, k, depth;
    oev = calloc((size_t)g->nobj, sizeof(ObjEv));
    for (o = 0; o < g->nobj; o++) {
        int cur = o;
        if (!g->obj[o].name) continue;
        for (depth = 0; cur >= 0 && cur < g->nobj && g->obj[cur].name && depth < 32; depth++, cur = g->obj[cur].parent) {
            for (k = 0; k < g->obj[cur].nev; k++) {
                GEvent* e = &g->obj[cur].ev[k];
                int j, dup = 0;
                for (j = 0; j < oev[o].n; j++) if (oev[o].ev[j]->type == e->type && oev[o].ev[j]->num == e->num) { dup = 1; break; }
                if (dup) continue;
                oev[o].ev = realloc(oev[o].ev, (size_t)(oev[o].n + 1) * sizeof(GEvent*));
                oev[o].ev[oev[o].n++] = e;
                oev[o].mask |= 1u << e->type;
            }
        }
    }
}
int obj_exists(int o) { return o >= 0 && o < W.g->nobj && W.g->obj[o].name; }
static unsigned char* isa;                  /* isa[obj * nobj + anc]: obj is anc or one of its descendants */
static int **desc, *ndesc;                  /* the objects that are anc or descend from it */
static Inst*** byobj; static int *nby, *capby;      /* the live (and not yet swept) instances of each object, in creation order */
int obj_is_a(int obj, int anc) {
    if (obj < 0 || obj >= W.g->nobj || anc < 0 || anc >= W.g->nobj) return 0;
    return isa[(size_t)obj * W.g->nobj + anc];
}
static void build_isa(void) {
    GGame* g = W.g; int o, a, d;
    isa = calloc((size_t)g->nobj * g->nobj + 1, 1);
    desc = calloc((size_t)g->nobj, sizeof(int*)); ndesc = calloc((size_t)g->nobj, sizeof(int));
    touch_ver = calloc((size_t)g->nobj, sizeof(unsigned long));
    byobj = calloc((size_t)g->nobj, sizeof(Inst**)); nby = calloc((size_t)g->nobj, sizeof(int)); capby = calloc((size_t)g->nobj, sizeof(int));
    for (o = 0; o < g->nobj; o++) {
        int cur = o;
        for (d = 0; cur >= 0 && cur < g->nobj && g->obj[cur].name && d < 32; d++, cur = g->obj[cur].parent) isa[(size_t)o * g->nobj + cur] = 1;
    }
    for (a = 0; a < g->nobj; a++) {
        for (o = 0; o < g->nobj; o++) if (isa[(size_t)o * g->nobj + a]) { desc[a] = realloc(desc[a], (size_t)(ndesc[a] + 1) * sizeof(int)); desc[a][ndesc[a]++] = o; }
    }
}
static void byobj_add(Inst* i) {
    int o = i->obj;
    touch_ver[o]++; touch_gen++; if (i->solid) solid_ver++;
    if (nby[o] == capby[o]) { capby[o] = capby[o] ? capby[o] * 2 : 8; byobj[o] = realloc(byobj[o], (size_t)capby[o] * sizeof(Inst*)); }
    byobj[o][nby[o]++] = i;
}
static void byobj_remove(Inst* i) {
    int o = i->obj, k;
    touch_ver[o]++; touch_gen++; if (i->solid) solid_ver++;
    for (k = 0; k < nby[o]; k++) if (byobj[o][k] == i) { memmove(&byobj[o][k], &byobj[o][k + 1], (size_t)(nby[o] - k - 1) * sizeof(Inst*)); nby[o]--; return; }
}
/* ---- spatial grids: for the object types that have many instances (ground, blocks) a grid of their bounding boxes, rebuilt when one moves */
#define GCELL 64
typedef struct { unsigned long ver, gen; int built, cols, rows; Inst*** cell; int* n; int* cap; } Grid;
static Grid* grids;                                  /* [nobj] for an object and its descendants, [nobj] = the solid instances */
static uint32_t qcounter;
static unsigned long grid_version(int key) {
    unsigned long v = 0; int d;
    if (key == W.g->nobj) return solid_ver + 1;
    for (d = 0; d < ndesc[key]; d++) v += touch_ver[desc[key][d]];
    return v + 1;
}
static void grid_add(Grid* g, Inst* i) {
    int x0, x1, y0, y1, cx, cy;
    if (!inst_bbox(i)) return;
    x0 = i->bbl / GCELL; x1 = i->bbr / GCELL; y0 = i->bbt / GCELL; y1 = i->bbb / GCELL;      /* cells are clamped to the grid: things outside the room share the edge cells */
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 < 0) x1 = 0; if (y1 < 0) y1 = 0;
    if (x0 >= g->cols) x0 = g->cols - 1; if (y0 >= g->rows) y0 = g->rows - 1;
    if (x1 >= g->cols) x1 = g->cols - 1; if (y1 >= g->rows) y1 = g->rows - 1;
    for (cy = y0; cy <= y1; cy++) for (cx = x0; cx <= x1; cx++) {
        int c = cy * g->cols + cx;
        if (g->n[c] == g->cap[c]) { g->cap[c] = g->cap[c] ? g->cap[c] * 2 : 4; g->cell[c] = realloc(g->cell[c], (size_t)g->cap[c] * sizeof(Inst*)); }
        g->cell[c][g->n[c]++] = i;
    }
}
static Grid* grid_for(int key) {
    Grid* g;
    unsigned long v;
    int k, d;
    if (!grids) grids = calloc((size_t)W.g->nobj + 1, sizeof(Grid));
    g = &grids[key];
    if (g->built && g->gen == touch_gen && g->cols == W.room_w / GCELL + 1 && g->rows == W.room_h / GCELL + 1) return g;
    v = grid_version(key);
    if (g->built && g->ver == v && g->cols == W.room_w / GCELL + 1 && g->rows == W.room_h / GCELL + 1) { g->gen = touch_gen; return g; }
    if (g->built) { int c; for (c = 0; c < g->cols * g->rows; c++) { free(g->cell[c]); } free(g->cell); free(g->n); free(g->cap); }
    g->cols = W.room_w / GCELL + 1; g->rows = W.room_h / GCELL + 1;
    g->cell = calloc((size_t)g->cols * g->rows, sizeof(Inst**)); g->n = calloc((size_t)g->cols * g->rows, sizeof(int)); g->cap = calloc((size_t)g->cols * g->rows, sizeof(int));
    g->built = 1; g->ver = v; g->gen = touch_gen;
    if (key == W.g->nobj) { for (k = 0; k < W.ninst; k++) if (!W.inst[k]->dead && W.inst[k]->solid) grid_add(g, W.inst[k]); }
    else for (d = 0; d < ndesc[key]; d++) { int o = desc[key][d]; for (k = 0; k < nby[o]; k++) if (!byobj[o][k]->dead) grid_add(g, byobj[o][k]); }
    return g;
}
/* the first instance of obj (or a descendant; key nobj = the solid ones) accepted by cb, among those whose box may touch the rectangle */
static int verify_grid;
static Inst* find_in(int key, int rx0, int ry0, int rx1, int ry1, int (*cb)(Inst*, void*), void* ud) {
    int d, k, count = 0;
    GGame* gg = W.g;
    if (key < 0 || key > gg->nobj) return NULL;
    if (key == gg->nobj) count = 1000;
    else for (d = 0; d < ndesc[key]; d++) count += nby[desc[key][d]];
    if (count < 24) {
        if (key == gg->nobj) return NULL;
        for (d = 0; d < ndesc[key]; d++) { int o = desc[key][d]; for (k = 0; k < nby[o]; k++) { Inst* i = byobj[o][k]; if (!i->dead && cb(i, ud)) return i; } }
        return NULL;
    }
    {
        Grid* g = grid_for(key);
        int x0 = rx0 / GCELL, x1 = rx1 / GCELL, y0 = ry0 / GCELL, y1 = ry1 / GCELL, cx, cy;
        Inst* hit = NULL;
        if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 < 0) x1 = 0; if (y1 < 0) y1 = 0;
        if (x0 >= g->cols) x0 = g->cols - 1; if (y0 >= g->rows) y0 = g->rows - 1;
        if (x1 >= g->cols) x1 = g->cols - 1; if (y1 >= g->rows) y1 = g->rows - 1;
        qcounter++;
        for (cy = y0; cy <= y1 && !hit; cy++) for (cx = x0; cx <= x1 && !hit; cx++) {
            int c = cy * g->cols + cx;
            for (k = 0; k < g->n[c]; k++) {
                Inst* i = g->cell[c][k];
                if (i->qstamp == qcounter || i->dead) continue;
                i->qstamp = qcounter;
                if (cb(i, ud)) { hit = i; break; }
            }
        }
        if (verify_grid) {                                   /* debug: the grid must agree with a plain scan */
            Inst* lin = NULL;
            if (key == gg->nobj) { for (k = 0; k < W.ninst && !lin; k++) if (!W.inst[k]->dead && W.inst[k]->solid && cb(W.inst[k], ud)) lin = W.inst[k]; }
            else for (d = 0; d < ndesc[key] && !lin; d++) { int o = desc[key][d]; for (k = 0; k < nby[o]; k++) if (!byobj[o][k]->dead && cb(byobj[o][k], ud)) { lin = byobj[o][k]; break; } }
            if ((lin != NULL) != (hit != NULL)) fprintf(stderr, "GRID MISMATCH key=%d (%s) rect %d,%d..%d,%d grid=%p linear=%p\n", key, key < gg->nobj ? gg->obj[key].name : "solid", rx0, ry0, rx1, ry1, (void*)hit, (void*)lin);
        }
        return hit;
    }
}
static Inst* find_inst_of(int obj, int (*cb)(Inst*, void*), void* ud) {          /* no rectangle: a plain scan of the lists */
    int d, k;
    if (obj < 0 || obj >= W.g->nobj) return NULL;
    for (d = 0; d < ndesc[obj]; d++) { int o = desc[obj][d]; for (k = 0; k < nby[o]; k++) { Inst* i = byobj[o][k]; if (!i->dead && cb(i, ud)) return i; } }
    return NULL;
}
static int cmp_order(const void* a, const void* b) { uint32_t x = (*(Inst* const*)a)->order, y = (*(Inst* const*)b)->order; return x < y ? -1 : x > y; }
/* the live instances of obj and its descendants in creation order; returns how many */
int obj_collect(int obj, Inst** out) {
    int d, k, n = 0, srcs = 0;
    if (obj < 0 || obj >= W.g->nobj) return 0;
    for (d = 0; d < ndesc[obj]; d++) { int o = desc[obj][d], before = n; for (k = 0; k < nby[o]; k++) if (!byobj[o][k]->dead) out[n++] = byobj[o][k]; if (n > before) srcs++; }
    if (srcs > 1) qsort(out, (size_t)n, sizeof(Inst*), cmp_order);
    return n;
}
int obj_instance_count(int obj) {
    int d, k, n = 0;
    if (obj < 0 || obj >= W.g->nobj) return 0;
    for (d = 0; d < ndesc[obj]; d++) { int o = desc[obj][d]; for (k = 0; k < nby[o]; k++) if (!byobj[o][k]->dead) n++; }
    return n;
}
static GEvent* find_event(int obj, int type, int num) {
    ObjEv* e;
    int k;
    if (obj < 0 || obj >= W.g->nobj) return NULL;
    e = &oev[obj];
    if (!(e->mask & (1u << type))) return NULL;
    for (k = 0; k < e->n; k++) if (e->ev[k]->type == type && e->ev[k]->num == num) return e->ev[k];
    return NULL;
}

/* ------------------------------------------------------------------ compiled code */
static int res_const(const char* n, double* v);
static const void* res_builtin(const char* n, int* mn, int* mx) { const Builtin* b = builtin_find(n); if (b) { *mn = b->minargs; *mx = b->maxargs; } return b; }
int gml_const_lookup(const char* name, double* v);

static GmlCode* compile_here(const char* src, const char* where) {
    GmlCode* c = gml_compile(src, where);
    if (c->err) { gml_error("compile: %s", c->err); }
    return c;
}
static Val run_expr_arg(GAction* a, int k, Inst* self, Inst* other) {
    Val r = vreal(0);
    if (!a->acc[k]) {
        char buf[600];
        snprintf(buf, sizeof buf, "return (%s)", a->arg[k][0] ? a->arg[k] : "0");
        a->acc[k] = compile_here(buf, "action argument");
    }
    gml_run((GmlCode*)a->acc[k], self, other, NULL, 0, &r);
    return r;
}

/* ------------------------------------------------------------------ instances */
static Inst* id_table_get(int id);
Inst* inst_by_id(int id) { return id_table_get(id); }
static Inst** idtab; static int idtab_cap;
static Inst* id_table_get(int id) {
    int k = id - FIRST_INST_ID;
    if (k < 0 || k >= idtab_cap) return NULL;
    return idtab[k];
}
static void id_table_set(int id, Inst* i) {
    int k = id - FIRST_INST_ID;
    if (k >= idtab_cap) {
        int n = idtab_cap ? idtab_cap * 2 : 1024;
        while (n <= k) n *= 2;
        idtab = realloc(idtab, (size_t)n * sizeof(Inst*));
        memset(idtab + idtab_cap, 0, (size_t)(n - idtab_cap) * sizeof(Inst*));
        idtab_cap = n;
    }
    idtab[k] = i;
}
void inst_dirty(Inst* i) { i->bb_valid = 0; }
void inst_touch(Inst* i) { i->bb_valid = 0; if (touch_ver) touch_ver[i->obj]++; touch_gen++; if (i->solid) solid_ver++; }
void solid_changed(void) { solid_ver++; touch_gen++; }

Val inst_var_get(Inst* i, int sym, int* found) {
    unsigned h;
    if (i->vcap) {
        h = (unsigned)sym * 2654435761u & (unsigned)(i->vcap - 1);
        while (i->vars[h].key) {
            if (i->vars[h].key == sym + 1) { *found = 1; return vcopy(i->vars[h].v); }
            h = (h + 1) & (unsigned)(i->vcap - 1);
        }
    }
    *found = 0;
    return vreal(0);
}
int inst_var_has(Inst* i, int sym) { int f; Val v = inst_var_get(i, sym, &f); vfree(v); return f; }
void inst_var_set(Inst* i, int sym, Val v) {
    unsigned h;
    if (i->vcap * 3 <= (i->vcount + 1) * 4) {                /* keep the table at most 75% full */
        int ncap = i->vcap ? i->vcap * 2 : 16, k;
        VarSlot* nv = calloc((size_t)ncap, sizeof(VarSlot));
        for (k = 0; k < i->vcap; k++) if (i->vars[k].key) {
            unsigned hh = (unsigned)(i->vars[k].key - 1) * 2654435761u & (unsigned)(ncap - 1);
            while (nv[hh].key) hh = (hh + 1) & (unsigned)(ncap - 1);
            nv[hh] = i->vars[k];
        }
        free(i->vars); i->vars = nv; i->vcap = ncap;
    }
    h = (unsigned)sym * 2654435761u & (unsigned)(i->vcap - 1);
    while (i->vars[h].key) {
        if (i->vars[h].key == sym + 1) { vfree(i->vars[h].v); i->vars[h].v = v; return; }
        h = (h + 1) & (unsigned)(i->vcap - 1);
    }
    i->vars[h].key = sym + 1; i->vars[h].v = v; i->vcount++;
}

int obj_has_event(int obj, int type, int num) { return find_event(obj, type, num) != NULL; }
static void run_event_actions(GEvent* e, Inst* self, Inst* other);
void run_event(Inst* i, int type, int num, Inst* other) {
    GEvent* e = find_event(i->obj, type, num);
    if (e) run_event_actions(e, i, other);
}

Inst* inst_create(int obj, double x, double y, int run_create) {
    Inst* i;
    GObject* o;
    int k;
    if (!obj_exists(obj)) { gml_error("instance_create: unknown object %d", obj); return NULL; }
    o = &W.g->obj[obj];
    i = calloc(1, sizeof *i);
    i->id = W.next_id++;
    i->obj = obj;
    i->order = W.next_order++;
    i->visible = o->visible; i->solid = o->solid; i->persistent = o->persistent; i->depth = o->depth;
    i->x = i->xprev = i->xstart = x; i->y = i->yprev = i->ystart = y;
    i->sprite = o->sprite; i->mask = o->mask;
    i->image_speed = 1; i->image_single = -1; i->xscale = i->yscale = 1; i->alpha = 1; i->blend = 0xffffff;
    for (k = 0; k < 12; k++) i->alarm[k] = -1;
    i->path_index = -1; i->tl_index = -1;
    if (W.ninst == W.capinst) { W.capinst = W.capinst ? W.capinst * 2 : 512; W.inst = realloc(W.inst, (size_t)W.capinst * sizeof(Inst*)); }
    W.inst[W.ninst++] = i;
    byobj_add(i);
    id_table_set(i->id, i);
    if (run_create) { run_event(i, 0, 0, i); i->created = 1; } else i->created = 1;
    return i;
}
/* save-game restore: an instance rebuilt from saved fields, no events */
Inst* inst_restore(const Inst* raw) {
    Inst* i = calloc(1, sizeof *i);
    *i = *raw;
    i->vars = NULL; i->vcap = i->vcount = 0; i->bb_valid = 0;
    if (W.ninst == W.capinst) { W.capinst = W.capinst ? W.capinst * 2 : 512; W.inst = realloc(W.inst, (size_t)W.capinst * sizeof(Inst*)); }
    W.inst[W.ninst++] = i;
    byobj_add(i);
    id_table_set(i->id, i);
    return i;
}
static void sweep_dead(void);
void engine_clear_instances(void) { int k; for (k = 0; k < W.ninst; k++) W.inst[k]->dead = 1; sweep_dead(); }
void inst_destroy(Inst* i) {
    if (i->dead) return;
    run_event(i, 1, 0, i);
    i->dead = 1; touch_ver[i->obj]++; touch_gen++; if (i->solid) solid_ver++;
}
static void inst_free(Inst* i) {
    int k;
    byobj_remove(i);
    id_table_set(i->id, NULL);
    for (k = 0; k < i->vcap; k++) if (i->vars[k].key) vfree(i->vars[k].v);
    free(i->vars); free(i);
}
static void sweep_dead(void) {
    int k, n = 0;
    for (k = 0; k < W.ninst; k++) {
        if (W.inst[k]->dead) inst_free(W.inst[k]); else W.inst[n++] = W.inst[k];
    }
    W.ninst = n;
}

/* ------------------------------------------------------------------ actions */
/* The game's logic is Game Maker's drag and drop: each event is a list of actions; a question action decides whether the next
 * action (or { block }) runs, with an optional "else" after it. */
enum { A_MOVE = 101, A_SET_MOTION = 102, A_HSPEED = 103, A_VSPEED = 104, A_MOVE_POINT = 105, A_GRAVITY = 107, A_FRICTION = 108, A_MOVE_TO = 109,
       A_REVERSE_X = 113, A_BOUNCE = 115, A_MOVE_CONTACT = 116, A_CREATE = 201, A_CHANGE = 202, A_KILL = 203, A_SPRITE = 205, A_CREATE_MOTION = 206,
       A_SOUND = 211, A_NEXT_ROOM = 222, A_ROOM = 224, A_ALARM = 301, A_RESTART = 331, A_END = 332, A_SAVE = 333, A_LOAD = 334,
       A_IF_EMPTY = 401, A_IF_COLLISION = 402, A_IF_NUMBER = 404, A_IF_DICE = 405, A_IF_QUESTION = 407, A_IF = 408, A_ELSE = 421, A_BEGIN = 422,
       A_END_BLOCK = 424, A_DRAW_SPRITE = 501, A_DRAW_TEXT = 514, A_DRAW_FONT = 525, A_CODE = 603, A_REMARK = 605, A_SET_VAR = 611, A_IF_VAR = 612,
       A_SET_SCORE = 701, A_DRAW_SCORE = 703, A_HIGHSCORE = 709, A_CAPTION = 731 };

static void run_code_for(GAction* a, const char* src, int applies, Inst* self, Inst* other) {
    GmlCode* c;
    if (!a->cc) a->cc = compile_here(src, "event code");
    c = (GmlCode*)a->cc;
    if (!c->body) return;
    if (applies == -1) gml_run(c, self, other, NULL, 0, NULL);
    else if (applies == -2) { if (other) gml_run(c, other, self, NULL, 0, NULL); }
    else {
        Inst** ts; int n = targets(applies, self, other, &ts), k;
        for (k = 0; k < n; k++) if (!ts[k]->dead) gml_run(c, ts[k], self, NULL, 0, NULL);
        free(ts);
    }
}
static double arg_num(GAction* a, int k, Inst* self, Inst* other) { Val v = run_expr_arg(a, k, self, other); double d = vnum(v); vfree(v); return d; }
static int rnd(double v);
static double point_dir(double dx, double dy) { double d = atan2(-dy, dx) / DEG2RAD; return d < 0 ? d + 360 : d; }
/* speed/direction and hspeed/vspeed, kept in step the way the original runner does it: a value within 0.0001 of a whole number
 * becomes that number, a stopped instance has direction 0, and setting a value to what it already is changes nothing. The game
 * relies on this: a bubble fired left stops at exactly 0, turns to direction 0 and then rises gently, not fast. */
static double snap(double v) { double r = floor(v + 0.5); return fabs(v - r) < 0.0001 ? r : v; }
void motion_from_cart(Inst* i) {
    double h = i->hspeed, v = i->vspeed, d;
    if (h == 0) d = v > 0 ? 270 : v < 0 ? 90 : 0;
    else { d = atan2(-v, h) / DEG2RAD; if (d < 0) d += 360; }
    d = snap(d); if (d >= 360) d -= 360;
    i->direction = d; i->speed = snap(sqrt(h * h + v * v));
}
void motion_from_polar(Inst* i) {
    i->hspeed = snap(i->speed * cos(i->direction * DEG2RAD));
    i->vspeed = snap(-i->speed * sin(i->direction * DEG2RAD));
}
static void set_polar(Inst* i, double speed, double dir) {
    dir = fmod(dir, 360); if (dir < 0) dir += 360;
    i->speed = speed; i->direction = dir;
    motion_from_polar(i);
}
static void set_cart(Inst* i, double h, double v) {
    if (h == i->hspeed && v == i->vspeed) return;
    i->hspeed = h; i->vspeed = v;
    motion_from_cart(i);
}
static Inst* coll_obj_at(Inst* self, double x, double y, int all) { return all ? coll_obj(self, x, y, -3) : coll_solid(self, x, y); }

/* the simple bounce: back to where it came from, then turn round whichever direction is blocked */
static void bounce(Inst* i, int all) {
    int h, v;
    if (coll_obj_at(i, i->x, i->y, all)) { i->x = i->xprev; i->y = i->yprev; inst_touch(i); }
    h = coll_obj_at(i, i->x + i->hspeed, i->y, all) != NULL;
    v = coll_obj_at(i, i->x, i->y + i->vspeed, all) != NULL;
    if (!h && !v && coll_obj_at(i, i->x + i->hspeed, i->y + i->vspeed, all)) h = v = 1;
    set_cart(i, h ? -i->hspeed : i->hspeed, v ? -i->vspeed : i->vspeed);
}

/* change into another object: as in the original runner this is a new instance that takes the old one's state, and the old one is
 * gone (so a "destroy" that follows in the same event hits only the old one) */
static void change_object(Inst* old, int obj, int perform) {
    Inst* i; GObject* o; int k;
    if (!obj_exists(obj) || old->dead) return;
    o = &W.g->obj[obj];
    if (perform) run_event(old, 1, 0, old);
    i = calloc(1, sizeof *i);
    *i = *old;
    i->id = W.next_id++; i->order = W.next_order++; i->obj = obj;
    i->vars = NULL; i->vcap = i->vcount = 0; i->bb_valid = 0; i->mouse_in = 0;
    for (k = 0; k < old->vcap; k++) if (old->vars[k].key) inst_var_set(i, old->vars[k].key - 1, vcopy(old->vars[k].v));
    i->sprite = o->sprite; i->mask = o->mask; i->depth = o->depth; i->solid = o->solid; i->visible = o->visible; i->persistent = o->persistent;
    old->dead = 1; touch_ver[old->obj]++; touch_gen++; if (old->solid) solid_ver++;
    if (W.ninst == W.capinst) { W.capinst = W.capinst ? W.capinst * 2 : 512; W.inst = realloc(W.inst, (size_t)W.capinst * sizeof(Inst*)); }
    W.inst[W.ninst++] = i;
    byobj_add(i);
    id_table_set(i->id, i);
    if (perform) run_event(i, 0, 0, i);
}

/* the answer to a question action, for the instance t */
static int question(GAction* a, Inst* t, Inst* other) {
    double x, y;
    switch (a->id) {
    case A_IF_EMPTY: case A_IF_COLLISION: {
        Inst* h;
        x = arg_num(a, 0, t, other); y = arg_num(a, 1, t, other);
        if (a->relative) { x += t->x; y += t->y; }
        h = coll_obj_at(t, x, y, arg_num(a, 2, t, other) >= 0.5);
        return a->id == A_IF_EMPTY ? h == NULL : h != NULL;
    }
    case A_IF_NUMBER: {
        int obj = (int)arg_num(a, 0, t, other), op = (int)arg_num(a, 2, t, other), n;
        double want = arg_num(a, 1, t, other);
        n = obj_instance_count(obj);
        return op == 1 ? n < want : op == 2 ? n > want : n == (int)want;
    }
    case A_IF_DICE: { double sides = arg_num(a, 0, t, other); return sides <= 1 || gml_rand01() * sides < 1; }
    case A_IF_QUESTION: return ui_question(a->arg[0]);
    case A_IF: return arg_num(a, 0, t, other) >= 0.5;
    case A_IF_VAR: {
        Val v = run_expr_arg(a, 0, t, other), w = run_expr_arg(a, 1, t, other);
        int op = (int)arg_num(a, 2, t, other), r;
        if (v.t == V_STR && w.t == V_STR) { int c = strcmp(v.s->s, w.s->s); r = op == 1 ? c < 0 : op == 2 ? c > 0 : c == 0; }
        else { double p = vnum(v), q = vnum(w); r = op == 1 ? p < q : op == 2 ? p > q : fabs(p - q) < 1e-5; }
        vfree(v); vfree(w);
        return r;
    }
    default:
        gml_error("unsupported question action %d (%s)", a->id, a->fname);
        return 0;
    }
}

/* ------------------------------------------------------------------ port changes to the game */
/* The one place where the port does not do what the original does. Enemies get stuck in the original:
 *  - a walking enemy that starts on, or drops onto, a turn-round barrier turns every step and never gets off it
 *  - an enemy bubbled close to a platform can come out inside it and stay there
 *  - a walker can end up pushing against a wall, and a flyer can flip for ever beside one (its two pictures differ in width)
 *  - in level 10 player 1 appears two pixels inside a platform, hanging in the air and unable to walk right
 * Here a walker turns only when it is heading into the barrier, an enemy that stays inside a platform is moved out, and one
 * that gets nowhere for two seconds steps clear, hops, turns round and may pass barriers for a second. A player inside a
 * platform is moved out too.
 *
 * Three other faults of the original are put right: a rock thrower bubbled in mid-throw came back as a spear thrower; with
 * two rock throwers both threw the way the first one faced; and the hurry-up ghost stayed, its clock still running, when
 * the player it was after died. */
static int o_barrier = -1, o_platform = -1, o_player1 = -1, o_player2 = -1;
static unsigned char* enemy_obj;          /* 1 = bubbled or between forms, 2 = up and about */
static int o_thrower = -1, o_timer = -1, o_bubble[2] = {-1, -1}, o_rockbubble[2] = {-1, -1}, o_ghost[2] = {-1, -1}, o_dying[2] = {-1, -1};
static void find_objects(void) {
    static const struct { const char* name; int* obj; } want[] = { {"kiviheitto", &o_thrower}, {"las_ja_plyyt", &o_timer}, {"ply1ammus", &o_bubble[0]},
        {"ply2ammus", &o_bubble[1]}, {"kivipuple", &o_rockbubble[0]}, {"kivipuple2", &o_rockbubble[1]}, {"hurri", &o_ghost[0]}, {"hurri2", &o_ghost[1]},
        {"ply1kuol", &o_dying[0]}, {"ply2kuol", &o_dying[1]} };
    int o, k;
    for (o = 0; o < W.g->nobj; o++) for (k = 0; k < (int)(sizeof want / sizeof *want); k++)
        if (W.g->obj[o].name && !strncmp(W.g->obj[o].name, "obj_", 4) && !strcmp(W.g->obj[o].name + 4, want[k].name)) *want[k].obj = o;
}
/* The rock thrower's own events, corrected as loaded: a bubble makes a rock bubble (10 pixels up, as for the walking rock
 * man), and the test for which way to throw looks at this thrower's picture and not at the first thrower's. */
static void fix_rock_thrower(void) {
    int e, k, p;
    if (o_thrower < 0) return;
    for (e = 0; e < W.g->obj[o_thrower].nev; e++) {
        GEvent* ev = &W.g->obj[o_thrower].ev[e];
        for (k = 0; k < ev->al.n; k++) {
            GAction* a = &ev->al.a[k];
            char* s;
            if (a->id == A_IF) while ((s = strstr(a->arg[0], "obj_kiviheitto."))) memmove(s, s + 15, strlen(s + 15) + 1);
            for (p = 0; p < 2; p++) if (a->id == A_CREATE && ev->type == 4 && ev->num == o_bubble[p] && o_rockbubble[p] >= 0) {
                char n[16];
                snprintf(n, sizeof n, "%d", o_rockbubble[p]);
                free(a->arg[0]); a->arg[0] = strdup(n);
                free(a->arg[2]); a->arg[2] = strdup("-10");
            }
        }
    }
}
int port_is_enemy(int obj) { return obj_exists(obj) && enemy_obj && enemy_obj[obj]; }
static void build_port_changes(void) {
    static const char* const names[] = { "karmes", "karmespupple2", "karmespupple", "karmpuhkee", "karmpuhkee2", "lentis", "lentisviha", "lentispupple", "lentispuhkee", "lentispupple2",
        "lentispuhkee2", "keihaskav", "keihasviha", "keihasheitto", "keihasheittoviha", "keihaspuple", "keihaspuhkee", "keihaspuhkee2", "kissa", "kissaviha", "kissapuhkee", "kissapuple",
        "kissapuhkee2", "kissapallo2", "kivikav", "kiviheitto", "kivipuhkee", "kivipuple", "kivipuple2", "kivipuhkee2" };
    int o, k;
    find_objects();
    fix_rock_thrower();
    enemy_obj = calloc((size_t)W.g->nobj + 1, 1);
    for (o = 0; o < W.g->nobj; o++) {
        const char* n = W.g->obj[o].name;
        if (!n || strncmp(n, "obj_", 4)) continue;
        if (!strcmp(n + 4, "este")) o_barrier = o;
        if (!strcmp(n + 4, "plokki")) o_platform = o;
        if (!strcmp(n + 4, "ply1")) o_player1 = o;
        if (!strcmp(n + 4, "ply2")) o_player2 = o;
        for (k = 0; k < (int)(sizeof names / sizeof *names); k++) if (!strcmp(n + 4, names[k])) enemy_obj[o] = strstr(n, "puple") || strstr(n, "pupple") || strstr(n, "puhkee") || strstr(n, "pallo") ? 1 : 2;
    }
}
static int moving_away(Inst* i, Inst* b) {
    return inst_bbox(i) && inst_bbox(b) && ((b->bbl + b->bbr) - (i->bbl + i->bbr)) * i->hspeed < 0;
}
static int clear_at(Inst* i, double x, double y, int side) {      /* inside the room, no platform there or `side` pixels beside */
    double l = i->bbl + (x - i->x), r = i->bbr + (x - i->x), t = i->bbt + (y - i->y), b = i->bbb + (y - i->y);
    if (l < 0 || r >= W.room_w || t < 0 || b >= W.room_h || coll_obj(i, x, y, o_platform)) return 0;
    return !side || (!coll_obj(i, x - side, y, o_platform) && !coll_obj(i, x + side, y, o_platform));
}
static void put_at(Inst* i, double x, double y) { if (x != i->x || y != i->y) { i->x = i->xprev = x; i->y = i->yprev = y; inst_touch(i); } }
/* to the nearest clear place: straight down, up, right or left first, then anywhere around */
static void move_out(Inst* i, int side) {
    static const int ax[4] = { 0, 0, 1, -1 }, ay[4] = { 1, -1, 0, 0 };
    int d, k, x, y, best = 0;
    double bx = i->x, by = i->y;
    if (!inst_bbox(i)) return;
    for (d = 0; d <= 64; d++) for (k = 0; k < 4; k++) if (clear_at(i, i->x + ax[k] * d, i->y + ay[k] * d, side)) { put_at(i, i->x + ax[k] * d, i->y + ay[k] * d); return; }
    for (y = -160; y <= 160; y += 4) for (x = -160; x <= 160; x += 4) if ((!best || x * x + y * y < best) && clear_at(i, i->x + x, i->y + y, side)) { best = x * x + y * y; bx = i->x + x; by = i->y + y; }
    put_at(i, bx, by);
}
typedef struct { int id, n; unsigned pass_until, seen; double x, y; } Headway;
static Headway headway[1024];
static Headway* headway_of(Inst* i) {
    Headway *h, *spare = NULL;
    int k;
    for (k = 0; k < 16; k++) {                      /* its own slot, or one whose enemy has gone */
        h = &headway[(i->id + k) & 1023];
        if (h->id == i->id) { h->seen = W.tick; return h; }
        if (!spare && (!h->id || W.tick - h->seen > 1)) spare = h;
    }
    h = spare ? spare : &headway[i->id & 1023];
    h->id = i->id; h->n = 0; h->pass_until = 0; h->seen = W.tick; h->x = i->x; h->y = i->y;
    return h;
}
static int may_pass_barriers(Inst* i) { return W.tick < headway_of(i)->pass_until; }
static int no_headway(Inst* i) {                    /* has been trying to move for two seconds without getting anywhere */
    Headway* h = headway_of(i);
    if (fabs(i->x - h->x) > 3 || fabs(i->y - h->y) > 3 || (i->hspeed == 0 && i->vspeed == 0)) { h->n = 0; h->x = i->x; h->y = i->y; return 0; }
    if (++h->n < 50) return 0;
    h->n = 0; h->pass_until = W.tick + 25;          /* a gap narrower than one step has a barrier on the way out */
    return 1;
}
static void free_stuck(void) {
    int k;
    if (o_platform < 0) return;
    for (k = 0; k < W.ninst; k++) {
        Inst* i = W.inst[k];
        if (i->dead || (!enemy_obj[i->obj] && i->obj != o_player1 && i->obj != o_player2)) continue;
        if (!coll_obj(i, i->x, i->y, o_platform)) i->stuck = 0;
        else if (++i->stuck >= 5) { move_out(i, 0); i->stuck = 0; }
        if (enemy_obj[i->obj] == 2 && no_headway(i)) {
            move_out(i, 10);
            if (inst_bbox(i) && clear_at(i, i->x, i->y - 8, 0)) put_at(i, i->x, i->y - 8);      /* off a corner it is caught on */
            set_cart(i, -i->hspeed, i->vspeed);
        }
    }
}

/* A death sends away the ghost that was after that player and starts that ghost's clock again (4250 steps, as when the level
 * starts). "Hurry Up!" is kept set for 750 steps before the next ghost that is still further off than that, so that with two
 * players, whose clocks come apart, each ghost is warned of. */
static Inst* hurry_timer(void) {
    int k;
    for (k = 0; k < W.ninst; k++) if (!W.inst[k]->dead && W.inst[k]->obj == o_timer) return W.inst[k];
    return NULL;
}
static void set_warning(Inst* timer) {
    int k, next = 0;
    for (k = 0; k < 2; k++) if (timer->alarm[k] > 750 && (!next || timer->alarm[k] < next)) next = timer->alarm[k];
    timer->alarm[2] = next ? next - 750 : -1;
}
static void reset_hurry(int p) {
    Inst* timer = hurry_timer();
    Val v = global_get(sym_intern(p ? "ply2lives" : "ply1lives"));
    double lives = vnum(v);
    int k;
    vfree(v);
    for (k = 0; k < W.ninst; k++) if (!W.inst[k]->dead && W.inst[k]->obj == o_ghost[p]) inst_destroy(W.inst[k]);
    if (!timer) return;
    timer->alarm[p] = lives >= 1 ? 4250 : -1;
    set_warning(timer);
}
static void watch_deaths(void) {
    Inst* timer;
    int k, p;
    for (k = 0; k < W.ninst; k++) {
        Inst* i = W.inst[k];
        if (i->dead || i->stuck == 255) continue;
        for (p = 0; p < 2; p++) if (i->obj == o_dying[p]) { i->stuck = 255; reset_hurry(p); }      /* each death once */
    }
    timer = hurry_timer();
    if (timer && timer->alarm[2] <= 0) set_warning(timer);          /* after one warning, the next */
}

/* one action applied to the instance t */
static void act_on(GAction* a, Inst* t, Inst* other) {
    double x, y, v;
    switch (a->id) {
    case A_MOVE: {                                   /* one of the marked arrows, at random */
        static const int ang[9] = {225, 270, 315, 180, -1, 0, 135, 90, 45};
        int pick[9], n = 0, k, d;
        v = arg_num(a, 1, t, other);
        for (k = 0; k < 9 && a->arg[0][k]; k++) if (a->arg[0][k] == '1') pick[n++] = k;
        if (!n) return;
        d = ang[pick[(int)(gml_rand01() * n) % n]];
        if (a->relative) v += t->speed;
        if (d < 0) set_polar(t, 0, t->direction); else set_polar(t, v, d);
        return;
    }
    case A_SET_MOTION: {
        double dir = arg_num(a, 0, t, other); v = arg_num(a, 1, t, other);
        if (a->relative) set_cart(t, t->hspeed + v * cos(dir * DEG2RAD), t->vspeed - v * sin(dir * DEG2RAD)); else set_polar(t, v, dir);
        return;
    }
    case A_HSPEED: v = arg_num(a, 0, t, other); set_cart(t, a->relative ? t->hspeed + v : v, t->vspeed); return;
    case A_VSPEED: v = arg_num(a, 0, t, other); set_cart(t, t->hspeed, a->relative ? t->vspeed + v : v); return;
    case A_MOVE_POINT:
        x = arg_num(a, 0, t, other); y = arg_num(a, 1, t, other); v = arg_num(a, 2, t, other);
        if (a->relative) { x += t->x; y += t->y; }
        if (rnd(x) != rnd(t->x) || rnd(y) != rnd(t->y)) set_polar(t, v, point_dir(x - t->x, y - t->y));
        return;
    case A_GRAVITY:
        x = arg_num(a, 0, t, other); y = arg_num(a, 1, t, other);
        t->gdir = a->relative ? t->gdir + x : x; t->gravity = a->relative ? t->gravity + y : y;
        return;
    case A_FRICTION: v = arg_num(a, 0, t, other); t->friction = a->relative ? t->friction + v : v; return;
    case A_MOVE_TO:
        x = arg_num(a, 0, t, other); y = arg_num(a, 1, t, other);
        if (a->relative) { x += t->x; y += t->y; }
        t->x = x; t->y = y; inst_touch(t);
        return;
    case A_REVERSE_X:
        if (other && other->obj == o_barrier && (moving_away(t, other) || may_pass_barriers(t))) return;      /* port change, see above */
        set_cart(t, -t->hspeed, t->vspeed); return;
    case A_BOUNCE: bounce(t, arg_num(a, 1, t, other) >= 0.5); return;
    case A_MOVE_CONTACT: {
        double dir = arg_num(a, 0, t, other), maxd = arg_num(a, 1, t, other), dx, dy;
        int all = arg_num(a, 2, t, other) >= 0.5, k;
        dx = cos(dir * DEG2RAD); dy = -sin(dir * DEG2RAD);
        if (maxd <= 0) maxd = 1000;
        if (coll_obj_at(t, t->x, t->y, all)) return;
        for (k = 0; k < (int)maxd; k++) {
            if (coll_obj_at(t, t->x + dx, t->y + dy, all)) break;
            t->x += dx; t->y += dy; inst_touch(t);
        }
        return;
    }
    case A_CREATE:
        x = arg_num(a, 1, t, other); y = arg_num(a, 2, t, other);
        if (a->relative) { x += t->x; y += t->y; }
        inst_create((int)arg_num(a, 0, t, other), x, y, 1);
        return;
    case A_CREATE_MOTION: {
        Inst* i;
        double sp = arg_num(a, 3, t, other), dir = arg_num(a, 4, t, other);
        x = arg_num(a, 1, t, other); y = arg_num(a, 2, t, other);
        if (a->relative) { x += t->x; y += t->y; }
        i = inst_create((int)arg_num(a, 0, t, other), x, y, 1);
        if (i) set_polar(i, sp, dir);
        return;
    }
    case A_CHANGE: change_object(t, (int)arg_num(a, 0, t, other), arg_num(a, 1, t, other) >= 0.5); return;
    case A_KILL: inst_destroy(t); return;
    case A_SPRITE: t->sprite = (int)arg_num(a, 0, t, other); inst_touch(t); return;     /* second argument is the scale: always 1 */
    case A_ALARM: {
        int idx = (int)arg_num(a, 1, t, other);
        v = arg_num(a, 0, t, other);
        if (idx >= 0 && idx < 12) t->alarm[idx] = (int)(a->relative ? t->alarm[idx] + v : v);
        return;
    }
    case A_SET_VAR: {                                /* args: name, value */
        if (!a->cc) {
            char buf[600];
            snprintf(buf, sizeof buf, "%s %s (%s)", a->arg[0], a->relative ? "+=" : "=", a->arg[1][0] ? a->arg[1] : "0");
            a->cc = compile_here(buf, "set variable");
        }
        gml_run((GmlCode*)a->cc, t, other, NULL, 0, NULL);
        return;
    }
    case A_DRAW_SPRITE:
        x = arg_num(a, 1, t, other); y = arg_num(a, 2, t, other); v = arg_num(a, 3, t, other);
        if (a->relative) { x += t->x; y += t->y; }
        r_sprite((int)arg_num(a, 0, t, other), v < 0 ? t->image_index : v, x, y);
        return;
    case A_DRAW_TEXT: {
        Val s = run_expr_arg(a, 0, t, other), str = vtostr(s);
        x = arg_num(a, 1, t, other); y = arg_num(a, 2, t, other);
        if (a->relative) { x += t->x; y += t->y; }
        r_text(x, y, str.s->s);
        vfree(s); vfree(str);
        return;
    }
    case A_DRAW_SCORE: {
        char buf[200];
        x = arg_num(a, 0, t, other); y = arg_num(a, 1, t, other);
        if (a->relative) { x += t->x; y += t->y; }
        snprintf(buf, sizeof buf, "%s%.0f", a->arg[2], W.score);
        r_text(x, y, buf);
        return;
    }
    default:
        gml_error("unsupported action lib %d id %d (%s)", a->lib, a->id, a->fname);
    }
}

/* actions that are not about one instance */
static int act_global(GAction* a, Inst* self, Inst* other) {
    switch (a->id) {
    case A_REMARK: case A_CAPTION: return 1;          /* the window caption: there is no window */
    case A_SOUND: snd_play((int)arg_num(a, 0, self, other), arg_num(a, 1, self, other) >= 0.5); return 1;
    case A_NEXT_ROOM: { int r = engine_room_next(W.room); if (r >= 0) W.goto_room = r; return 1; }
    case A_ROOM: W.goto_room = (int)arg_num(a, 0, self, other); return 1;
    case A_RESTART: W.restart = 1; return 1;
    case A_END: W.end_game = 1; return 1;
    case A_SAVE: sg_save(a->arg[0]); return 1;
    case A_LOAD: sg_load(a->arg[0]); return 1;
    case A_DRAW_FONT: {                              /* "Verdana,18,colour,bold,..." */
        const char* p = strchr(a->arg[0], ',');
        int size = p ? atoi(p + 1) : 10;
        p = p ? strchr(p + 1, ',') : NULL;
        r_font(size, p ? (int)strtol(p + 1, NULL, 10) : 0);
        return 1;
    }
    case A_SET_SCORE: { double v = arg_num(a, 0, self, other); W.score = a->relative ? W.score + v : v; return 1; }
    case A_HIGHSCORE: ui_highscores((int)W.score); return 1;
    }
    return 0;
}

static void run_action(GAction* a, Inst* self, Inst* other) {
    Inst** ts; int n, k;
    if (a->kind == 7) { run_code_for(a, a->arg[0], a->applies, self, other); return; }
    if (a->fcode && a->fcode[0]) { run_code_for(a, a->fcode, a->applies, self, other); return; }     /* a library action that is just code */
    if (a->lib != 1) return;
    if (act_global(a, self, other)) return;
    if (a->applies == -1) { act_on(a, self, other); return; }
    if (a->applies == -2) { if (other) act_on(a, other, self); return; }
    n = targets(a->applies, self, other, &ts);
    for (k = 0; k < n; k++) act_on(a, ts[k], self);
    free(ts);
}
/* runs (or, with run = 0, passes over) the statement starting at action k; returns the next action */
static int statement(GActList* al, int k, int run, Inst* self, Inst* other) {
    GAction* a = &al->a[k];
    if (a->lib == 1 && a->id == A_BEGIN) {
        k++;
        while (k < al->n && !(al->a[k].lib == 1 && al->a[k].id == A_END_BLOCK)) k = statement(al, k, run, self, other);
        return k + 1;
    }
    if (a->question) {
        int yes = 0;
        if (run) {
            Inst* t = self;
            if (a->applies == -2) t = other;
            else if (a->applies >= 0) { Inst** ts; int n = targets(a->applies, self, other, &ts); t = n ? ts[0] : NULL; free(ts); }
            yes = t ? question(a, t, t == self ? other : self) ^ a->not_ : 0;
        }
        k++;
        if (k < al->n) k = statement(al, k, run && yes, self, other);
        if (k < al->n && al->a[k].lib == 1 && al->a[k].id == A_ELSE) {
            k++;
            if (k < al->n) k = statement(al, k, run && !yes, self, other);
        }
        return k;
    }
    if (run && !(a->lib == 1 && (a->id == A_ELSE || a->id == A_END_BLOCK))) run_action(a, self, other);
    return k + 1;
}
const char* gml_where_obj; int gml_where_type, gml_where_num;
static void run_event_actions(GEvent* e, Inst* self, Inst* other) {
    int k = 0;
    const char* po = gml_where_obj; int pt = gml_where_type, pn = gml_where_num;
    gml_where_obj = self->obj >= 0 && self->obj < W.g->nobj ? W.g->obj[self->obj].name : "?"; gml_where_type = e->type; gml_where_num = e->num;
    /* all of the list runs even if the instance destroys itself on the way (the game adds score after the destroy) */
    while (k < e->al.n) k = statement(&e->al, k, 1, self, other);
    gml_where_obj = po; gml_where_type = pt; gml_where_num = pn;
}

/* ------------------------------------------------------------------ sprites, masks, collision */
typedef struct { int w, h; uint8_t* m; } Mask;
static Mask* masks;
static int sprite_frame_count(int sp) { return sp >= 0 && sp < W.g->nsprite && W.g->sprite[sp].name ? W.g->sprite[sp].nf : 0; }
static Mask* sprite_mask(int sp) {
    GSprite* s;
    Mask* m;
    if (!masks) masks = calloc((size_t)W.g->nsprite, sizeof(Mask));
    m = &masks[sp];
    if (m->m) return m;
    s = &W.g->sprite[sp];
    m->w = s->w; m->h = s->h;
    m->m = calloc((size_t)s->w * s->h + 1, 1);
    if (s->nf > 0) {
        const uint8_t* px = frame_pixels(&s->f[0]);
        int k;
        for (k = 0; px && k < s->w * s->h; k++) m->m[k] = px[k * 4 + 3] > 0;
    }
    return m;
}
static GSprite* mask_sprite(Inst* i) {
    int sp = i->mask >= 0 ? i->mask : i->sprite;
    if (sp < 0 || sp >= W.g->nsprite || !W.g->sprite[sp].name || !W.g->sprite[sp].nf) return NULL;
    return &W.g->sprite[sp];
}
static int rnd(double v) { return (int)floor(v + 0.5); }
/* returns 0 when the instance has no sprite (and so no collision area) */
int inst_bbox(Inst* i) {
    GSprite* s;
    if (i->bb_valid) return i->bbl <= i->bbr;
    s = mask_sprite(i);
    i->bb_valid = 1;
    if (!s) { i->bbl = i->bbt = 1; i->bbr = i->bbb = 0; return 0; }
    {
        double xs = i->xscale, ys = i->yscale;
        double l = i->x + (s->bbl - s->ox) * xs, r = i->x + (s->bbr + 1 - s->ox) * xs;
        double t = i->y + (s->bbt - s->oy) * ys, b = i->y + (s->bbb + 1 - s->oy) * ys;
        double tmp;
        if (l > r) { tmp = l; l = r; r = tmp; }
        if (t > b) { tmp = t; t = b; b = tmp; }
        i->bbl = rnd(l); i->bbr = rnd(r) - 1; i->bbt = rnd(t); i->bbb = rnd(b) - 1;
    }
    return i->bbl <= i->bbr && i->bbt <= i->bbb;
}
/* is the room point inside the instance's collision shape (bounding box, or the mask when precise)? */
static int inst_has_point(Inst* i, int px, int py) {
    GSprite* s = mask_sprite(i);
    if (!s) return 0;
    if (px < i->bbl || px > i->bbr || py < i->bbt || py > i->bbb) return 0;
    if (!s->precise) return 1;
    {
        Mask* m = sprite_mask((int)(s - W.g->sprite));
        int u, v;
        if (i->xscale == 1 && i->yscale == 1) { u = px - rnd(i->x) + s->ox; v = py - rnd(i->y) + s->oy; }
        else {
            u = (int)floor((px + 0.5 - i->x) / i->xscale + s->ox);
            v = (int)floor((py + 0.5 - i->y) / i->yscale + s->oy);
        }
        if (u < 0 || v < 0 || u >= m->w || v >= m->h) return 0;
        return m->m[v * m->w + u];
    }
}
static int inst_precise(Inst* i) { GSprite* s = mask_sprite(i); return s && s->precise; }
static int insts_collide(Inst* a, Inst* b) {
    int l, r, t, bt, x, y;
    if (!inst_bbox(a) || !inst_bbox(b)) return 0;
    l = a->bbl > b->bbl ? a->bbl : b->bbl; r = a->bbr < b->bbr ? a->bbr : b->bbr;
    t = a->bbt > b->bbt ? a->bbt : b->bbt; bt = a->bbb < b->bbb ? a->bbb : b->bbb;
    if (l > r || t > bt) return 0;
    {
        int pa = inst_precise(a), pb = inst_precise(b);
        if (!pa && !pb) return 1;
        for (y = t; y <= bt; y++) for (x = l; x <= r; x++) {
            if ((!pa || inst_has_point(a, x, y)) && (!pb || inst_has_point(b, x, y))) return 1;
        }
    }
    return 0;
}
/* collision of `self` placed at (x, y) with the instances `pick` accepts */
typedef int (*PickFn)(Inst* o, void* ud);
typedef struct { Inst* self; } CollCtx;
static int cb_solid(Inst* o, void* ud) { Inst* self = ud; return o != self && o->solid && insts_collide(self, o); }
static int cb_any(Inst* o, void* ud) { Inst* self = ud; return o != self && insts_collide(self, o); }
static int cb_obj(Inst* o, void* ud) { Inst* self = ud; return o != self && insts_collide(self, o); }
/* run fn with `self` temporarily placed at (x, y) */
static Inst* collide_at(Inst* self, double x, double y, int mode, int obj) {
    double sx = self->x, sy = self->y;
    int sb = self->bb_valid, k;
    Inst* hit = NULL;
    int bl = self->bbl, br = self->bbr, bt = self->bbt, bb = self->bbb;
    self->x = x; self->y = y; self->bb_valid = 0;
    if (inst_bbox(self)) {
        if (mode == 2) hit = find_in(obj, self->bbl, self->bbt, self->bbr, self->bbb, cb_obj, self);
        else if (mode == 0) hit = find_in(W.g->nobj, self->bbl, self->bbt, self->bbr, self->bbb, cb_solid, self);
        else for (k = 0; k < W.ninst; k++) {
            Inst* o = W.inst[k];
            if (o->dead || o == self || (mode == 0 && !o->solid)) continue;
            if (insts_collide(self, o)) { hit = o; break; }
        }
    }
    self->x = sx; self->y = sy; self->bb_valid = sb; self->bbl = bl; self->bbr = br; self->bbt = bt; self->bbb = bb;
    return hit;
}
Inst* coll_solid(Inst* self, double x, double y) { return collide_at(self, x, y, 0, 0); }
Inst* coll_obj(Inst* self, double x, double y, int obj) {                 /* obj: object index, instance id, or -3 for all */
    if (obj == -3) return collide_at(self, x, y, 1, 0);
    if (obj >= FIRST_INST_ID) {
        Inst* t = inst_by_id(obj);
        Inst* r = NULL;
        double sx = self->x, sy = self->y; int sb = self->bb_valid;
        if (!t || t->dead || t == self) return NULL;
        self->x = x; self->y = y; self->bb_valid = 0;
        if (insts_collide(self, t)) r = t;
        self->x = sx; self->y = sy; self->bb_valid = 0; (void)sb;
        return r;
    }
    return collide_at(self, x, y, 2, obj);
}
/* a point test: a dummy 1x1 test against the instances; returns the first instance containing the point */
typedef struct { int x, y; Inst* notme; } PtCtx;
static int cb_point(Inst* o, void* ud) { PtCtx* c = ud; return o != c->notme && inst_bbox(o) && inst_has_point(o, c->x, c->y); }
Inst* point_obj(double px, double py, int obj, Inst* notme) {
    int k;
    PtCtx c;
    c.x = rnd(px); c.y = rnd(py); c.notme = notme;
    if (obj >= FIRST_INST_ID) { Inst* o = inst_by_id(obj); return o && !o->dead && cb_point(o, &c) ? o : NULL; }
    if (obj != -3) return find_in(obj, c.x, c.y, c.x, c.y, cb_point, &c);
    for (k = 0; k < W.ninst; k++) { Inst* o = W.inst[k]; if (!o->dead && cb_point(o, &c)) return o; }
    return NULL;
}
int inst_has_point_pub(Inst* i, int x, int y) { return inst_bbox(i) && inst_has_point(i, x, y); }
int insts_collide_pub(Inst* a, Inst* b) { return insts_collide(a, b); }

/* ------------------------------------------------------------------ the step */
static void apply_motion(Inst* i) {
    i->xprev = i->x; i->yprev = i->y;
    if (i->friction != 0) {                                     /* friction slows the speed toward 0 */
        double sp = i->speed;
        if (sp > 0) { sp -= i->friction; if (sp < 0) sp = 0; }
        else if (sp < 0) { sp += i->friction; if (sp > 0) sp = 0; }
        if (sp != i->speed) { i->speed = sp; i->hspeed = sp * cos(i->direction * DEG2RAD); i->vspeed = -sp * sin(i->direction * DEG2RAD); }
    }
    if (i->gravity != 0) {
        i->hspeed += i->gravity * cos(i->gdir * DEG2RAD);
        i->vspeed -= i->gravity * sin(i->gdir * DEG2RAD);
        motion_from_cart(i);
    }
    if (i->hspeed != 0 || i->vspeed != 0) { i->x += i->hspeed; i->y += i->vspeed; inst_touch(i); }
}
static void animate(Inst* i) {
    int nf = sprite_frame_count(i->sprite);
    if (!nf || i->image_single >= 0) return;
    if (i->image_speed != 0) {
        i->image_index += i->image_speed;
        if (i->image_index >= nf) { i->image_index -= nf; if (i->image_index >= nf) i->image_index = 0; run_event(i, 7, 7, NULL); }
        else if (i->image_index < 0) i->image_index += nf;
    }
}
static int key_event_active(int num) {
    if (num == 1) { int k; for (k = 1; k < 256; k++) if (W.key_down[k]) return 1; return 0; }
    if (num == 0) { int k; for (k = 1; k < 256; k++) if (W.key_down[k]) return 0; return 1; }
    return num >= 0 && num < 256 && W.key_down[num];
}
static void keyboard_events(Inst* i, int type, const uint8_t* held, int any_check) {
    ObjEv* e = &oev[i->obj];
    int k;
    for (k = 0; k < e->n && !i->dead; k++) {
        GEvent* ev = e->ev[k];
        if (ev->type != type) continue;
        if (ev->num == 1) { int q, a = 0; for (q = 1; q < 256; q++) a |= held[q]; if (!a) continue; }
        else if (ev->num == 0) { int q, a = 0; for (q = 1; q < 256; q++) a |= W.key_down[q]; if (a) continue; }
        else if (ev->num < 0 || ev->num >= 256 || !held[ev->num]) continue;
        (void)any_check;
        run_event_actions(ev, i, NULL);
    }
}
static void mouse_events(Inst* i) {
    ObjEv* e = &oev[i->obj];
    int k, inside = inst_bbox(i) && inst_has_point(i, W.mouse_x, W.mouse_y), was = i->mouse_in;
    i->mouse_in = (uint8_t)inside;
    for (k = 0; k < e->n && !i->dead; k++) {
        GEvent* ev = e->ev[k];
        int n = ev->num, fire = 0;
        if (ev->type != 6) continue;
        if (n <= 2) fire = inside && W.mb_down[n + 1];
        else if (n == 3) fire = inside && !W.mb_down[1] && !W.mb_down[2] && !W.mb_down[3];
        else if (n >= 4 && n <= 6) fire = inside && W.mb_pressed[n - 3];
        else if (n >= 7 && n <= 9) fire = inside && W.mb_released[n - 6];
        else if (n == 10) fire = inside && !was;
        else if (n == 11) fire = !inside && was;
        if (fire) run_event_actions(ev, i, NULL);
    }
}
/* Collisions, as the original runner does them. It works through every (object, object it has a collision event with) pair, not
 * instance by instance. When either side is solid BOTH instances go back to where they were before moving, the events run, both
 * then move on by their speeds, and if they still overlap both go back again. So a rising bubble that meets a player is put back
 * too, and never creeps into them. */
typedef struct { int a, b; GEvent *ab, *ba; } Pair;
static Pair* pairs; static int npair;
static GEvent* find_event(int obj, int type, int num);
static GEvent* coll_event(int a, int b) {           /* a's event for touching b, or for touching a parent of b */
    int d;
    for (d = 0; b >= 0 && b < W.g->nobj && W.g->obj[b].name && d < 32; d++, b = W.g->obj[b].parent) { GEvent* e = find_event(a, 4, b); if (e) return e; }
    return NULL;
}
static void build_pairs(void) {
    int a, b, cap = 0;
    npair = 0;
    for (a = 0; a < W.g->nobj; a++) {
        if (!W.g->obj[a].name || !(oev[a].mask & (1u << 4))) continue;
        for (b = 0; b < W.g->nobj; b++) {
            GEvent* e = W.g->obj[b].name ? coll_event(a, b) : NULL;
            if (!e) continue;
            if (npair == cap) { cap = cap ? cap * 2 : 64; pairs = realloc(pairs, (size_t)cap * sizeof(Pair)); }
            pairs[npair].a = a; pairs[npair].b = b; pairs[npair].ab = e; pairs[npair].ba = coll_event(b, a); npair++;
        }
    }
}
static void step_back(Inst* i) { if (i->x != i->xprev || i->y != i->yprev) { i->x = i->xprev; i->y = i->yprev; inst_touch(i); } }
static void step_on(Inst* i) { if (i->hspeed != 0 || i->vspeed != 0) { i->x += i->hspeed; i->y += i->vspeed; inst_touch(i); } }
static void collision_pass(void) {
    static Inst** la; static Inst** lb; static int capa, capb;
    int p, k, j, na, nb;
    for (p = 0; p < npair; p++) {
        Pair* q = &pairs[p];
        na = nby[q->a];
        if (!na || !nby[q->b]) continue;
        if (na > capa) { capa = na + 64; la = realloc(la, (size_t)capa * sizeof *la); }
        memcpy(la, byobj[q->a], (size_t)na * sizeof *la);       /* a copy: the events may create instances */
        for (k = 0; k < na; k++) {
            Inst* i = la[k];
            if (i->dead) continue;
            nb = nby[q->b];
            if (nb > capb) { capb = nb + 64; lb = realloc(lb, (size_t)capb * sizeof *lb); }
            memcpy(lb, byobj[q->b], (size_t)nb * sizeof *lb);
            for (j = 0; j < nb && !i->dead; j++) {
                Inst* o = lb[j];
                if (o == i || o->dead || !insts_collide(i, o)) continue;
                if (i->solid || o->solid) { step_back(i); step_back(o); }
                run_event_actions(q->ab, i, o);
                if (q->ba) run_event_actions(q->ba, o, i);
                if (i->solid || o->solid) {
                    step_on(i); step_on(o);
                    if (insts_collide(i, o)) { step_back(i); step_back(o); }
                }
            }
        }
    }
}
static void other_events(Inst* i) {
    /* outside the room / boundary */
    if (find_event(i->obj, 7, 0) || find_event(i->obj, 7, 1)) {
        if (inst_bbox(i)) {
            int out = i->bbr < 0 || i->bbl >= W.room_w || i->bbb < 0 || i->bbt >= W.room_h;
            int inter = i->bbl < 0 || i->bbr >= W.room_w || i->bbt < 0 || i->bbb >= W.room_h;
            if (out) run_event(i, 7, 0, NULL);
            if (inter && !i->dead) run_event(i, 7, 1, NULL);
        }
    }
}
/* Events run object by object (in the order of the object list), instances of one object in creation order. */
static Inst** ord_buf; static int ord_cap, ord_n0;
static int cmp_obj_order(const void* a, const void* b) { const Inst* x = *(Inst* const*)a; const Inst* y = *(Inst* const*)b; if (x->obj != y->obj) return x->obj < y->obj ? -1 : 1; return x->order < y->order ? -1 : x->order > y->order; }
static void build_order(void) {
    int k;
    ord_n0 = W.ninst;
    if (ord_cap < ord_n0) { ord_cap = ord_n0 + 256; ord_buf = realloc(ord_buf, (size_t)ord_cap * sizeof *ord_buf); }
    for (k = 0; k < ord_n0; k++) ord_buf[k] = W.inst[k];
    qsort(ord_buf, (size_t)ord_n0, sizeof *ord_buf, cmp_obj_order);
}
#define SI(k) ((k) < ord_n0 ? ord_buf[k] : W.inst[k])
void engine_step(void) {
    int k;
    W.tick++;
    build_order();
    /* begin step */
    for (k = 0; k < W.ninst; k++) { Inst* i = SI(k); if (!i->dead && (oev[i->obj].mask & (1u << 3))) run_event(i, 3, 1, NULL); }
    /* alarms */
    for (k = 0; k < W.ninst; k++) {
        Inst* i = SI(k);
        int a;
        if (i->dead) continue;
        for (a = 0; a < 12 && !i->dead; a++) if (i->alarm[a] > 0 && --i->alarm[a] == 0) { i->alarm[a] = -1; run_event(i, 2, a, NULL); }
    }
    /* keyboard, key press, key release, mouse */
    for (k = 0; k < W.ninst; k++) {
        Inst* i = SI(k);
        unsigned m = oev[i->obj].mask;
        if (i->dead) continue;
        if (m & (1u << 5)) keyboard_events(i, 5, W.key_down, 0);
        if (m & (1u << 9)) keyboard_events(i, 9, W.key_pressed, 1);
        if (m & (1u << 10)) keyboard_events(i, 10, W.key_released, 1);
        if (m & (1u << 6)) mouse_events(i);
    }
    /* normal step */
    for (k = 0; k < W.ninst; k++) {
        Inst* i = SI(k);
        if (!i->dead && (oev[i->obj].mask & (1u << 3))) run_event(i, 3, 0, NULL);
    }
    /* movement and animation */
    for (k = 0; k < W.ninst; k++) {
        Inst* i = SI(k);
        if (i->dead) continue;
        apply_motion(i);
    }
    /* collisions, boundary events */
    collision_pass();
    for (k = 0; k < W.ninst; k++) { Inst* i = SI(k); if (!i->dead && (oev[i->obj].mask & (1u << 7))) other_events(i); }
    /* end step */
    for (k = 0; k < W.ninst; k++) { Inst* i = SI(k); if (!i->dead && (oev[i->obj].mask & (1u << 3))) run_event(i, 3, 2, NULL); }
    free_stuck();
    watch_deaths();
    for (k = 0; k < W.ninst; k++) { Inst* i = SI(k); if (!i->dead) animate(i); }
    memset(W.key_pressed, 0, sizeof W.key_pressed); memset(W.key_released, 0, sizeof W.key_released);
    memset(W.mb_pressed, 0, sizeof W.mb_pressed); memset(W.mb_released, 0, sizeof W.mb_released);
    sweep_dead();
}

/* ------------------------------------------------------------------ rooms */
static int cmp_inst_create(const void* a, const void* b) { return (int)((const GInst*)a)->id - (int)((const GInst*)b)->id; }
static void load_room(int ridx, int first) {
    GRoom* r = &W.g->room[ridx];
    int k, n, kept = 0;
    Inst** keep = NULL;
    /* persistent instances survive; everything else goes */
    for (k = 0; k < W.ninst; k++) {
        Inst* i = W.inst[k];
        if (i->dead) continue;
        if (i->persistent) { keep = realloc(keep, (size_t)(kept + 1) * sizeof(Inst*)); keep[kept++] = i; }
        else { if (!first) run_event(i, 7, 5, NULL); }
    }
    for (k = 0; k < W.ninst; k++) {
        Inst* i = W.inst[k];
        int isk = 0, q;
        for (q = 0; q < kept; q++) if (keep[q] == i) isk = 1;
        if (!isk) i->dead = 1;
    }
    sweep_dead();
    free(keep);
    W.ntile = 0;
    W.room = ridx; W.room_w = r->w; W.room_h = r->h; W.room_speed = r->speed ? r->speed : 25;
    free(W.room_caption); W.room_caption = strdup(r->caption ? r->caption : "");
    W.room_persistent = r->persistent; W.bgcolor = r->bgcolor; W.drawbg = r->drawbg;
    memset(W.back, 0, sizeof W.back);
    for (k = 0; k < MAX_BGS; k++) { W.back[k].index = -1; W.back[k].alpha = 1; W.back[k].blend = 0xffffff; }
    for (k = 0; k < r->nbg && k < MAX_BGS; k++) {
        GRoomBg* b = &r->bg[k];
        W.back[k].visible = b->visible; W.back[k].fg = b->fg; W.back[k].index = b->bg; W.back[k].x = b->x; W.back[k].y = b->y;
        W.back[k].tileh = b->tileh; W.back[k].tilev = b->tilev; W.back[k].hs = b->hs; W.back[k].vs = b->vs; W.back[k].stretch = b->stretch;
    }
    for (k = 0; k < r->ntile; k++) {
        GTile* t = &r->tile[k];
        if (W.ntile == W.captile) { W.captile = W.captile ? W.captile * 2 : 256; W.tile = realloc(W.tile, (size_t)W.captile * sizeof(Tile)); }
        W.tile[W.ntile].x = t->x; W.tile[W.ntile].y = t->y; W.tile[W.ntile].bg = t->bg; W.tile[W.ntile].tx = t->tx; W.tile[W.ntile].ty = t->ty;
        W.tile[W.ntile].w = (int)t->w; W.tile[W.ntile].h = (int)t->h; W.tile[W.ntile].depth = t->depth; W.tile[W.ntile].id = t->id; W.ntile++;
    }
    /* instances in the room: create events first, then creation codes */
    n = r->ninst;
    {
        Inst** made = malloc((size_t)(n + 1) * sizeof(Inst*));
        for (k = 0; k < n; k++) {
            GInst* gi = &r->inst[k];
            Inst* i;
            if (!obj_exists(gi->obj)) { made[k] = NULL; continue; }
            i = inst_create(gi->obj, gi->x, gi->y, 0);
            made[k] = i;
        }
        for (k = 0; k < n; k++) {
            GInst* gi = &r->inst[k];
            Inst* i = made[k];
            if (!i || i->dead) continue;
            run_event(i, 0, 0, i);
            if (i->dead) continue;
            if (gi->code && gi->code[0]) {
                if (!gi->cc) gi->cc = compile_here(gi->code, "instance creation code");
                gml_run((GmlCode*)gi->cc, i, i, NULL, 0, NULL);
            }
        }
        free(made);
    }
    if (r->code && r->code[0]) {
        if (!r->cc) r->cc = compile_here(r->code, "room creation code");
        { static Inst dummy; free(dummy.vars); memset(&dummy, 0, sizeof dummy); dummy.obj = -1; dummy.id = -1; dummy.visible = 0;
          gml_run((GmlCode*)r->cc, &dummy, &dummy, NULL, 0, NULL); }
    }
    if (first) for (k = 0; k < W.ninst; k++) if (!W.inst[k]->dead) run_event(W.inst[k], 7, 2, NULL);
    for (k = 0; k < W.ninst; k++) if (!W.inst[k]->dead) run_event(W.inst[k], 7, 4, NULL);
    memset(W.key_pressed, 0, sizeof W.key_pressed);
    (void)cmp_inst_create;
}

void engine_goto_room(int r) { W.goto_room = r; }
int engine_room_next(int cur) {
    int k;
    for (k = 0; k < W.g->nroomorder; k++) if (W.g->roomorder[k] == cur) return k + 1 < W.g->nroomorder ? W.g->roomorder[k + 1] : -1;
    return -1;
}
int engine_room_prev(int cur) {
    int k;
    for (k = 0; k < W.g->nroomorder; k++) if (W.g->roomorder[k] == cur) return k > 0 ? W.g->roomorder[k - 1] : -1;
    return -1;
}
/* an instance with a draw event draws itself through it, any other shows its sprite */
void engine_draw_instance(Inst* i) {
    GEvent* e = find_event(i->obj, 8, 0);
    if (e) run_event_actions(e, i, NULL);
    else if (i->sprite >= 0) r_sprite(i->sprite, i->image_index, i->x, i->y);
}
/* call between steps */
void sg_process_pending(void);
int engine_process_room_change(void) {
    sg_process_pending();
    if (W.restart) {                        /* restart_game: everything goes, the first room starts as at launch */
        W.restart = 0; W.goto_room = -1;
        engine_clear_instances();
        W.score = 0; W.lives = 3; W.health = 100;
        load_room(W.room_first, 1);
        return 1;
    }
    if (W.goto_room >= 0) {
        int r = W.goto_room;
        W.goto_room = -1;
        if (r < W.g->nroom && W.g->room[r].name) { load_room(r, 0); return 1; }
        gml_error("room_goto: no such room %d", r);
    }
    return 0;
}

/* ------------------------------------------------------------------ setup */
static int res_script(const char* n) { (void)n; return -1; }
static int res_const(const char* n, double* v) {
    GGame* G = W.g;
    int i;
    if (gml_const_lookup(n, v)) return 1;
    for (i = 0; i < G->nobj; i++) if (G->obj[i].name && !strcmp(G->obj[i].name, n)) { *v = i; return 1; }
    for (i = 0; i < G->nsprite; i++) if (G->sprite[i].name && !strcmp(G->sprite[i].name, n)) { *v = i; return 1; }
    for (i = 0; i < G->nsound; i++) if (G->sound[i].name && !strcmp(G->sound[i].name, n)) { *v = i; return 1; }
    for (i = 0; i < G->nbg; i++) if (G->bg[i].name && !strcmp(G->bg[i].name, n)) { *v = i; return 1; }
    for (i = 0; i < G->nroom; i++) if (G->room[i].name && !strcmp(G->room[i].name, n)) { *v = i; return 1; }
    return 0;
}

void engine_init(GGame* g) {
    int k;
    memset(&W, 0, sizeof W);
    W.g = g;
    W.next_id = FIRST_INST_ID; W.goto_room = -1;
    W.lives = 3; W.health = 100; W.room_speed = 25;
    for (k = 0; k < MAX_BGS; k++) { W.back[k].index = -1; W.back[k].alpha = 1; W.back[k].blend = 0xffffff; }
    sym_intern("x");
    gml_set_resolvers(res_const, res_script, res_builtin);
    build_event_tables(); build_pairs(); build_port_changes();
    W.room_first = g->nroomorder ? g->roomorder[0] : 0;
    W.room_last = g->nroomorder ? g->roomorder[g->nroomorder - 1] : 0;
}
void engine_start(void) { load_room(W.room_first, 1); }

int engine_room_index_valid(int r) { return r >= 0 && r < W.g->nroom && W.g->room[r].name; }

/* the places the pointer can jump to: centres of the visible instances that react to the mouse */
int engine_clickables(double* xs, double* ys, int max) {
    int k, n = 0;
    for (k = 0; k < W.ninst && n < max; k++) {
        Inst* i = W.inst[k];
        if (i->dead || !(oev[i->obj].mask & (1u << 6))) continue;      /* (the menu buttons are invisible until hovered) */
        if (!inst_bbox(i)) continue;
        if (i->bbr < 0 || i->bbb < 0 || i->bbl >= W.room_w || i->bbt >= W.room_h) continue;
        xs[n] = (i->bbl + i->bbr) / 2.0; ys[n] = (i->bbt + i->bbb) / 2.0; n++;
    }
    return n;
}
