/* Sound: WAV effects decoded on first use into 48 kHz stereo, one voice each (playing one again restarts it, as in Game Maker 5);
 * the MIDI music is played by TinySoundFont with a General MIDI SoundFont, one tune at a time. */
#include "render.h"
#include "plat.h"
#define TSF_IMPLEMENTATION
#define TSF_NO_STDIO
#include "../third_party/tsf.h"
#define TML_IMPLEMENTATION
#define TML_NO_STDIO
#include "../third_party/tml.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MUSIC_RATE 32000
#define MUSIC_VOICES 48

typedef struct { short* pcm; int frames; int slot; double end_ms; int looping, tried; } Fx;
static Fx* fx; static int nfx;
static int slot_owner[PLAT_NSND]; static unsigned slot_used[PLAT_NSND]; static unsigned tick;
static double vol_fx = 1.0, vol_music = 0.7;

static tsf* synth;
static tml_message* song;                    /* the parsed tune */
static const tml_message* cursor;            /* next event, read by the audio thread */
static unsigned long long at_frame;          /* rendered so far */
static int music_idx = -1, music_loop;
static double music_end_ms;                  /* when the tune is over (without an audio device too) */

static unsigned rd16(const uint8_t* p) { return p[0] | p[1] << 8; }
static unsigned rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }
/* WAV (PCM 8/16 bit, mono/stereo) -> 48 kHz stereo S16 */
static int decode_wav(const uint8_t* d, long n, short** out, int* frames) {
    long pos = 12;
    int ch = 0, bits = 0, rate = 0, fmt = 0;
    const uint8_t* data = NULL; long dn = 0;
    if (n < 44 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) return 0;
    while (pos + 8 <= n) {
        long cn = rd32(d + pos + 4);
        if (!memcmp(d + pos, "fmt ", 4) && pos + 8 + 16 <= n) { fmt = rd16(d + pos + 8); ch = rd16(d + pos + 10); rate = rd32(d + pos + 12); bits = rd16(d + pos + 22); }
        else if (!memcmp(d + pos, "data", 4)) { data = d + pos + 8; dn = cn; if (data + dn > d + n) dn = d + n - data; break; }
        pos += 8 + cn + (cn & 1);
    }
    if (!data || (fmt != 1 && fmt != 0xFFFE) || ch < 1 || ch > 2 || (bits != 8 && bits != 16) || rate <= 0) return 0;
    {
        int inframes = (int)(dn / (ch * bits / 8)), of = (int)((double)inframes * 48000.0 / rate), i;
        short* o;
        if (of < 1) of = 1;
        o = malloc((size_t)of * 2 * sizeof(short));
        for (i = 0; i < of; i++) {
            double sp = (double)i * rate / 48000.0; int i0 = (int)sp, i1 = i0 + 1; double f = sp - i0; int c;
            if (i1 >= inframes) i1 = inframes - 1;
            if (i0 >= inframes) i0 = inframes - 1;
            for (c = 0; c < 2; c++) {
                int cc = ch == 1 ? 0 : c;
                double a, b;
                if (bits == 16) { a = (short)rd16(data + ((size_t)i0 * ch + cc) * 2); b = (short)rd16(data + ((size_t)i1 * ch + cc) * 2); }
                else { a = ((int)data[(size_t)i0 * ch + cc] - 128) * 256; b = ((int)data[(size_t)i1 * ch + cc] - 128) * 256; }
                o[i * 2 + c] = (short)(a + (b - a) * f);
            }
        }
        *out = o; *frames = of;
    }
    return 1;
}
static int ensure_pcm(int idx) {
    Fx* f = &fx[idx]; GSound* s = &W.g->sound[idx];
    if (f->pcm) return 1;
    if (f->tried) return 0;
    f->tried = 1;
    if (!s->z) return 0;
    {
        long n = 0; uint8_t* d = gm_inflate(s->z, s->zn, &n); int ok;
        if (!d) return 0;
        ok = decode_wav(d, n, &f->pcm, &f->frames);
        free(d);
        return ok;
    }
}
static int get_slot(int idx) {
    Fx* f = &fx[idx];
    int k, best = 0;
    if (f->slot >= 0 && slot_owner[f->slot] == idx) { slot_used[f->slot] = ++tick; return f->slot; }
    for (k = 0; k < PLAT_NSND; k++) { if (slot_owner[k] < 0) { best = k; break; } if (slot_used[k] < slot_used[best]) best = k; }
    if (slot_owner[best] >= 0) fx[slot_owner[best]].slot = -1;
    slot_owner[best] = idx; f->slot = best; slot_used[best] = ++tick;
    plat_snd_set(best, f->pcm, f->frames);
    return best;
}

