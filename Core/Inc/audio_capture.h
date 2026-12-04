#ifndef AUDIO_CAPTURE_H
#define AUDIO_CAPTURE_H

#include <stdint.h>

#define AUDIO_SAMPLE_RATE_HZ  16000U  /* nominal. Real rate set in CubeMX: 16071 Hz */
#define AUDIO_BLOCK_SAMPLES   320U    /* 20 ms at 16 kHz */

/* High pass filter on the microphone signal. It removes the DC offset and
   the slow pressure waves from breath and moving air.
   Corner frequency is about 2560 Hz / 2^AUDIO_HPF_SHIFT: 5 gives 80 Hz.
   0 switches the filter off (raw microphone data). */
#ifndef AUDIO_HPF_SHIFT
#define AUDIO_HPF_SHIFT       5
#endif

/* Called from the DMA interrupt every 20 ms with AUDIO_BLOCK_SAMPLES new
   mono samples. Samples are signed 32 bit with 24 bit resolution: the value
   sits in the upper bits, the low 8 bits are zero. Keep the callback short. */
typedef void (*audio_block_cb_t)(const int32_t *samples, uint32_t count);

/* What the SAI received since the last audio_capture_stats_reset(). */
typedef struct
{
  uint32_t frames;          /* I2S frames (one left word and one right word) */
  uint32_t slot0_nonzero;   /* frames where the first word was not zero */
  uint32_t slot1_nonzero;   /* frames where the second word was not zero */
} audio_stats_t;

/* Starts SAI1 with DMA. It then runs forever. Returns 0 on success. */
int audio_capture_start(audio_block_cb_t on_block);

uint32_t audio_capture_block_count(void);
uint32_t audio_capture_error_count(void);

void audio_capture_stats_reset(void);
void audio_capture_stats_get(audio_stats_t *out);

#endif /* AUDIO_CAPTURE_H */
