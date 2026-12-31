#ifndef CLASSIC68K_CLASSIC_SOUND_H
#define CLASSIC68K_CLASSIC_SOUND_H

#include <stdint.h>

/* classic_sound.h - Sound Manager for classic Mac 68k runtime.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Sound Manager traps using host audio (AudioToolbox).
 * Channel table is fixed-size; channels are referenced by index
 * (returned as a synthetic pointer to the caller).
 *
 * Sound commands (from Inside Macintosh V):
 *   nullCmd=0, quietCmd=1, flushCmd=2, reInitCmd=3, waitCmd=4,
 *   pauseCmd=5, resumeCmd=6, callBackCmd=8, abortCmd=9,
 *   noteCmd=10, freqCmd=11, ampCmd=12, timbreCmd=13,
 *   playCmd=14, quietCmd=15, freqDurationCmd=16, noteDurationCmd=17,
 *   volumeCmd=18, getVolumeCmd=19, bufferCmd=20
 */

#define CLASSIC_SOUND_MAX_CHANNELS 16

/* Sound Manager version (3.0). */
#define CLASSIC_SOUND_VERSION 0x0300u

/* Sound command codes. */
enum {
    kNullCmd       = 0,
    kQuietCmd      = 1,
    kFlushCmd      = 2,
    kReInitCmd     = 3,
    kWaitCmd       = 4,
    kPauseCmd      = 5,
    kResumeCmd     = 6,
    kCallBackCmd   = 8,
    kAbortCmd      = 9,
    kNoteCmd       = 10,
    kFreqCmd       = 11,
    kAmpCmd        = 12,
    kTimbreCmd     = 13,
    kPlayCmd       = 14,
    kFreqDurationCmd = 16,
    kNoteDurationCmd = 17,
    kVolumeCmd     = 18,
    kGetVolumeCmd  = 19,
    kBufferCmd     = 20,
};

/* Sound channel record (simplified, indexed by table slot). */
struct classic_sound_channel {
    int    in_use;         /* 1 if this slot is active */
    uint16_t synth;        /* synthesizer type */
    uint32_t init;         /* init value */
    int16_t  volume;       /* current volume (0-255) */
    uint16_t last_cmd;     /* last command received */
    int16_t  last_param1;  /* last command param1 */
    int16_t  last_param2;  /* last command param2 */
};

/* Allocate a new sound channel.  Returns channel index (0-based) or -1. */
int classic_sound_new_channel(uint16_t synth, uint32_t init);

/* Dispose a sound channel by index. */
void classic_sound_dispose_channel(int channel);

/* Queue a sound command on a channel.  Returns noErr (0) or paramErr (-50). */
int classic_sound_do_command(int channel, uint16_t cmd,
                             int16_t param1, int16_t param2);

/* Execute a sound command immediately on a channel.  Returns noErr (0). */
int classic_sound_do_immediate(int channel, uint16_t cmd,
                               int16_t param1, int16_t param2);

/* Play a sound resource (stub: accept and return noErr). */
int classic_sound_play(uint32_t snd_handle, int async);

/* Sound Manager version. */
uint16_t classic_sound_version(void);

/* Play a simple beep at a given frequency for a duration (host audio). */
int classic_sound_beep(uint16_t frequency, uint16_t duration_ms);

#endif /* CLASSIC68K_CLASSIC_SOUND_H */
