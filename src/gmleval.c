/* GML evaluator: values, variables and scopes, statements. Instance/room state lives in engine.c. */
#include "engine.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEG2RAD (M_PI / 180.0)
#define EPS 1e-5

static void (*g_err_hook)(const char*);
void gml_set_error_hook(void (*fn)(const char*)) { g_err_hook = fn; }
void gml_error(const char* fmt, ...) {
    char buf[400];
    va_list ap;
    extern const char* gml_where_obj; extern int gml_where_type, gml_where_num;
    int n;
    va_start(ap, fmt); n = vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    if (gml_where_obj && n > 0 && n < (int)sizeof buf - 60) snprintf(buf + n, sizeof buf - n, "  [in %s, event %d/%d]", gml_where_obj, gml_where_type, gml_where_num);
    if (g_err_hook) g_err_hook(buf); else fprintf(stderr, "gml: %s\n", buf);
}

/* ------------------------------------------------------------------ values */
double vnum(Val v) { return v.t == V_REAL ? v.d : atof(v.s->s); }
int vtrue(Val v) { return v.t == V_REAL ? v.d >= 0.5 : 0; }
Val vtostr(Val v) {
    char b[64];
    double d;
    int n;
    if (v.t == V_STR) return vcopy(v);
    d = v.d;
    if (d == floor(d) && fabs(d) < 1e15) n = snprintf(b, sizeof b, "%.0f", d);
    else {
        n = snprintf(b, sizeof b, "%.2f", d);
        while (n > 0 && b[n - 1] == '0') b[--n] = 0;
        if (n > 0 && b[n - 1] == '.') b[--n] = 0;
        if (!strcmp(b, "-0")) { b[0] = '0'; b[1] = 0; n = 1; }
    }
    return vstr(str_new(b, n));
}

/* ------------------------------------------------------------------ built-in variables */
static void sync_polar(Inst* i) {                       /* hspeed/vspeed -> speed/direction */
    double h = i->hspeed, v = i->vspeed;
    i->speed = sqrt(h * h + v * v);
    if (h != 0 || v != 0) {
        double d = atan2(-v, h) / DEG2RAD;
        if (d < 0) d += 360;
        i->direction = d;
    }
}
static void sync_cart(Inst* i) {                        /* speed/direction -> hspeed/vspeed */
    i->hspeed = i->speed * cos(i->direction * DEG2RAD);
    i->vspeed = -i->speed * sin(i->direction * DEG2RAD);
}
static GSprite* spr_of(int idx) { return idx >= 0 && idx < W.g->nsprite && W.g->sprite[idx].name ? &W.g->sprite[idx] : NULL; }
int inst_bbox(Inst* i);       /* engine.c: fills bbl..bbb */

