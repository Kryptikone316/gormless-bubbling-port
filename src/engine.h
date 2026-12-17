/* Runtime of the engine: instances, world state, evaluator entry points. */
#ifndef ENGINE_H
#define ENGINE_H
#include "gm.h"
#include "gml.h"

#define FIRST_INST_ID 100001
#define MAX_VIEWS 8
#define MAX_BGS 8

typedef struct { int key; Val v; } VarSlot;          /* key = symbol + 1; 0 = empty */

typedef struct Inst {
    int id, obj;
    uint8_t dead, created, visible, solid, persistent, mouse_in;
    uint8_t stuck;                                    /* ticks an enemy has been inside a platform; sits in padding, so saves keep their layout */
    int depth;
    double x, y, xprev, yprev, xstart, ystart;
    double hspeed, vspeed, speed, direction, gravity, gdir, friction;
    int sprite, mask;
    double image_index, image_speed, image_single;
    double xscale, yscale, angle, alpha; int blend;
    int alarm[12];
    int path_index, path_abs; double path_xs, path_ys; double path_pos, path_posprev, path_speed, path_scale; int path_orient, path_end;
    int tl_index; double tl_pos, tl_speed; int tl_running, tl_loop;
    int bb_valid; int bbl, bbr, bbt, bbb;             /* cached instance bounding box in room coordinates */
    VarSlot* vars; int vcap, vcount;
    uint32_t order;                                   /* creation order */
    uint32_t qstamp;                                  /* spatial query de-duplication */
} Inst;

typedef struct { int visible, xv, yv, wv, hv, xp, yp, wp, hp, hb, vb, hs, vs, follow; double angle; } View;
typedef struct { int visible, fg, index, x, y, tileh, tilev, hs, vs, stretch; double alpha; int blend; double fx, fy; } RoomBack;
typedef struct { int x, y, bg, tx, ty, w, h, depth; unsigned id; } Tile;

typedef struct {
    GGame* g;
    /* instances */
    Inst** inst; int ninst, capinst;
    int next_id; uint32_t next_order;
    /* room */
    int room, room_w, room_h, room_speed; char* room_caption; int room_persistent;
    unsigned bgcolor; int drawbg;
    int views_on; View view[MAX_VIEWS]; RoomBack back[MAX_BGS];
    Tile* tile; int ntile, captile;
    int goto_room, restart, end_game;
    int room_first, room_last;
    /* input */
    int mouse_x, mouse_y, mouse_button, mouse_last;
    int key_last, key_cur;
    uint8_t key_down[256], key_pressed[256], key_released[256];
    uint8_t mb_down[4], mb_pressed[4], mb_released[4];
    /* misc built-ins */
    double score, lives, health; int show_score, show_lives, show_health;
    unsigned tick; double fps;
    Val* gvar; uint8_t* ghas; int ngvar;
    int cur_view;
    char save_dir[512];
} World;
extern World W;

/* instances (engine.c) */
Inst* inst_create(int obj, double x, double y, int run_create_event);
void inst_destroy(Inst* i);
Inst* inst_by_id(int id);
int obj_is_a(int obj, int ancestor);                 /* obj == ancestor or a descendant of it */
int obj_exists(int obj);
void inst_dirty(Inst* i);
int port_is_enemy(int obj);                          /* the enemies and their bubbled forms */
void motion_from_cart(Inst* i);                      /* speed and direction from hspeed and vspeed */
void motion_from_polar(Inst* i);                     /* and the other way round */
void inst_touch(Inst* i);                            /* position, size, mask or solidity changed for real: invalidates the spatial grids */
Val inst_var_get(Inst* i, int sym, int* found);
void inst_var_set(Inst* i, int sym, Val v);
int inst_var_has(Inst* i, int sym);

/* evaluator (gmleval.c) */
typedef struct { Inst* self; Inst* other; Val* args; int nargs; Val locals[64]; Val ret; } Ctx;
void gml_run(GmlCode* c, Inst* self, Inst* other, Val* args, int nargs, Val* ret);
void gml_set_error_hook(void (*fn)(const char* msg));
double vnum(Val v);                                  /* a value as a real (strings give 0) */
int vtrue(Val v);
Val vtostr(Val v);                                   /* string(): numbers formatted as GM does */
Val bvar_get(Inst* i, int bv, int idx);              /* built-in variable of an instance (or global state) */
void bvar_set(Inst* i, int bv, int idx, Val v);
/* the instances a target value (object index, instance id, self/other/all/noone) stands for */
int targets(double spec, Inst* self, Inst* other, Inst*** out);   /* caller frees *out */
void gml_error(const char* fmt, ...);

int global_exists(int sym); Val global_get(int sym); void global_set(int sym, Val v);
int inst_bbox(Inst* i);
/* builtin function table (builtins.c) */
typedef struct { const char* name; int minargs, maxargs; GmlFn fn; } Builtin;
const Builtin* builtin_find(const char* name);

/* compiled code attached to the game (engine.c) */
GmlCode* code_for_action(GAction* a, const char* where);

#endif