/* ------------------------------------------------------------------ music */
static void midi_event(const tml_message* m) {
    switch (m->type) {
    case TML_PROGRAM_CHANGE: tsf_channel_set_presetnumber(synth, m->channel, m->program, m->channel == 9); break;
    case TML_NOTE_ON: tsf_channel_note_on(synth, m->channel, m->key, m->velocity / 127.0f); break;
    case TML_NOTE_OFF: tsf_channel_note_off(synth, m->channel, m->key); break;
    case TML_PITCH_BEND: tsf_channel_set_pitchwheel(synth, m->channel, m->pitch_bend); break;
    case TML_CONTROL_CHANGE: tsf_channel_midi_control(synth, m->channel, m->control, m->control_value); break;
    default: break;
    }
}
static void synth_reset(void) {
    int c;
    tsf_reset(synth);
    for (c = 0; c < 16; c++) { tsf_channel_set_presetnumber(synth, c, 0, c == 9); tsf_channel_midi_control(synth, c, 7, 100); }
}
/* runs on the audio thread */
static int music_fill(void* ud, short* dst, int frames) {
    int done = 0;
    (void)ud;
    while (done < frames) {
        int n = frames - done;
        unsigned msec = (unsigned)(at_frame * 1000 / MUSIC_RATE);
        while (cursor && cursor->time <= msec) { midi_event(cursor); cursor = cursor->next; }
        if (!cursor) {
            if (music_loop && song) { synth_reset(); cursor = song; at_frame = 0; continue; }
            break;                                     /* the tune is over */
        }
        if (n > 256) n = 256;
        tsf_render_short(synth, dst + done * 2, n, 0);
        done += n; at_frame += n;
    }
    return done;
}
static void music_stop(void) {
    if (music_idx >= 0) plat_stream_stop();
    if (song) { tml_free(song); song = NULL; cursor = NULL; }
    music_idx = -1; music_end_ms = 0;
}
static void music_start(int idx, int loop) {
    GSound* s = &W.g->sound[idx];
    unsigned length = 0;
    long n = 0;
    uint8_t* d;
    music_stop();
    if (!s->z || !(d = gm_inflate(s->z, s->zn, &n))) return;
    song = tml_load_memory(d, (int)n);
    free(d);
    if (!song) return;
    tml_get_info(song, NULL, NULL, NULL, NULL, &length);
    music_idx = idx; music_loop = loop;
    music_end_ms = loop ? 1e18 : plat_now_ms() + length + 500;
    if (synth) {
        synth_reset(); cursor = song; at_frame = 0;
        plat_stream_start(music_fill, NULL, MUSIC_RATE, (float)vol_music);
    }
}

/* ------------------------------------------------------------------ interface */
void snd_init(void) {
    int k;
    FILE* f;
    nfx = W.g->nsound; fx = calloc((size_t)(nfx ? nfx : 1), sizeof(Fx));
    for (k = 0; k < nfx; k++) fx[k].slot = -1;
    for (k = 0; k < PLAT_NSND; k++) slot_owner[k] = -1;
    f = fopen("soundfont.sf2", "rb");
    if (f) {
        long n;
        void* b = NULL;
        fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
        if (n > 0 && (b = malloc((size_t)n)) && fread(b, 1, (size_t)n, f) == (size_t)n) synth = tsf_load_memory(b, (int)n);
        free(b); fclose(f);
    }
    if (synth) {
        tsf_set_output(synth, TSF_STEREO_INTERLEAVED, MUSIC_RATE, -9.0f);
        tsf_set_max_voices(synth, MUSIC_VOICES);          /* so that the audio thread never allocates for a voice */
        synth_reset();
    } else fprintf(stderr, "gormless: soundfont.sf2 not found or unreadable: no music\n");
}
void snd_play(int idx, int loop) {
    GSound* s;
    if (idx < 0 || idx >= nfx || !W.g->sound[idx].name) return;
    s = &W.g->sound[idx];
#ifdef GB_TEST
    if (getenv("GB_SNDLOG")) fprintf(stderr, "[snd %u: play %s loop=%d]\n", W.tick, s->name, loop);
#endif
    if (s->ext && !strncasecmp(s->ext, ".mid", 4)) { music_start(idx, loop); return; }
    if (!ensure_pcm(idx)) return;
    plat_snd_play(get_slot(idx), (float)vol_fx);
    fx[idx].looping = loop;
    fx[idx].end_ms = loop ? 1e18 : plat_now_ms() + fx[idx].frames * 1000.0 / 48000.0;
}
void snd_stop(int idx) {
    if (idx < 0 || idx >= nfx) return;
    if (idx == music_idx) { music_stop(); return; }
    fx[idx].end_ms = 0; fx[idx].looping = 0;
    if (fx[idx].slot >= 0 && slot_owner[fx[idx].slot] == idx) plat_snd_set(fx[idx].slot, fx[idx].pcm, fx[idx].frames);
}
int snd_is_playing(int idx) {
    if (idx < 0 || idx >= nfx) return 0;
    if (idx == music_idx) return music_end_ms > plat_now_ms();
    return fx[idx].end_ms > plat_now_ms();
}
void snd_stop_all(void) {
    int k;
    music_stop();
    plat_snd_stop_all();
    for (k = 0; k < nfx; k++) { fx[k].end_ms = 0; fx[k].looping = 0; }
}
void snd_set_volume(int music, int effects) {
    vol_music = music / 100.0; vol_fx = effects / 100.0;
    if (music_idx >= 0) plat_stream_gain((float)vol_music);
}