Val bvar_get(Inst* i, int bv, int idx) {
    GSprite* sp;
    switch (bv) {
    case BV_x: return vreal(i->x);
    case BV_y: return vreal(i->y);
    case BV_xprevious: return vreal(i->xprev);
    case BV_yprevious: return vreal(i->yprev);
    case BV_xstart: return vreal(i->xstart);
    case BV_ystart: return vreal(i->ystart);
    case BV_hspeed: return vreal(i->hspeed);
    case BV_vspeed: return vreal(i->vspeed);
    case BV_speed: return vreal(i->speed);
    case BV_direction: return vreal(i->direction);
    case BV_gravity: return vreal(i->gravity);
    case BV_gravity_direction: return vreal(i->gdir);
    case BV_friction: return vreal(i->friction);
    case BV_sprite_index: return vreal(i->sprite);
    case BV_image_index: return vreal(i->image_index);
    case BV_image_speed: return vreal(i->image_speed);
    case BV_image_single: return vreal(i->image_single);
    case BV_image_xscale: return vreal(i->xscale);
    case BV_image_yscale: return vreal(i->yscale);
    case BV_image_angle: return vreal(i->angle);
    case BV_image_alpha: return vreal(i->alpha);
    case BV_image_blend: return vreal(i->blend);
    case BV_depth: return vreal(i->depth);
    case BV_visible: return vreal(i->visible);
    case BV_solid: return vreal(i->solid);
    case BV_persistent: return vreal(i->persistent);
    case BV_mask_index: return vreal(i->mask);
    case BV_object_index: return vreal(i->obj);
    case BV_id: return vreal(i->id);
    case BV_sprite_width: sp = spr_of(i->sprite); return vreal(sp ? sp->w * i->xscale : 0);
    case BV_sprite_height: sp = spr_of(i->sprite); return vreal(sp ? sp->h * i->yscale : 0);
    case BV_sprite_xoffset: sp = spr_of(i->sprite); return vreal(sp ? sp->ox : 0);
    case BV_sprite_yoffset: sp = spr_of(i->sprite); return vreal(sp ? sp->oy : 0);
    case BV_image_number: sp = spr_of(i->sprite); return vreal(sp ? sp->nf : 0);
    case BV_bbox_left: inst_bbox(i); return vreal(i->bbl);
    case BV_bbox_right: inst_bbox(i); return vreal(i->bbr);
    case BV_bbox_top: inst_bbox(i); return vreal(i->bbt);
    case BV_bbox_bottom: inst_bbox(i); return vreal(i->bbb);
    case BV_path_index: return vreal(i->path_index);
    case BV_path_position: return vreal(i->path_pos);
    case BV_path_positionprevious: return vreal(i->path_posprev);
    case BV_path_speed: return vreal(i->path_speed);
    case BV_path_orientation: return vreal(i->path_orient);
    case BV_path_scale: return vreal(i->path_scale);
    case BV_path_endaction: return vreal(i->path_end);
    case BV_timeline_index: return vreal(i->tl_index);
    case BV_timeline_position: return vreal(i->tl_pos);
    case BV_timeline_speed: return vreal(i->tl_speed);
    case BV_timeline_running: return vreal(i->tl_running);
    case BV_timeline_loop: return vreal(i->tl_loop);
    case BV_alarm: return vreal(idx >= 0 && idx < 12 ? i->alarm[idx] : -1);
    /* world */
    case BV_room: return vreal(W.room);
    case BV_room_speed: return vreal(W.room_speed);
    case BV_room_width: return vreal(W.room_w);
    case BV_room_height: return vreal(W.room_h);
    case BV_room_caption: return vstr_c(W.room_caption ? W.room_caption : "");
    case BV_room_persistent: return vreal(W.room_persistent);
    case BV_room_first: return vreal(W.room_first);
    case BV_room_last: return vreal(W.room_last);
    case BV_mouse_x: return vreal(W.mouse_x);
    case BV_mouse_y: return vreal(W.mouse_y);
    case BV_mouse_button: return vreal(W.mouse_button);
    case BV_mouse_lastbutton: return vreal(W.mouse_last);
    case BV_keyboard_key: return vreal(W.key_cur);
    case BV_keyboard_lastkey: return vreal(W.key_last);
    case BV_keyboard_lastchar: return vstr_c("");
    case BV_keyboard_string: return vstr_c("");
    case BV_score: return vreal(W.score);
    case BV_lives: return vreal(W.lives);
    case BV_health: return vreal(W.health);
    case BV_show_score: return vreal(W.show_score);
    case BV_show_lives: return vreal(W.show_lives);
    case BV_show_health: return vreal(W.show_health);
    case BV_fps: return vreal(W.fps);
    case BV_current_time: return vreal((double)W.tick * 1000.0 / (W.room_speed > 0 ? W.room_speed : 30));
    case BV_instance_count: { int n = 0, k; for (k = 0; k < W.ninst; k++) n += !W.inst[k]->dead; return vreal(n); }
    case BV_background_color: return vreal(W.bgcolor);
    case BV_view_enabled: return vreal(W.views_on);
    case BV_view_current: return vreal(W.cur_view);
    case BV_view_visible: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].visible : 0);
    case BV_view_xview: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].xv : 0);
    case BV_view_yview: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].yv : 0);
    case BV_view_wview: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].wv : 0);
    case BV_view_hview: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].hv : 0);
    case BV_view_xport: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].xp : 0);
    case BV_view_yport: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].yp : 0);
    case BV_view_wport: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].wp : 0);
    case BV_view_hport: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].hp : 0);
    case BV_view_hborder: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].hb : 0);
    case BV_view_vborder: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].vb : 0);
    case BV_view_hspeed: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].hs : 0);
    case BV_view_vspeed: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].vs : 0);
    case BV_view_object: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].follow : -1);
    case BV_view_angle: return vreal(idx >= 0 && idx < MAX_VIEWS ? W.view[idx].angle : 0);
    case BV_background_index: return vreal(idx >= 0 && idx < MAX_BGS ? W.back[idx].index : -1);
    case BV_background_x: return vreal(idx >= 0 && idx < MAX_BGS ? W.back[idx].x : 0);
    case BV_background_y: return vreal(idx >= 0 && idx < MAX_BGS ? W.back[idx].y : 0);
    case BV_background_visible: return vreal(idx >= 0 && idx < MAX_BGS ? W.back[idx].visible : 0);
    case BV_background_foreground: return vreal(idx >= 0 && idx < MAX_BGS ? W.back[idx].fg : 0);
    case BV_background_hspeed: return vreal(idx >= 0 && idx < MAX_BGS ? W.back[idx].hs : 0);
    case BV_background_vspeed: return vreal(idx >= 0 && idx < MAX_BGS ? W.back[idx].vs : 0);
    case BV_background_alpha: return vreal(idx >= 0 && idx < MAX_BGS ? W.back[idx].alpha : 1);
    case BV_background_blend: return vreal(idx >= 0 && idx < MAX_BGS ? W.back[idx].blend : 0xffffff);
    case BV_game_id: return vreal(W.g->gameid);
    case BV_working_directory: case BV_program_directory: case BV_temp_directory: return vstr_c(W.save_dir);
    case BV_error_occurred: return vreal(0);
    case BV_error_last: return vstr_c("");
    case BV_secure_mode: case BV_debug_mode: return vreal(0);
    case BV_cursor_sprite: return vreal(-1);
    case BV_transition_kind: case BV_transition_steps: return vreal(0);
    case BV_argument_count: return vreal(0);
    case BV_current_year: return vreal(2005); case BV_current_month: return vreal(1); case BV_current_day: return vreal(1);
    case BV_current_hour: case BV_current_minute: case BV_current_second: case BV_current_weekday: return vreal(0);
    default: return vreal(0);
    }
}

