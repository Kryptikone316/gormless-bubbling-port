/* Drawing and sound interfaces used by the engine and the built-in functions. */
#ifndef RENDER_H
#define RENDER_H
#include "engine.h"
/* render.c: the game is drawn for 800x600; the port shows it in the 640x360 frame, 4:3 (480x360) or stretched */
void r_set_mode(int stretched);
void r_draw_world(void);                                             /* the whole picture of the current step, into the frame buffer */
void r_sprite(int sprite, double frame, double x, double y);         /* room coordinates, the sprite's origin at (x, y) */
void r_blank_button(int sprite, double x, double y, int w);          /* a button with no words, made from a lettered one: centre and width in room coordinates */
void r_font(int size, int color);                                    /* the font and colour of r_text (colour as in the game: 0xBBGGRR) */
void r_text(double x, double y, const char* s);                      /* room coordinates, top left */
void r_room_to_screen(double x, double y, int* sx, int* sy);
/* snd.c */
void snd_init(void);
void snd_play(int idx, int loop);
void snd_stop(int idx);
int snd_is_playing(int idx);
void snd_stop_all(void);
void snd_set_volume(int music, int effects);                         /* 0..100 */
/* ui.c: the game's own modal screens */
int ui_question(const char* msg);                                    /* yes / no */
void ui_highscores(int score);
#endif
