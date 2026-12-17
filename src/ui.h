/* The port's own screens: settings file, error screen, the SELECT menu (the yes/no question and high scores are in render.h). */
#ifndef UI_H
#define UI_H
#include <stdint.h>
typedef struct { int stretched, music, effects; } Config;      /* volumes 0..100 */
extern Config CFG;
void config_load(const char* path);
void config_save(const char* path);
void ui_text(int x, int y, const char* s, int scale, uint16_t color);          /* scale 1 = 16 px face, 2 = 22 px */
int ui_text_w(const char* s, int scale);
void ui_fatal(const char* msg);                                                  /* waits for a button */
enum { UI_RESUME, UI_RETRY, UI_SAVE, UI_LOAD, UI_TITLE, UI_QUIT, UI_LEVEL };
/* The SELECT menu's hidden level selector, for testing. Shown once ui_level_select is set; after UI_LEVEL, ui_level is the chosen place in the
 * game's room order (1 = level 1, ...; the last one is the end screen). */
extern int ui_level_select, ui_level;
int ui_port_menu(const char* config_path);
extern void (*ui_apply)(void);                                                   /* called after a setting changed */
#endif