void bvar_set(Inst* i, int bv, int idx, Val v) {
    double d = vnum(v);
    switch (bv) {
    case BV_x: i->x = d; inst_touch(i); break;
    case BV_y: i->y = d; inst_touch(i); break;
    case BV_xprevious: i->xprev = d; break;
    case BV_yprevious: i->yprev = d; break;
    case BV_xstart: i->xstart = d; break;
    case BV_ystart: i->ystart = d; break;
    case BV_hspeed: i->hspeed = d; sync_polar(i); break;
    case BV_vspeed: i->vspeed = d; sync_polar(i); break;
    case BV_speed: i->speed = d; sync_cart(i); break;
    case BV_direction: i->direction = d; sync_cart(i); break;
    case BV_gravity: i->gravity = d; break;
    case BV_gravity_direction: i->gdir = d; break;
    case BV_friction: i->friction = d; break;
    case BV_sprite_index: i->sprite = (int)d; inst_touch(i); break;
    case BV_image_index: i->image_index = d; break;
    case BV_image_speed: i->image_speed = d; break;
    case BV_image_single: i->image_single = d; break;
    case BV_image_xscale: i->xscale = d; inst_touch(i); break;
    case BV_image_yscale: i->yscale = d; inst_touch(i); break;
    case BV_image_angle: i->angle = d; break;
    case BV_image_alpha: i->alpha = d; break;
    case BV_image_blend: i->blend = (int)d; break;
    case BV_depth: i->depth = (int)d; break;
    case BV_visible: i->visible = d >= 0.5; break;
    case BV_solid: { extern void solid_changed(void); i->solid = d >= 0.5; solid_changed(); break; }
    case BV_persistent: i->persistent = d >= 0.5; break;
    case BV_mask_index: i->mask = (int)d; inst_touch(i); break;
    case BV_path_position: i->path_pos = d; break;
    case BV_path_speed: i->path_speed = d; break;
    case BV_path_scale: i->path_scale = d; break;
    case BV_path_orientation: i->path_orient = (int)d; break;
    case BV_path_endaction: i->path_end = (int)d; break;
    case BV_timeline_index: i->tl_index = (int)d; break;
    case BV_timeline_position: i->tl_pos = d; break;
    case BV_timeline_speed: i->tl_speed = d; break;
    case BV_timeline_running: i->tl_running = d >= 0.5; break;
    case BV_timeline_loop: i->tl_loop = d >= 0.5; break;
    case BV_alarm: if (idx >= 0 && idx < 12) i->alarm[idx] = (int)d; break;
    case BV_room_speed: W.room_speed = (int)d; break;
    case BV_room_caption: break;
    case BV_room_persistent: W.room_persistent = d >= 0.5; break;
    case BV_score: W.score = d; break;
    case BV_lives: W.lives = d; break;
    case BV_health: W.health = d; break;
    case BV_show_score: W.show_score = d >= 0.5; break;
    case BV_show_lives: W.show_lives = d >= 0.5; break;
    case BV_show_health: W.show_health = d >= 0.5; break;
    case BV_background_color: W.bgcolor = (unsigned)d; break;
    case BV_view_enabled: W.views_on = d >= 0.5; break;
    case BV_view_visible: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].visible = d >= 0.5; break;
    case BV_view_xview: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].xv = (int)d; break;
    case BV_view_yview: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].yv = (int)d; break;
    case BV_view_wview: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].wv = (int)d; break;
    case BV_view_hview: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].hv = (int)d; break;
    case BV_view_xport: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].xp = (int)d; break;
    case BV_view_yport: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].yp = (int)d; break;
    case BV_view_wport: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].wp = (int)d; break;
    case BV_view_hport: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].hp = (int)d; break;
    case BV_view_hborder: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].hb = (int)d; break;
    case BV_view_vborder: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].vb = (int)d; break;
    case BV_view_hspeed: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].hs = (int)d; break;
    case BV_view_vspeed: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].vs = (int)d; break;
    case BV_view_object: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].follow = (int)d; break;
    case BV_view_angle: if (idx >= 0 && idx < MAX_VIEWS) W.view[idx].angle = d; break;
    case BV_background_index: if (idx >= 0 && idx < MAX_BGS) W.back[idx].index = (int)d; break;
    case BV_background_x: if (idx >= 0 && idx < MAX_BGS) W.back[idx].x = (int)d; break;
    case BV_background_y: if (idx >= 0 && idx < MAX_BGS) W.back[idx].y = (int)d; break;
    case BV_background_visible: if (idx >= 0 && idx < MAX_BGS) W.back[idx].visible = d >= 0.5; break;
    case BV_background_foreground: if (idx >= 0 && idx < MAX_BGS) W.back[idx].fg = d >= 0.5; break;
    case BV_background_hspeed: if (idx >= 0 && idx < MAX_BGS) W.back[idx].hs = (int)d; break;
    case BV_background_vspeed: if (idx >= 0 && idx < MAX_BGS) W.back[idx].vs = (int)d; break;
    case BV_background_alpha: if (idx >= 0 && idx < MAX_BGS) W.back[idx].alpha = d; break;
    case BV_background_blend: if (idx >= 0 && idx < MAX_BGS) W.back[idx].blend = (int)d; break;
    case BV_mouse_x: W.mouse_x = (int)d; break;
    case BV_mouse_y: W.mouse_y = (int)d; break;
    case BV_keyboard_key: W.key_cur = (int)d; break;
    case BV_keyboard_lastkey: W.key_last = (int)d; break;
    case BV_cursor_sprite: case BV_keyboard_string: case BV_transition_kind: case BV_transition_steps: break;
    default: break;                                      /* read-only or not implemented: ignored */
    }
}

