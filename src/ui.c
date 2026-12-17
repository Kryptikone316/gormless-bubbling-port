/* The port's own screens (settings file, error screen, yes/no question, high scores, SELECT menu, controls page), drawn in the
 * 640x360 frame with the baked Liberation Mono faces, so they work before any game data is read. */
#include "ui.h"
#include "render.h"
#include "plat.h"
#include "font.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Config CFG = { 0, 90, 100 };
void (*ui_apply)(void);
int ui_level_select = 0, ui_level = 1;      /* hidden until the button sequence on the title screen (main.c) */

/* ------------------------------------------------------------------ settings file */
static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
void config_load(const char* path) {
    FILE* f = fopen(path, "r");
    char line[256];
    CFG.stretched = 0; CFG.music = 90; CFG.effects = 100;
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char name[64], value[64], *p;
        if ((p = strchr(line, '#')) != NULL) *p = 0;
        for (p = line; *p; p++) *p = (char)(*p == '=' ? ' ' : tolower((unsigned char)*p));
        if (sscanf(line, "%63s %63s", name, value) != 2) continue;
        if (!strcmp(name, "screen")) CFG.stretched = !strcmp(value, "stretched");
        else if (!strcmp(name, "music")) CFG.music = clamp(atoi(value), 0, 100);
        else if (!strcmp(name, "sound")) CFG.effects = clamp(atoi(value), 0, 100);
    }
    fclose(f);
}
void config_save(const char* path) {
    FILE* f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "# Gormless Bubbling: settings. The SELECT menu changes these (and rewrites this file).\n"
               "# Delete the file to get the normal settings back.\n\n"
               "# original (4:3, as the game was drawn) or stretched (fills the wide screen)\nscreen = %s\n\n"
               "# volume of the music and of the sound effects, 0 to 100\nmusic = %d\nsound = %d\n",
            CFG.stretched ? "stretched" : "original", CFG.music, CFG.effects);
    fclose(f);
}

/* ------------------------------------------------------------------ text */
static const Face* face_of(int scale) { return scale == 2 ? &face22 : &face16; }
static const Glyph* glyph_of(const Face* f, unsigned ch) { return &f->g[ch >= 32 && ch < 127 ? ch - 32 : '?' - 32]; }
static uint16_t mix(uint16_t a, uint16_t b, int t) {                 /* t: 0 = all a, 128 = all b */
    int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31, br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)((ar + (br - ar) * t / 128) << 11 | (ag + (bg - ag) * t / 128) << 5 | (ab + (bb - ab) * t / 128));
}
int ui_text_w(const char* s, int scale) {
    const Face* f = face_of(scale);
    int w = 0;
    for (; *s; s++) w += glyph_of(f, (unsigned char)*s)->adv;
    return w;
}
void ui_text(int x, int y, const char* s, int scale, uint16_t color) {
    const Face* f = face_of(scale);
    uint16_t* fb = plat_fb();
    for (; *s; s++) {
        const Glyph* g = glyph_of(f, (unsigned char)*s);
        const unsigned char* cv = f->cov + g->off;
        int px, py;
        for (py = 0; py < g->h; py++) for (px = 0; px < g->w; px++) {
            int c = cv[py * g->w + px], X = x + g->bx + px, Y = y + g->top + py;
            if (!c || X < 0 || Y < 0 || X >= SCR_W || Y >= SCR_H) continue;
            fb[Y * SCR_W + X] = c >= 250 ? color : mix(fb[Y * SCR_W + X], color, (c * 128 + 127) / 255);
        }
        x += g->adv;
    }
}
static void box(int x0, int y0, int w, int h, uint16_t fill, uint16_t border) {
    uint16_t* fb = plat_fb();
    int x, y;
    for (y = y0; y < y0 + h; y++) for (x = x0; x < x0 + w; x++)
        if (x >= 0 && y >= 0 && x < SCR_W && y < SCR_H) fb[y * SCR_W + x] = (x < x0 + 2 || x >= x0 + w - 2 || y < y0 + 2 || y >= y0 + h - 2) ? border : fill;
}
static void centered(int y, const char* s, int scale, uint16_t c) { ui_text((SCR_W - ui_text_w(s, scale)) / 2, y, s, scale, c); }

void ui_fatal(const char* msg) {
    unsigned armed = 0;
    int i, lines = 1, y;
    const char* p;
    fprintf(stderr, "gormless: %s\n", msg);
    for (p = msg; *p; p++) lines += *p == '\n';
    for (i = 0; i < 50 * 120; i++) {
        unsigned b = plat_buttons();
        uint16_t* fb = plat_fb();
        if (!b) armed = 1; else if (armed) break;
        { int k; for (k = 0; k < SCR_W * SCR_H; k++) fb[k] = 0x0008; }
        y = (SCR_H - (lines + 2) * 22) / 2;
        for (p = msg; *p; y += 22) { int n = (int)strcspn(p, "\n"); char buf[200]; snprintf(buf, sizeof buf, "%.*s", n > 190 ? 190 : n, p); centered(y, buf, 1, 0xffff); p += n; if (*p == '\n') p++; }
        centered(y + 10, "Press any button to exit", 1, 0xffe0);
        plat_present();
    }
}

