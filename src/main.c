/* Gormless Bubbling - port runtime.  Usage: gormless [exe, zip or folder] [save folder] */
#include "render.h"
#include "plat.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

void engine_init(GGame*); void engine_start(void); void engine_step(void); int engine_process_room_change(void);
void gml_seed(uint32_t s);
int engine_clickables(double* xs, double* ys, int max);
int sg_load(const char* name); int sg_save(const char* name);

static const char* config_path = "config.txt";
static unsigned g_prev, g_mask;      /* g_mask: buttons held at a change of screen; they do not count until released */
static int g_sel = 0, g_menu_room;   /* the title screen: which of its buttons is chosen */
static double g_sel_x, g_sel_y;
static int g_unlock_at, g_unlock_banner;      /* the hidden level selector: how far into the sequence; ticks left to say it is open */
/* The port's "High scores" button on the title screen (the original shows its table only when a game ends). Room coordinates. */
#define SCORES_X 400
#define SCORES_Y 456
#define SCORES_W 240
static int g_open_scores;
static int on_title(void) { return W.g->nroomorder > 0 && W.room == W.g->roomorder[0]; }
/* the help and credits panels open where the button is */
static int title_panel_open(void) {
    int k;
    for (k = 0; k < W.ninst; k++) {
        const char* n = W.inst[k]->dead ? NULL : W.g->obj[W.inst[k]->obj].name;
        if (n && (!strcmp(n, "obj_menuapua") || !strcmp(n, "obj_menucredits"))) return 1;
    }
    return 0;
}

static void apply_config(void) { snd_set_volume(CFG.music, CFG.effects); r_set_mode(CFG.stretched); }
static void log_err(const char* m) {          /* each different message once: one of them (the HUD while a player is dying) would repeat every frame */
    static char seen[16][160];
    static int n;
    int k;
    for (k = 0; k < n; k++) if (!strncmp(seen[k], m, sizeof seen[k] - 1)) return;
    if (n == 16) return;
    snprintf(seen[n++], sizeof seen[0], "%s", m);
    fprintf(stderr, "gml: %s\n", m);
}

static void key(int vk, unsigned bits, unsigned held, unsigned down, unsigned up) {
    if (held & bits) W.key_down[vk] = 1;
    if (down & bits) W.key_pressed[vk] = 1;
    if (up & bits) W.key_released[vk] = 1;
}
static int two_players(void) {
    Val v = global_get(sym_intern("ply2"));
    int r = vtrue(v);
    vfree(v);
    return r;
}

/* The hidden level selector: on the title screen, up down up down left right left right L1 R1, one button at a time and nothing else
 * in between, puts "Level select" into the SELECT menu until the game is left. (The d-pad moving between the title's buttons on the
 * way does nothing: only A presses them.) */
static void unlock_input(unsigned down) {
    static const unsigned code[10] = { B_UP, B_DOWN, B_UP, B_DOWN, B_LEFT, B_RIGHT, B_LEFT, B_RIGHT, B_L1, B_R1 };
    int k;
    if (!down || ui_level_select) return;
    if (down != code[g_unlock_at]) { g_unlock_at = down == code[0]; return; }
    if (++g_unlock_at < 10) return;
    g_unlock_at = 0;
    ui_level_select = 1;
    g_unlock_banner = 90;
    fprintf(stderr, "level select unlocked\n");
    for (k = 0; k < W.g->nsound; k++) if (W.g->sound[k].name && !strcmp(W.g->sound[k].name, "snd_bonuspop")) snd_play(k, 0);
}

/* The title screen is worked with the mouse: the d-pad goes from button to button and A clicks the chosen one. The port's own
 * button is the one after the game's (`own`, or -1): the mouse is nowhere while it is chosen. */