/* ------------------------------------------------------------------ globals */
static Val* gslot(int sym, int create) {
    if (sym >= W.ngvar) {
        int n = sym + 256, k;
        if (!create) return NULL;
        W.gvar = realloc(W.gvar, (size_t)n * sizeof(Val)); W.ghas = realloc(W.ghas, (size_t)n);
        for (k = W.ngvar; k < n; k++) { W.gvar[k] = vreal(0); W.ghas[k] = 0; }
        W.ngvar = n;
    }
    if (!W.ghas[sym]) { if (!create) return NULL; W.ghas[sym] = 1; }
    return &W.gvar[sym];
}
int global_exists(int sym) { return sym < W.ngvar && W.ghas[sym]; }
Val global_get(int sym) { Val* s = gslot(sym, 0); return s ? vcopy(*s) : vreal(0); }
void global_set(int sym, Val v) { Val* s = gslot(sym, 1); vfree(*s); *s = v; }

/* ------------------------------------------------------------------ targets */
int targets(double spec, Inst* self, Inst* other, Inst*** out) {
    int n = 0, k, cap = 0, id = (int)spec;
    Inst** r = NULL;
    *out = NULL;
    if (id == -1) { if (!self) return 0; r = malloc(sizeof(Inst*)); r[0] = self; *out = r; return 1; }
    if (id == -2) { if (!other) return 0; r = malloc(sizeof(Inst*)); r[0] = other; *out = r; return 1; }
    if (id == -4) return 0;
    if (id >= FIRST_INST_ID) {
        Inst* t = inst_by_id(id);
        if (!t || t->dead) return 0;
        r = malloc(sizeof(Inst*)); r[0] = t; *out = r; return 1;
    }
    if (id >= 0) {
        extern int obj_instance_count(int); extern int obj_collect(int, Inst**);
        n = obj_instance_count(id);
        if (!n) return 0;
        r = malloc((size_t)n * sizeof(Inst*));
        n = obj_collect(id, r);
        *out = r;
        return n;
    }
    cap = W.ninst + 1;
    r = malloc((size_t)cap * sizeof(Inst*));
    for (k = 0; k < W.ninst; k++) {
        Inst* t = W.inst[k];
        if (t->dead) continue;
        if (id == -3) r[n++] = t;
    }
    if (!n) { free(r); return 0; }
    *out = r;
    return n;
}
static Inst* first_target(double spec, Inst* self, Inst* other) {
    Inst** t; int n = targets(spec, self, other, &t);
    Inst* r;
    if (!n) return NULL;
    r = t[0]; free(t);
    return r;
}

