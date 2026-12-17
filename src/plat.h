/* Platform interface. The game never touches SDL or the device drivers directly;
 * plat_sdl.c implements this for the SF3500 (display/gamepad/audio drivers) and for
 * a desktop SDL2 window (development, screenshots, scripted tests). */
#ifndef PLAT_H
#define PLAT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCR_W 640                   /* the frame sent to the display: 16:9 panel, the game picture sits in it */
#define SCR_H 360
#define PLAT_NSND 32

/* Button bits returned by plat_buttons() (same order as the device's pad). */
enum {
    B_LEFT = 1 << 0, B_RIGHT = 1 << 1, B_UP = 1 << 2, B_DOWN = 1 << 3,
    B_A = 1 << 4, B_B = 1 << 5, B_L1 = 1 << 6, B_R1 = 1 << 7, B_X = 1 << 8,
    B_Y = 1 << 9, B_START = 1 << 10, B_SELECT = 1 << 11, B_L2 = 1 << 12, B_R2 = 1 << 13
};

int plat_init(void);                 /* 0 = ok */
uint16_t* plat_fb(void);             /* the SCR_W x SCR_H RGB565 screen, rows are SCR_W pixels apart */
void plat_present(void);             /* sends the frame, then sleeps to hold the frame rate */
unsigned plat_buttons(void);         /* held buttons */
int plat_quit_combo(unsigned b);     /* SELECT+START held together for 500 ms, and only after the pad was seen without them since the start (a stale or glitchy pad word at launch cannot quit) */
void plat_input_debounce(int ms);     /* device: a button counts as held this many ms after it was last seen down (swallows contact flicker) */
void plat_set_drain(int on);         /* skip a picture now and then when the display queue is backed up (lag), default on */
double plat_now_ms(void);            /* monotonic, fractional milliseconds */
void plat_perf_work(double logic_ms, double draw_ms);   /* adds this tick's own work to the timing report; draw_ms < 0 = no picture */
void plat_perf_music(unsigned us);       /* processor time the music mixer used, from the audio thread */
unsigned long long plat_thread_us(void); /* processor time used by the calling thread */
void plat_perf_area(const char* name);                  /* a new area starts: the report so far is written, so no line mixes two */
unsigned plat_ticks(void);           /* milliseconds */
void plat_set_fps(int fps);
int plat_behind(void);               /* 1 when the loop is more than a frame late (skip drawing to catch up) */
void plat_skip_frame(void);          /* counts a frame without presenting it, no sleeping */
int plat_headless(void);
unsigned plat_frame(void);           /* frames presented so far */

/* Sounds are 48 kHz interleaved stereo S16; the buffer must stay valid. */
void plat_snd_set(int id, const short* pcm, int frames);
void plat_snd_play(int id, float gain);
void plat_snd_stop_all(void);

/* One music stream. fill() writes up to `frames` interleaved stereo S16 frames at `rate` Hz into dst and returns how many it
 * wrote; fewer than asked means the end of the track. It is called from the audio thread. */
typedef int (*PlatFill)(void* ud, short* dst, int frames);
int plat_stream_ok(void);                                              /* there is an audio output to play on */
int plat_stream_start(PlatFill fill, void* ud, int rate, float gain);  /* 1 = playing */
void plat_stream_gain(float gain);
int plat_stream_playing(void);
void plat_stream_stop(void);         /* after it returns, fill() is not running and will not be called again */

void plat_quit(int code) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif

#endif