static void menu_input(double* xs, double* ys, int n, int own, unsigned held, unsigned down, unsigned up) {
    int k, pick = -1, dx = 0, dy = 0;
    double best = 1e30;
    if (g_sel >= n) g_sel = 0;
    if (down & B_LEFT) dx = -1; else if (down & B_RIGHT) dx = 1; else if (down & B_UP) dy = -1; else if (down & B_DOWN) dy = 1;
    if (dx || dy) for (k = 0; k < n; k++) {
        double vx = xs[k] - xs[g_sel], vy = ys[k] - ys[g_sel], along = vx * dx + vy * dy, across = dx ? vy : vx, score;
        if (k == g_sel || along <= 4) continue;
        score = along + 2.0 * (across < 0 ? -across : across);
        if (score < best) { best = score; pick = k; }
    }
    if (pick >= 0) g_sel = pick;
    g_sel_x = xs[g_sel]; g_sel_y = ys[g_sel];
    if (g_sel == own) {
        W.mouse_x = W.mouse_y = -1000;
        if (down & (B_A | B_START)) g_open_scores = 1;
        return;
    }
    W.mouse_x = (int)g_sel_x; W.mouse_y = (int)g_sel_y;
    W.mb_down[1] = (held & (B_A | B_START)) != 0;
    W.mb_pressed[1] = (down & (B_A | B_START)) != 0;
    W.mb_released[1] = (up & (B_A | B_START)) != 0;
}

/* Pad -> the keys and mouse of the PC game */
static void input_update(int* want_menu) {
    static int sel_down, sel_other;
    unsigned b = plat_buttons(), down, up;
    double xs[32], ys[32];
    int n;
    g_mask &= b;
    b &= ~g_mask;
    down = b & ~g_prev; up = ~b & g_prev;
    g_prev = b;
    memset(W.key_down, 0, sizeof W.key_down);
    W.mb_down[1] = 0;
    if (b & B_SELECT) { g_unlock_at = 0; if (!sel_down) { sel_down = 1; sel_other = 0; } if (b & ~B_SELECT) sel_other = 1; return; }     /* SELECT alone, on release: the port menu */
    if (sel_down) { sel_down = 0; if (!sel_other) *want_menu = 1; }
    n = engine_clickables(xs, ys, 31);
    g_menu_room = n > 0;
    if (n > 0) {
        int own = -1;
        if (on_title()) { own = n; xs[n] = SCORES_X; ys[n] = SCORES_Y; n++; }
        unlock_input(down);
        menu_input(xs, ys, n, own, b, down, up);
        return;
    }
    g_sel = 0;
    g_unlock_at = 0;
    W.mouse_x = W.mouse_y = -1000;
    if (!two_players()) {
        key(37, B_LEFT, b, down, up); key(39, B_RIGHT, b, down, up);
        key(38, B_UP | B_A, b, down, up);
        key(16, B_B | B_X | B_Y | B_R1 | B_L1, b, down, up);        /* Shift: bubble */
    } else {
        key(37, B_LEFT, b, down, up); key(39, B_RIGHT, b, down, up); key(38, B_UP, b, down, up);
        key(16, B_L1, b, down, up);
        key(65, B_Y, b, down, up); key(68, B_A, b, down, up); key(87, B_X, b, down, up);
        key(49, B_R1, b, down, up);
    }
    key(32, B_A | B_B, b, down, up);                              /* Space: leaves the last screen */
    key(27, B_START, b, down, up);                                /* Esc: "Return to Main Menu?" */
}

#ifdef GB_TEST
#include "engine.h"
#include <math.h>
Inst* coll_solid(Inst* self, double x, double y);
static int obj_named(const char* n) { int k; for (k = 0; k < W.g->nobj; k++) if (W.g->obj[k].name && !strcmp(W.g->obj[k].name, n)) return k; return -1; }
static Inst* first_of(int obj) { int k; for (k = 0; k < W.ninst; k++) if (!W.inst[k]->dead && W.inst[k]->obj == obj) return W.inst[k]; return NULL; }
/* test hooks: GB_LURE=tick puts a snake just right of player 1; GB_PURGE=tick removes every enemy; GB_CALM=tick also removes
 * the level-clear check; GB_ONBUBBLE=tick drops player 1 onto its bubble; GB_LOG=1 and GB_TRACE=1 print state */