/* ------------------------------------------------------------------ evaluator */
enum { R_NORMAL = 0, R_BREAK, R_CONTINUE, R_EXIT, R_RETURN };
static Val eval(Node* n, Ctx* c);
static int exec(Node* n, Ctx* c);
GmlCode* engine_script_code(int idx);

static int node_index(Node* v, int k, Ctx* c) { Val t; int r; if (!v->idx[k]) return 0; t = eval(v->idx[k], c); r = (int)floor(vnum(t) + 0.5); vfree(t); return r; }

static Val var_read(Node* v, Ctx* c) {
    int idx;
    Inst* t;
    if (v->scope == SC_LOCAL) {
        if (v->sym <= -100) { idx = node_index(v, 0, c); return idx >= 0 && idx < c->nargs ? vcopy(c->args[idx]) : vreal(0); }
        if (v->sym < 0) { int a = -1 - v->sym; return a < c->nargs ? vcopy(c->args[a]) : vreal(0); }
        return vcopy(c->locals[v->sym]);
    }
    if (v->scope == SC_GLOBAL) {
        if (v->flags & NF_BUILTIN) { idx = node_index(v, 0, c); return bvar_get(c->self, v->sym, idx); }
        return global_get(v->sym);
    }
    if (v->scope == SC_SELF) t = c->self;
    else if (v->scope == SC_OTHER) t = c->other;
    else if (v->scope == SC_ALL) t = first_target(-3, c->self, c->other);
    else if (v->scope == SC_NOONE) t = NULL;
    else {                                                /* SC_EXPR: an object name or an instance id */
        Val s = eval(v->a, c);
        t = first_target(vnum(s), c->self, c->other);
        vfree(s);
    }
    if (!t) { if (!(v->flags & NF_BUILTIN) || v->scope != SC_SELF) gml_error("read of '%s' on a missing instance", sym_name(v->sym)); return vreal(0); }
    if (v->flags & NF_BUILTIN) { idx = node_index(v, 0, c); return bvar_get(t, v->sym, idx); }
    {
        int found = 0;
        Val r = inst_var_get(t, v->sym, &found);
        if (!found) {
            if (v->scope == SC_SELF || v->scope == SC_OTHER) gml_error("unknown variable %s (object %s)", sym_name(v->sym), W.g->obj[t->obj].name);
            return vreal(0);
        }
        return r;
    }
}
static void var_write(Node* v, Ctx* c, Val val) {          /* takes ownership of val */
    int idx;
    Inst* t;
    if (v->scope == SC_LOCAL) {
        if (v->sym < 0) { vfree(val); return; }           /* arguments are read-only here */
        vfree(c->locals[v->sym]); c->locals[v->sym] = val; return;
    }
    if (v->scope == SC_GLOBAL) {
        if (v->flags & NF_BUILTIN) { idx = node_index(v, 0, c); bvar_set(c->self, v->sym, idx, val); vfree(val); return; }
        global_set(v->sym, val); return;
    }
    if (v->scope == SC_SELF || v->scope == SC_OTHER) {
        t = v->scope == SC_SELF ? c->self : c->other;
        if (!t) { vfree(val); return; }
        if (v->flags & NF_BUILTIN) { idx = node_index(v, 0, c); bvar_set(t, v->sym, idx, val); vfree(val); }
        else inst_var_set(t, v->sym, val);
        return;
    }
    if (v->scope == SC_ALL || v->scope == SC_EXPR) {        /* sets it in every matching instance */
        Inst** ts; int n, k;
        Val s;
        if (v->scope == SC_ALL) s = vreal(-3); else s = eval(v->a, c);
        n = targets(vnum(s), c->self, c->other, &ts);
        vfree(s);
        idx = (v->flags & NF_BUILTIN) ? node_index(v, 0, c) : 0;
        for (k = 0; k < n; k++) {
            if (v->flags & NF_BUILTIN) bvar_set(ts[k], v->sym, idx, val); else inst_var_set(ts[k], v->sym, vcopy(val));
        }
        free(ts);
        vfree(val);
        return;
    }
    vfree(val);
}

