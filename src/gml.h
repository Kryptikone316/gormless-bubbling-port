/* GML (Game Maker Language, GM6 dialect): values, AST, parser. The evaluator is in gmleval.c, the game in engine.c. */
#ifndef GML_H
#define GML_H
#include <stdint.h>
#include <stddef.h>

/* ------------------------------------------------------------------ values */
typedef struct Str { int rc, len; char s[4]; } Str;                 /* immutable, reference counted, NUL terminated */
enum { V_REAL = 0, V_STR = 1 };
typedef struct { int t; union { double d; Str* s; }; } Val;

Str* str_new(const char* s, int len);
static inline Val vreal(double d) { Val v; v.t = V_REAL; v.d = d; return v; }
static inline Val vstr(Str* s) { Val v; v.t = V_STR; v.s = s; return v; }       /* takes the caller's reference */
Val vcopy(Val v);                                                    /* new reference */
void vfree(Val v);
Val vstr_c(const char* c);
const char* vcstr(Val* v);                                           /* "" for reals (use vtostr for numbers) */

/* ------------------------------------------------------------------ symbols */
int sym_intern(const char* name);                                    /* stable small id for a name */
const char* sym_name(int id);
int sym_count(void);

/* The instance variables the engine implements itself (fields of the instance struct); everything else is a user variable. */
#define BUILTIN_VARS(X) \
    X(x) X(y) X(xprevious) X(yprevious) X(xstart) X(ystart) X(hspeed) X(vspeed) X(speed) X(direction) \
    X(gravity) X(gravity_direction) X(friction) X(sprite_index) X(image_index) X(image_speed) X(image_single) \
    X(image_xscale) X(image_yscale) X(image_angle) X(image_alpha) X(image_blend) X(depth) X(visible) X(solid) \
    X(persistent) X(mask_index) X(object_index) X(id) X(sprite_width) X(sprite_height) X(sprite_xoffset) \
    X(sprite_yoffset) X(image_number) X(bbox_left) X(bbox_right) X(bbox_top) X(bbox_bottom) \
    X(path_index) X(path_position) X(path_positionprevious) X(path_speed) X(path_orientation) X(path_scale) X(path_endaction) \
    X(timeline_index) X(timeline_position) X(timeline_speed) X(timeline_running) X(timeline_loop) X(alarm) \
    X(room) X(room_speed) X(room_width) X(room_height) X(room_caption) X(room_persistent) \
    X(mouse_x) X(mouse_y) X(mouse_button) X(mouse_lastbutton) X(keyboard_key) X(keyboard_lastkey) X(keyboard_lastchar) X(keyboard_string) \
    X(score) X(lives) X(health) X(fps) X(current_time) X(instance_count) X(background_color) X(background_index) X(background_x) X(background_y) \
    X(background_visible) X(background_foreground) X(background_hspeed) X(background_vspeed) X(background_alpha) X(background_blend) \
    X(view_enabled) X(view_current) X(view_visible) X(view_xview) X(view_yview) X(view_wview) X(view_hview) X(view_xport) X(view_yport) \
    X(view_wport) X(view_hport) X(view_hborder) X(view_vborder) X(view_hspeed) X(view_vspeed) X(view_object) X(view_angle) \
    X(show_score) X(show_lives) X(show_health) X(room_first) X(room_last) X(argument_count) X(cursor_sprite) X(transition_kind) X(transition_steps) \
    X(working_directory) X(program_directory) X(temp_directory) X(error_occurred) X(error_last) X(secure_mode) X(debug_mode) X(game_id) \
    X(current_year) X(current_month) X(current_day) X(current_hour) X(current_minute) X(current_second) X(current_weekday) \
    X(mouse_xview_dummy)
enum {
#define X(n) BV_##n,
    BUILTIN_VARS(X)
#undef X
    BV_COUNT
};

/* ------------------------------------------------------------------ AST */
enum {
    /* expressions */
    N_NUM, N_STR, N_VAR, N_UNARY, N_BINARY, N_CALL, N_SCRIPT, N_ARGC,
    /* statements */
    N_BLOCK, N_IF, N_WHILE, N_DO, N_FOR, N_REPEAT, N_SWITCH, N_WITH, N_BREAK, N_CONTINUE, N_EXIT, N_RETURN,
    N_ASSIGN, N_EXPR, N_NOP, N_CASE
};
/* where a variable lives */
enum { SC_SELF, SC_OTHER, SC_GLOBAL, SC_LOCAL, SC_ALL, SC_NOONE, SC_OBJ, SC_EXPR };
/* operators */
enum {
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_IDIV, OP_MOD, OP_AND, OP_OR, OP_XOR, OP_LT, OP_LE, OP_EQ, OP_NE, OP_GT, OP_GE,
    OP_BAND, OP_BOR, OP_BXOR, OP_SHL, OP_SHR, OP_NEG, OP_NOT, OP_BNOT, OP_POS, OP_SET
};
typedef struct Node Node;
struct Inst;
typedef Val (*GmlFn)(struct Inst* self, struct Inst* other, int argc, Val* argv);
struct Node {
    uint8_t k, op, scope, flags;
    int sym;                      /* variable symbol, builtin id (flags&1), local slot, script index, ... */
    int line;
    double d;                     /* N_NUM */
    Str* s;                       /* N_STR */
    Node *a, *b, *c, *d2;         /* children */
    Node* idx[2];                 /* array subscripts of a variable */
    Node** list; int n;           /* block statements, call arguments, switch cases */
    const void* fn;               /* N_CALL: builtin table entry */
    int* caseofs;                 /* N_SWITCH: unused */
};
enum { NF_BUILTIN = 1 };

typedef struct {
    Node* body;
    int nlocals;                  /* declared locals (var) + argument slots */
    int nargs_used;
    char* err;                    /* NULL when it compiled */
    char* src;
} GmlCode;

/* A resolver turns names into constants (resource ids, c_red, vk_left, ...). It returns 1 and sets *v when it knows the name. */
typedef int (*GmlConstFn)(const char* name, double* v);
typedef int (*GmlScriptFn)(const char* name);          /* script index or -1 */
typedef const void* (*GmlBuiltinFn)(const char* name, int* minargs, int* maxargs);   /* builtin function entry or NULL */
void gml_set_resolvers(GmlConstFn consts, GmlScriptFn scripts, GmlBuiltinFn builtins);
int gml_builtin_var(const char* name);                 /* BV_* or -1 */

GmlCode* gml_compile(const char* src, const char* where);
void gml_free(GmlCode* c);

#endif