static void clear_screen(void) { uint16_t* fb = plat_fb(); int k; for (k = 0; k < SCR_W * SCR_H; k++) fb[k] = 0x0008; }
/* waits until nothing is held, so that the press that opened or closed a screen is not seen twice */
static void let_go(void) { int w; for (w = 0; w < 75 && plat_buttons(); w++) plat_present(); }

/* ------------------------------------------------------------------ yes / no */
int ui_question(const char* msg) {
    static uint16_t* snap;
    uint16_t* fb;
    int i, res = -1, w = ui_text_w(msg, 2) + 40;
    unsigned armed = 0;
    r_draw_world();
    fb = plat_fb();
    snap = realloc(snap, sizeof(uint16_t) * SCR_W * SCR_H);
    memcpy(snap, fb, sizeof(uint16_t) * SCR_W * SCR_H);
    if (w < 300) w = 300;
    for (i = 0; i < 25 * 600 && res < 0; i++) {
        unsigned b = plat_buttons();
        if (plat_quit_combo(b)) plat_quit(0);
        if (!b) armed = 1;
        else if (armed) { if (b & B_A) res = 1; else if (b & (B_B | B_START)) res = 0; }
        fb = plat_fb();
        memcpy(fb, snap, sizeof(uint16_t) * SCR_W * SCR_H);
        box((SCR_W - w) / 2, 130, w, 90, 0x0008, 0xC618);
        centered(146, msg, 2, 0xffff);
        centered(186, "A  Yes          B  No", 1, 0x87f0);
        plat_present();
    }
    let_go();
    return res == 1;
}

/* ------------------------------------------------------------------ high scores */
#define NSCORES 10
#define NAMELEN 8
typedef struct { int score; char name[NAMELEN + 1]; } Score;
static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .-";
static void scores_path(char* out, size_t n) { snprintf(out, n, "%s/highscores.txt", W.save_dir); }
static void scores_load(Score* t) {
    char path[600], line[64];
    FILE* f;
    int k = 0;
    memset(t, 0, sizeof(Score) * NSCORES);
    scores_path(path, sizeof path);
    f = fopen(path, "r");
    if (!f) return;
    while (k < NSCORES && fgets(line, sizeof line, f)) {
        char* sp = strchr(line, ' ');
        line[strcspn(line, "\r\n")] = 0;
        t[k].score = atoi(line);
        if (sp) snprintf(t[k].name, sizeof t[k].name, "%.*s", NAMELEN, sp + 1);
        if (t[k].score > 0) k++;
    }
    fclose(f);
}
static void scores_save(const Score* t) {
    char path[600];
    FILE* f;
    int k;
    scores_path(path, sizeof path);
    f = fopen(path, "w");
    if (!f) return;
    for (k = 0; k < NSCORES && t[k].score > 0; k++) fprintf(f, "%d %s\n", t[k].score, t[k].name);
    fclose(f);
}
void ui_highscores(int score) {
    Score t[NSCORES];
    int pick[NAMELEN] = {0}, pos = 0, at = -1, i, k, done = 0, erase = 0;
    unsigned prev;
    scores_load(t);
    if (score > 0) for (k = 0; k < NSCORES; k++) if (score > t[k].score) {
        memmove(t + k + 1, t + k, sizeof(Score) * (size_t)(NSCORES - 1 - k));
        t[k].score = score; t[k].name[0] = 0; at = k;
        break;
    }
    for (i = 1; i < NAMELEN; i++) pick[i] = (int)strlen(letters) - 3;          /* blanks after the first letter */
    let_go();
    prev = plat_buttons();
    for (i = 0; i < 25 * 600 && !done; i++) {
        unsigned b = plat_buttons(), dn = b & ~prev;
        int n = (int)strlen(letters);
        prev = b;
        if (plat_quit_combo(b)) plat_quit(0);
        if (at >= 0) {
            if (dn & B_UP) pick[pos] = (pick[pos] + 1) % n;
            if (dn & B_DOWN) pick[pos] = (pick[pos] + n - 1) % n;
            if (dn & B_LEFT && pos > 0) pos--;
            if (dn & (B_RIGHT | B_A) && pos < NAMELEN - 1) pos++;
            else if (dn & (B_A | B_START)) {
                for (k = 0; k < NAMELEN; k++) t[at].name[k] = letters[pick[k]];
                for (k = NAMELEN; k > 0 && t[at].name[k - 1] == ' '; k--) t[at].name[k - 1] = 0;
                scores_save(t); at = -1;
                continue;
            }
            if (dn & B_START) {                                              /* done with a shorter name */
                for (k = 0; k < NAMELEN; k++) t[at].name[k] = letters[pick[k]];
                for (k = NAMELEN; k > 0 && t[at].name[k - 1] == ' '; k--) t[at].name[k - 1] = 0;
                scores_save(t); at = -1;
                continue;
            }
        } else if (erase) {                                                  /* asked: only A erases */
            if (dn & B_A) { memset(t, 0, sizeof t); scores_save(t); erase = 0; }
            else if (dn & (B_B | B_START | B_SELECT)) erase = 0;
        } else if (dn & B_SELECT) erase = 1;                                 /* not a button of the game, so not pressed by accident */
        else if (dn & (B_A | B_B | B_START)) done = 1;
        clear_screen();
        centered(16, "High scores", 2, 0xffe0);
        for (k = 0; k < NSCORES; k++) {
            char num[24];
            int y = 54 + k * 24;
            uint16_t c = k == at ? 0xffff : 0xAD55;
            snprintf(num, sizeof num, "%2d.", k + 1);
            ui_text(170, y, num, 1, c);
            if (k == at) {
                int j, x = 214;
                for (j = 0; j < NAMELEN; j++) {
                    char one[2] = { letters[pick[j]], 0 };
                    if (j == pos) box(x - 1, y - 1, 14, 20, 0x3186, 0x3186);
                    ui_text(x + 1, y, one[0] == ' ' ? "_" : one, 1, 0xffff);
                    x += 14;
                }
            } else ui_text(214, y, t[k].score > 0 ? t[k].name : "---", 1, c);
            if (t[k].score > 0 || k == at) snprintf(num, sizeof num, "%d", t[k].score); else num[0] = 0;
            ui_text(470 - ui_text_w(num, 1), y, num, 1, c);
        }
        if (erase) {
            box(150, 130, 340, 90, 0x0008, 0xC618);
            centered(146, "Erase all high scores?", 2, 0xffff);
            centered(186, "A  Yes          B  No", 1, 0x87f0);
        } else centered(SCR_H - 24, at >= 0 ? "Up/down letter   A next   START done" : "A to continue      SELECT erase scores", 1, 0xffe0);
        plat_present();
    }
    if (at >= 0) { for (k = 0; k < NAMELEN; k++) t[at].name[k] = letters[pick[k]]; scores_save(t); }
    let_go();
}