/* GB_AUDIT=N: the player is removed, every enemy is bubbled every N ticks (so all go through the float-up and break-out cycle),
 * and any enemy that stays inside a wall, leaves the room or stops moving is reported once */
static void audit(int every) {
    static struct { int id; float x, y; int still, wall; char told; } a[4096];
    int k, n = W.ninst, bub = obj_named("obj_ply1ammus");
    if (W.tick == 8) for (k = 0; k < n; k++) if (W.inst[k]->obj == obj_named("obj_ply1") || W.inst[k]->obj == obj_named("obj_ply2")) inst_destroy(W.inst[k]);
    for (k = 0; k < n; k++) {
        Inst* i = W.inst[k];
        const char* nm;
        int j;
        if (i->dead || !port_is_enemy(i->obj)) continue;
        nm = W.g->obj[i->obj].name;
        if (strstr(nm, "pupple") || strstr(nm, "puple") || strstr(nm, "puhkee") || strstr(nm, "pallo")) continue;
        if (every && W.tick % (unsigned)every == 0) { inst_create(bub, i->x, i->y, 1); continue; }
        for (j = 0; j < 4096 && a[j].id && a[j].id != i->id; j++) {}
        if (j == 4096) continue;
        if (!a[j].id) { a[j].id = i->id; a[j].x = (float)i->x; a[j].y = (float)i->y; }
        a[j].still = fabs(i->x - a[j].x) < 3 && fabs(i->y - a[j].y) < 3 ? a[j].still + 1 : 0;
        if (!a[j].still) { a[j].x = (float)i->x; a[j].y = (float)i->y; }
        a[j].wall = coll_solid(i, i->x, i->y) ? a[j].wall + 1 : 0;
        if (a[j].told || W.tick < 20) continue;
        if (a[j].still > 150 || a[j].wall > 40 || i->x < -20 || i->x > W.room_w || i->y < -20 || i->y > W.room_h) {
            a[j].told = 1;
            fprintf(stderr, "AUDIT room %d t%u %s %.0f,%.0f%s%s%s\n", W.room, W.tick, nm + 4, i->x, i->y, a[j].still > 150 ? " STILL" : "", a[j].wall > 40 ? " IN-WALL" : "",
                    i->x < -20 || i->x > W.room_w || i->y < -20 || i->y > W.room_h ? " OUTSIDE" : "");
        }
    }
}
static void test_hooks(void) {
    const char* s;
    int k, ai = obj_named("obj_ai");
    s = getenv("GB_LURE_EVERY");
    if ((s && W.tick % (unsigned)atoi(s) == 0) || ((s = getenv("GB_LURE")) && W.tick == (unsigned)atoi(s))) {
        Inst *p = first_of(obj_named("obj_ply1")), *e = first_of(obj_named("obj_karmes"));
        if (p && e) { e->x = p->x + 48; e->y = p->y; e->hspeed = e->vspeed = e->speed = 0; inst_touch(e); }
    }
    if ((s = getenv("GB_POP")) && W.tick == (unsigned)atoi(s)) {            /* the bubbled snake touches player 1 */
        Inst *p = first_of(obj_named("obj_ply1")), *b = first_of(obj_named("obj_karmespupple"));
        if (p && b) { b->x = p->x; b->y = p->y; inst_touch(b); fprintf(stderr, "pop at %.0f,%.0f\n", p->x, p->y); } else fprintf(stderr, "no bubble to pop\n");
    }
    if (((s = getenv("GB_PURGE_EVERY")) && W.tick % (unsigned)atoi(s) == 0) || ((s = getenv("GB_PURGE")) && W.tick == (unsigned)atoi(s))) for (k = 0; k < W.ninst; k++) if (port_is_enemy(W.inst[k]->obj)) inst_destroy(W.inst[k]);
    if ((s = getenv("GB_AUDIT"))) audit(atoi(s));
    if ((s = getenv("GB_CALM")) && W.tick == (unsigned)atoi(s)) for (k = 0; k < W.ninst; k++)      /* no enemies, and no level-clear check */
        if (port_is_enemy(W.inst[k]->obj) || W.inst[k]->obj == ai) inst_destroy(W.inst[k]);
    if ((s = getenv("GB_ONBUBBLE")) && W.tick == (unsigned)atoi(s)) {       /* player 1 dropped from just above its bubble */
        Inst *p = first_of(obj_named("obj_ply1")), *b = first_of(obj_named("obj_ply1ammus"));
        if (p && b) { p->x = b->x; p->y = b->y - 48; p->hspeed = p->vspeed = p->speed = 0; inst_touch(p); fprintf(stderr, "drop at %.0f,%.0f\n", p->x, p->y); } else fprintf(stderr, "no bubble to land on\n");
    }
    if (getenv("GB_TRACE")) {
        Inst *p = first_of(obj_named("obj_ply1")), *b = first_of(obj_named("obj_ply1ammus"));
        if (p) fprintf(stderr, "t%u p %.2f,%.2f v %.2f dir %.0f", W.tick, p->x, p->y, p->vspeed, p->direction);
        if (b) fprintf(stderr, " | bubble %.2f,%.2f h %.2f v %.2f", b->x, b->y, b->hspeed, b->vspeed);
        fputc('\n', stderr);
    }
    if (getenv("GB_LOG") && W.tick % 10 == 0) {
        int n = 0;
        Inst* p = first_of(obj_named("obj_ply1"));
        for (k = 0; k < W.ninst; k++) if (!W.inst[k]->dead && W.inst[k]->obj != ai && obj_is_a(W.inst[k]->obj, ai)) n++;
        fprintf(stderr, "t%u room %d enemies %d score %.0f player %s %.0f,%.0f\n", W.tick, W.room, n, W.score, p ? "alive" : "-", p ? p->x : 0, p ? p->y : 0);
    }
}
#endif

