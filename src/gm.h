/* Gormless Bubbling port - Game Maker 5.3A data model.
 * The game data comes from the player's own "Gormless Bubbling.exe" (a GM 5.3A runner with the game appended); gmload.c reads it.
 * Pictures stay compressed (a zlib'd BMP each) until first use: frame_pixels(). */
#ifndef GM_H
#define GM_H
#include <stdint.h>
#include <stddef.h>

/* key: the colour of the bottom left pixel is transparent. px: w*h*4 BGRA, decoded lazily. sc: the frame scaled for the display (renderer), BGRA */
typedef struct { int w, h, key; const uint8_t* z; long zn; uint8_t* px; uint8_t* sc; int scw, sch; } GFrame;

typedef struct {
    char* name;
    int w, h, bbl, bbr, bbb, bbt;                   /* bounding box: left, right, bottom, top (inclusive) */
    int transparent, precise, ox, oy;
    int nf; GFrame* f;
} GSprite;

typedef struct { char* name; int w, h, transparent; GFrame f; } GBackground;

typedef struct { char* name; int kind; char* ext; const uint8_t* z; long zn; } GSound;     /* ext ".wav" or ".mid" */

typedef struct {
    int lib, id, kind, allow_rel, question, apply_ok, exec;
    char* fname; char* fcode; int nargs; int argkind[8];
    int applies, relative, not_; char* arg[8];
    void* cc; void* acc[8];                         /* compiled code / argument expressions (engine.c fills them on first use) */
} GAction;
typedef struct { int n; GAction* a; } GActList;
typedef struct { int type, num; GActList al; } GEvent;

typedef struct {
    char* name; int sprite, solid, visible, depth, persistent, parent, mask;
    int nev; GEvent* ev;
} GObject;

typedef struct { int visible, fg, bg, x, y, tileh, tilev, hs, vs, stretch; } GRoomBg;
typedef struct { int x, y, obj; unsigned id; char* code; void* cc; } GInst;
typedef struct { int x, y, bg, tx, ty; unsigned w, h; int depth; unsigned id; } GTile;
typedef struct {
    char* name; char* caption; int w, h, speed, persistent; unsigned bgcolor; int drawbg; char* code; void* cc;
    int nbg; GRoomBg* bg; int ninst; GInst* inst; int ntile; GTile* tile;
} GRoom;

typedef struct {
    int gameid;
    int nsound; GSound* sound;
    int nsprite; GSprite* sprite;
    int nbg; GBackground* bg;
    int nobj; GObject* obj;
    int nroom; GRoom* room;
    int nroomorder; int* roomorder;
    uint8_t* mem;                                   /* the deciphered file everything above points into */
} GGame;

/* gmload.c. path: the exe, the zip it comes in, or a folder holding either. Returns NULL (and *err) on failure.
 * Slots that do not exist have name == NULL. */
GGame* gm_load_exe(const char* path, const char** err);
uint8_t* gm_inflate(const uint8_t* z, long zn, long* outn);          /* zlib stream -> malloc'ed bytes */
const uint8_t* frame_pixels(GFrame* f);                              /* BGRA, decoded on first use */
void frame_release(GFrame* f);                                       /* drops the decoded pixels */

#endif