static int cmp_vals(Val a, Val b, int op) {
    if (a.t == V_STR || b.t == V_STR) {
        int r;
        Val sa = vtostr(a), sb = vtostr(b);
        r = strcmp(sa.s->s, sb.s->s);
        vfree(sa); vfree(sb);
        switch (op) { case OP_LT: return r < 0; case OP_LE: return r <= 0; case OP_EQ: return r == 0; case OP_NE: return r != 0; case OP_GT: return r > 0; default: return r >= 0; }
    }
    switch (op) {
    case OP_LT: return a.d < b.d;
    case OP_LE: return a.d < b.d + EPS;
    case OP_EQ: return fabs(a.d - b.d) < EPS;
    case OP_NE: return !(fabs(a.d - b.d) < EPS);
    case OP_GT: return a.d > b.d;
    default: return a.d > b.d - EPS;
    }
}
static Val arith(int op, Val a, Val b) {                    /* consumes a and b */
    Val r;
    double x, y;
    if (op == OP_ADD && (a.t == V_STR || b.t == V_STR)) {
        Val sa = vtostr(a), sb = vtostr(b);
        Str* s = str_new(NULL, sa.s->len + sb.s->len);
        memcpy(s->s, sa.s->s, (size_t)sa.s->len); memcpy(s->s + sa.s->len, sb.s->s, (size_t)sb.s->len);
        vfree(a); vfree(b); vfree(sa); vfree(sb);
        return vstr(s);
    }
    x = vnum(a); y = vnum(b);
    vfree(a); vfree(b);
    switch (op) {
    case OP_ADD: r = vreal(x + y); break;
    case OP_SUB: r = vreal(x - y); break;
    case OP_MUL: r = vreal(x * y); break;
    case OP_DIV: if (y == 0) { gml_error("division by zero"); r = vreal(0); } else r = vreal(x / y); break;
    case OP_IDIV: if (y == 0) { gml_error("division by zero"); r = vreal(0); } else r = vreal(trunc(x / y)); break;
    case OP_MOD: if (y == 0) { gml_error("modulo by zero"); r = vreal(0); } else r = vreal(fmod(x, y)); break;
    case OP_BAND: r = vreal((double)((long long)x & (long long)y)); break;
    case OP_BOR: r = vreal((double)((long long)x | (long long)y)); break;
    case OP_BXOR: r = vreal((double)((long long)x ^ (long long)y)); break;
    case OP_SHL: r = vreal((double)((long long)x << (int)y)); break;
    case OP_SHR: r = vreal((double)((long long)x >> (int)y)); break;
    default: r = vreal(0);
    }
    return r;
}