/* ------------------------------------------------------------------ controls page */
static const char* const help_lines[] = {
    "One player",
    "  D-pad left/right ..... walk",
    "  D-pad up or A ........ jump",
    "  B, X, Y or R1 ........ blow a bubble",
    "  (where the game says Space: A or B)",
    "Two players, sharing the pad",
    "  Player 1: D-pad walk and jump, L1 bubble",
    "  Player 2: Y left, A right, X jump, R1 bubble",
    "START ......... back to the main menu",
    "SELECT ........ this menu",
    "SELECT + START (hold) ... leave at once",
    "",
    "Bubble an enemy, then touch the bubble to burst it.",
    "You can jump on top of your own bubbles.",
};
static void help_page(void) {
    unsigned armed = 0;
    int i, n;
    for (i = 0; i < 25 * 600; i++) {
        unsigned b = plat_buttons();
        if (!b) armed = 1; else if (armed) return;
        clear_screen();
        centered(12, "Controls", 2, 0xffe0);
        for (n = 0; n < (int)(sizeof help_lines / sizeof *help_lines); n++) ui_text(70, 46 + n * 21, help_lines[n], 1, 0xffff);
        centered(SCR_H - 22, "Press any button", 1, 0xffe0);
        plat_present();
    }
}

/* ------------------------------------------------------------------ the SELECT menu */
enum { M_RESUME, M_SCREEN, M_MUSIC, M_SOUND, M_RETRY, M_SAVE, M_LOAD, M_LEVEL, M_HELP, M_TITLE, M_QUIT, M_COUNT };
static int have_file(const char* name) {
    char p[600];
    FILE* f;
    snprintf(p, sizeof p, "%s/%s", W.save_dir, name);
    f = fopen(p, "rb");
    if (f) fclose(f);
    return f != NULL;
}
int ui_port_menu(const char* config_path) {
    static uint16_t* snap;
    uint16_t* fb = plat_fb();
    int sel = 0, result = UI_RESUME, done = 0, dirty = 0;
    unsigned prev = plat_buttons();
    int has_start = have_file("levelstart"), has_save = have_file("manual.sav");
    int last = W.g->nroomorder - 1, i;          /* room order: the title screen, the levels, the end screen */
    ui_level = 1;
    for (i = 1; i <= last; i++) if (W.g->roomorder[i] == W.room) ui_level = i;          /* starts at the level being played */
    snap = realloc(snap, sizeof(uint16_t) * SCR_W * SCR_H);
    memcpy(snap, fb, sizeof(uint16_t) * SCR_W * SCR_H);
    while (!done) {
        unsigned b = plat_buttons(), dn = b & ~prev;
        int step = 0, k;
        static const char* const names[M_COUNT] = { "Resume", "Screen", "Music", "Sound effects", "Back to level start", "Save game", "Load game", "Level select", "Controls", "Main menu", "Leave the game" };
        if (plat_quit_combo(b)) { result = UI_QUIT; break; }
        if (dn & B_UP) do sel = (sel + M_COUNT - 1) % M_COUNT; while (sel == M_LEVEL && !ui_level_select);
        if (dn & B_DOWN) do sel = (sel + 1) % M_COUNT; while (sel == M_LEVEL && !ui_level_select);
        if (sel == M_LEVEL && (dn & (B_LEFT | B_RIGHT | B_L1 | B_R1))) {          /* d-pad: one level, L1/R1: ten */
            int by = dn & B_LEFT ? -1 : dn & B_RIGHT ? 1 : dn & B_L1 ? -10 : 10;
            if (by == -1 && ui_level == 1) ui_level = last;
            else if (by == 1 && ui_level == last) ui_level = 1;
            else ui_level = clamp(ui_level + by, 1, last);
        }
        if (dn & B_LEFT) step = -1;
        if (dn & B_RIGHT) step = 1;
        if (step || (sel == M_SCREEN && (dn & B_A))) {
            if (sel == M_SCREEN) { CFG.stretched = !CFG.stretched; dirty = 1; }
            if (sel == M_MUSIC) { CFG.music = clamp(CFG.music + step * 10, 0, 100); dirty = 1; }
            if (sel == M_SOUND) { CFG.effects = clamp(CFG.effects + step * 10, 0, 100); dirty = 1; }
            if (dirty && ui_apply) { ui_apply(); if (sel == M_SCREEN) { r_draw_world(); memcpy(snap, plat_fb(), sizeof(uint16_t) * SCR_W * SCR_H); } }
        }
        if (dn & (B_A | B_START)) {
            if (sel == M_RESUME) done = 1;
            else if (sel == M_HELP) { help_page(); let_go(); prev = plat_buttons(); continue; }
            else if (sel == M_RETRY && has_start) { result = UI_RETRY; done = 1; }
            else if (sel == M_SAVE) { result = UI_SAVE; done = 1; }
            else if (sel == M_LOAD && has_save) { result = UI_LOAD; done = 1; }
            else if (sel == M_LEVEL) { result = UI_LEVEL; done = 1; }
            else if (sel == M_TITLE) { result = UI_TITLE; done = 1; }
            else if (sel == M_QUIT) { result = UI_QUIT; done = 1; }
        }
        if (dn & (B_B | B_SELECT)) done = 1;
        prev = b;
        fb = plat_fb();
        memcpy(fb, snap, sizeof(uint16_t) * SCR_W * SCR_H);
        box(140, 8, 360, 344, 0x0008, 0xC618);
        centered(16, "Gormless Bubbling", 2, 0xffe0);
        for (k = 0; k < M_COUNT; k++) {
            int y = 52 + (k - (k > M_LEVEL && !ui_level_select)) * 24, off = (k == M_RETRY && !has_start) || (k == M_LOAD && !has_save);
            uint16_t c = off ? 0x52AA : k == sel ? 0xffff : 0xAD55;
            char val[32], buf[48];
            val[0] = 0;
            if (k == M_LEVEL && !ui_level_select) continue;
            if (k == sel) ui_text(154, y, ">", 1, 0xffe0);
            ui_text(174, y, names[k], 1, c);
            if (k == M_SCREEN) snprintf(val, sizeof val, "%s", CFG.stretched ? "stretched" : "original");
            if (k == M_MUSIC) snprintf(val, sizeof val, "%d%%", CFG.music);
            if (k == M_SOUND) snprintf(val, sizeof val, "%d%%", CFG.effects);
            if (k == M_LEVEL) { if (ui_level == last) snprintf(val, sizeof val, "end"); else snprintf(val, sizeof val, "%d", ui_level); }
            if (val[0]) { snprintf(buf, sizeof buf, "< %s >", val); ui_text(486 - ui_text_w(buf, 1), y, buf, 1, c); }
        }
        centered(SCR_H - 34, "A choose  B back  </> change", 1, 0x8410);
        plat_present();
    }
    if (dirty) config_save(config_path);
    let_go();
    memcpy(plat_fb(), snap, sizeof(uint16_t) * SCR_W * SCR_H);
    return result;
}