/* a pointer beside the chosen button of the title screen */
static void draw_marker(void) {
    int sx, sy, i, j;
    uint16_t* fb = plat_fb();
    static unsigned t;
    r_room_to_screen(g_sel_x, g_sel_y, &sx, &sy);
    t++;
    for (j = -7; j <= 7; j++) for (i = -1; i <= 10; i++) {          /* a yellow arrow head with a dark rim, pointing down at the button */
        int w = 9 - (i < 0 ? 0 : i), x = sx + j, y = sy - 26 + i + (int)((t / 6) & 1);
        int aj = j < 0 ? -j : j;
        if (aj > w - 1 || x < 0 || y < 0 || x >= SCR_W || y >= SCR_H) continue;
        fb[y * SCR_W + x] = (aj >= w - 2 || i < 1) ? 0x0000 : 0xFFE0;
    }
}

static void draw_scores_button(void) {
    static int sprite = -2;
    static const char* const label = "High scores";
    int k, sx, sy, x, y;
    if (title_panel_open()) return;
    if (sprite == -2) for (sprite = -1, k = 0; k < W.g->nsprite; k++) if (W.g->sprite[k].name && !strcmp(W.g->sprite[k].name, "spr_plyys1")) sprite = k;
    r_blank_button(sprite, SCORES_X, SCORES_Y, SCORES_W);
    r_room_to_screen(SCORES_X, SCORES_Y, &sx, &sy);
    x = sx - ui_text_w(label, 1) / 2; y = sy - 8;
    for (k = 0; k < 12; k++) ui_text(x + k % 4 - 1, y + k / 4 - 1, label, 1, 0xD6B6);           /* the pale rim of the game's lettering, */
    ui_text(x, y, label, 1, 0x39C0);
    ui_text(x + 1, y, label, 1, 0x39C0);                                                         /* and its heavy dark strokes */
}