static Val call_script(int idx, int argc, Val* argv, Ctx* c) {
    GmlCode* sc = engine_script_code(idx);
    Val ret = vreal(0);
    if (!sc || sc->err) return ret;
    gml_run(sc, c->self, c->other, argv, argc, &ret);
    return ret;
}

static Val eval(Node* n, Ctx* c) {
    switch (n->k) {
    case N_NUM: return vreal(n->d);
    case N_STR: n->s->rc++; return vstr(n->s);
    case N_VAR: return var_read(n, c);
    case N_ARGC: return vreal(c->nargs);
    case N_UNARY: {
        Val a = eval(n->a, c);
        double d = vnum(a);
        vfree(a);
        switch (n->op) {
        case OP_NEG: return vreal(-d);
        case OP_POS: return vreal(d);
        case OP_NOT: return vreal(!(d >= 0.5));
        default: return vreal((double)(~(long long)d));
        }
    }
    case N_BINARY: {
        Val a, b;
        int op = n->op;
        if (op == OP_AND) { a = eval(n->a, c); if (!vtrue(a)) { vfree(a); return vreal(0); } vfree(a); b = eval(n->b, c); op = vtrue(b); vfree(b); return vreal(op); }
        if (op == OP_OR) { a = eval(n->a, c); if (vtrue(a)) { vfree(a); return vreal(1); } vfree(a); b = eval(n->b, c); op = vtrue(b); vfree(b); return vreal(op); }
        a = eval(n->a, c); b = eval(n->b, c);
        if (op == OP_XOR) { int r = vtrue(a) != vtrue(b); vfree(a); vfree(b); return vreal(r); }
        if (op >= OP_LT && op <= OP_GE) { int r = cmp_vals(a, b, op); vfree(a); vfree(b); return vreal(r); }
        return arith(op, a, b);
    }
    case N_CALL: {
        const Builtin* f = (const Builtin*)n->fn;
        Val argv[16];
        Val r;
        int i, argc = n->n;
        if (!f) { gml_error("unknown function %s", n->s ? n->s->s : "?"); return vreal(0); }
        if (argc > 16) argc = 16;
        for (i = 0; i < argc; i++) argv[i] = eval(n->list[i], c);
        if (argc < f->minargs) { gml_error("%s: too few arguments (%d)", f->name, argc); for (i = 0; i < argc; i++) vfree(argv[i]); return vreal(0); }
        r = f->fn(c->self, c->other, argc, argv);
        for (i = 0; i < argc; i++) vfree(argv[i]);
        return r;
    }
    case N_SCRIPT: {
        Val argv[16], r;
        int i, argc = n->n > 16 ? 16 : n->n;
        for (i = 0; i < argc; i++) argv[i] = eval(n->list[i], c);
        r = call_script(n->sym, argc, argv, c);
        for (i = 0; i < argc; i++) vfree(argv[i]);
        return r;
    }
    default: return vreal(0);
    }
}

static int exec_list(Node** l, int n, Ctx* c) {
    int i, r;
    for (i = 0; i < n; i++) { r = exec(l[i], c); if (r) return r; }
    return R_NORMAL;
}
static int exec(Node* n, Ctx* c) {
    int r;
    switch (n->k) {
    case N_NOP: return R_NORMAL;
    case N_BLOCK: return exec_list(n->list, n->n, c);
    case N_EXPR: { Val v = eval(n->a, c); vfree(v); return R_NORMAL; }
    case N_ASSIGN: {
        Val rhs = eval(n->b, c);
        if (n->op != OP_SET) { Val cur = var_read(n->a, c); rhs = arith(n->op, cur, rhs); }
        var_write(n->a, c, rhs);
        return R_NORMAL;
    }
    case N_IF: { Val t = eval(n->a, c); int ok = vtrue(t); vfree(t); if (ok) return exec(n->b, c); if (n->c) return exec(n->c, c); return R_NORMAL; }
    case N_WHILE:
        for (;;) {
            Val t = eval(n->a, c); int ok = vtrue(t); vfree(t);
            if (!ok) break;
            r = exec(n->b, c);
            if (r == R_BREAK) break;
            if (r == R_EXIT || r == R_RETURN) return r;
        }
        return R_NORMAL;
    case N_DO:
        for (;;) {
            Val t;
            int ok;
            r = exec(n->b, c);
            if (r == R_BREAK) break;
            if (r == R_EXIT || r == R_RETURN) return r;
            t = eval(n->a, c); ok = vtrue(t); vfree(t);
            if (ok) break;
        }
        return R_NORMAL;
    case N_FOR:
        r = exec(n->a, c);
        if (r) return r;
        for (;;) {
            Val t = eval(n->b, c); int ok = vtrue(t); vfree(t);
            if (!ok) break;
            r = exec(n->d2, c);
            if (r == R_BREAK) break;
            if (r == R_EXIT || r == R_RETURN) return r;
            r = exec(n->c, c);
            if (r) return r;
        }
        return R_NORMAL;
    case N_REPEAT: {
        Val t = eval(n->a, c); int k = (int)(vnum(t) + 0.5); vfree(t);
        while (k-- > 0) {
            r = exec(n->b, c);
            if (r == R_BREAK) break;
            if (r == R_EXIT || r == R_RETURN) return r;
        }
        return R_NORMAL;
    }
    case N_SWITCH: {
        Val v = eval(n->a, c);
        int i, start = -1, dflt = -1;
        for (i = 0; i < n->n; i++) {
            Node* s = n->list[i];
            if (s->k != N_CASE) continue;
            if (!s->a) { dflt = i; continue; }
            { Val cv = eval(s->a, c); int eq = cmp_vals(v, cv, OP_EQ); vfree(cv); if (eq) { start = i; break; } }
        }
        vfree(v);
        if (start < 0) start = dflt;
        if (start < 0) return R_NORMAL;
        for (i = start; i < n->n; i++) {
            if (n->list[i]->k == N_CASE) continue;
            r = exec(n->list[i], c);
            if (r == R_BREAK) return R_NORMAL;
            if (r) return r;
        }
        return R_NORMAL;
    }
    case N_WITH: {
        Val s = eval(n->a, c);
        Inst** ts; int cnt, k, res = R_NORMAL;
        Inst* so = c->self; Inst* oo = c->other;
        cnt = targets(vnum(s), c->self, c->other, &ts);
        vfree(s);
        for (k = 0; k < cnt; k++) {
            if (ts[k]->dead) continue;
            c->other = so; c->self = ts[k];
            r = exec(n->b, c);
            if (r == R_BREAK) break;
            if (r == R_EXIT || r == R_RETURN) { res = r; break; }
        }
        c->self = so; c->other = oo;
        free(ts);
        return res;
    }
    case N_BREAK: return R_BREAK;
    case N_CONTINUE: return R_CONTINUE;
    case N_EXIT: return R_EXIT;
    case N_RETURN: { Val v = eval(n->a, c); vfree(c->ret); c->ret = v; return R_RETURN; }
    default: return R_NORMAL;
    }
}

void gml_run(GmlCode* code, Inst* self, Inst* other, Val* args, int nargs, Val* ret) {
    Ctx c;
    int i;
    if (!code || !code->body || code->err) return;
    c.self = self; c.other = other; c.args = args; c.nargs = nargs; c.ret = vreal(0);
    for (i = 0; i < code->nlocals; i++) c.locals[i] = vreal(0);
    exec(code->body, &c);
    for (i = 0; i < code->nlocals; i++) vfree(c.locals[i]);
    if (ret) *ret = c.ret; else vfree(c.ret);
}