int main(int argc, char** argv) {
    const char* exe = argc > 1 ? argv[1] : "gamedata";
    const char* err;
    GGame* g;
    int speed = 0, last_room = -1, skipped = 0;
    if (plat_init()) { fprintf(stderr, "gormless: no display\n"); return 1; }
    plat_set_drain(0);          /* dropping pictures to shorten the display queue is for 60 a second; at 25 the queue never fills */
    config_load(config_path);
    ui_apply = apply_config;
    g = gm_load_exe(exe, &err);
    if (!g) {
        char msg[500];
        snprintf(msg, sizeof msg, "Could not load the game:\n%s\n\nCopy gormlessbubbling.zip (or the\n\"Gormless Bubbling.exe\" inside it) from\nhttps://www.caiman.us/scripts/fw/f1343.html\ninto the port's gamedata folder.", err);
        ui_fatal(msg);
        plat_quit(1);
    }
    gml_set_error_hook(log_err);
    engine_init(g);
    snprintf(W.save_dir, sizeof W.save_dir, "%s", argc > 2 ? argv[2] : "save");
    mkdir(W.save_dir, 0755);
    gml_seed((uint32_t)time(NULL));
#ifdef GB_TEST
    if (getenv("GB_SEED")) gml_seed((uint32_t)atoi(getenv("GB_SEED")));
#endif
    snd_init();
    apply_config();
    engine_start();
    for (;;) {
        int want_menu = 0;
        double t0, t1;
        unsigned b;
        if (W.room_speed != speed) { speed = W.room_speed; plat_set_fps(speed > 5 ? speed : 5); }
        input_update(&want_menu);
        if (want_menu) {
            int r;
            r_draw_world();                  /* the screen without the title hint, which would stick out from behind the menu */
            r = ui_port_menu(config_path);
            if (r == UI_QUIT) break;
            if (r == UI_RETRY) sg_load("levelstart");
            if (r == UI_SAVE) sg_save("manual.sav");
            if (r == UI_LOAD) sg_load("manual.sav");
            if (r == UI_TITLE) W.restart = 1;
            if (r == UI_LEVEL) { W.goto_room = g->roomorder[ui_level]; engine_process_room_change(); }
            g_mask = plat_buttons(); g_prev = 0;
        }
        if (g_open_scores) {
            g_open_scores = 0;
            ui_highscores(0);
            g_mask = plat_buttons(); g_prev = 0;
        }
        t0 = plat_now_ms();
        engine_step();
#ifdef GB_TEST
        test_hooks();
        if (getenv("GB_ROOM") && getenv("GB_ROOM_AT") && W.tick == (unsigned)atoi(getenv("GB_ROOM_AT"))) W.goto_room = atoi(getenv("GB_ROOM"));    /* test hook: jump to a room */
        if (getenv("GB_SCORE_AT") && W.tick == (unsigned)atoi(getenv("GB_SCORE_AT"))) ui_highscores(1234);
#endif
        engine_process_room_change();
        if (g_unlock_banner > 0) g_unlock_banner--;
        if (W.room != last_room) {
            last_room = W.room;
            g_mask = plat_buttons(); g_prev = 0;                  /* a button held across a change of screen does not act on the new one */
            fprintf(stderr, "[room %d %s at tick %u]\n", W.room, g->room[W.room].name, W.tick);
            plat_perf_area(g->room[W.room].name);
        }
        if (W.end_game) break;
        b = plat_buttons();
        if (plat_quit_combo(b)) break;
        t1 = plat_now_ms();
        if (!plat_behind() || ++skipped > 2) {
            skipped = 0;
            r_draw_world();
            if (g_menu_room) {
                const char* hint = g_unlock_banner > 0 ? "Level select unlocked: press SELECT" : "SELECT: port menu and handheld controls";
                if (on_title()) draw_scores_button();
                draw_marker();                              /* the game's own help button lists the PC keys */
                ui_text((SCR_W - ui_text_w(hint, 1)) / 2 + 1, SCR_H - 19, hint, 1, 0x0000);
                ui_text((SCR_W - ui_text_w(hint, 1)) / 2, SCR_H - 20, hint, 1, 0xFFFF);
            }
            plat_perf_work(t1 - t0, plat_now_ms() - t1);
            plat_present();
        } else { plat_perf_work(t1 - t0, -1); plat_skip_frame(); }
    }
    snd_stop_all();
    plat_quit(0);
}
