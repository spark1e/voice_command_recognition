#include "audio_capture.h"
#include "sai.h"

/* The SAI receives both I2S slots of every frame: word 0 while WS is low
   (left), word 1 while WS is high (right). One microphone uses only one of
   them. The other one reads as zero because of the pull-down on SD.
   Adding the two words gives the microphone signal, whichever slot it uses.
   The sum then goes through a high pass filter (see AUDIO_HPF_SHIFT).

   The DMA buffer has two halves of AUDIO_BLOCK_SAMPLES frames each. While
   the callback reads one half, the DMA writes the other one. */
#define WORDS_PER_FRAME  2U
#define HALF_WORDS       (WORDS_PER_FRAME * AUDIO_BLOCK_SAMPLES)

static int32_t dma_buf[2U * HALF_WORDS];
static int32_t mono_buf[AUDIO_BLOCK_SAMPLES];

static audio_block_cb_t  block_cb;
static volatile uint32_t block_count;
static volatile uint32_t error_count;
static volatile uint32_t stat_frames;
static volatile uint32_t stat_slot0;
static volatile uint32_t stat_slot1;

#if AUDIO_HPF_SHIFT > 0
/* High pass filter state. Used only in the DMA interrupt. */
static int64_t hpf_y;
static int32_t hpf_prev_x;
#endif

int audio_capture_start(audio_block_cb_t on_block)
{
  block_cb = on_block;

  /* Receive both slots. CubeMX is set to Mono, which keeps only slot 0. */
  SAI1_Block_A->CR1 &= ~SAI_xCR1_MONO;

  /* The DMA channel is circular (set in CubeMX), so one call is enough. */
  if (HAL_SAI_Receive_DMA(&hsai_BlockA1, (uint8_t *)dma_buf,
                          (uint16_t)(2U * HALF_WORDS)) != HAL_OK)
  {
    error_count++;
    return -1;
  }
  return 0;
}

uint32_t audio_capture_block_count(void)
{
  return block_count;
}

uint32_t audio_capture_error_count(void)
{
  return error_count;
}

void audio_capture_stats_reset(void)
{
  stat_frames = 0U;
  stat_slot0  = 0U;
  stat_slot1  = 0U;
}

void audio_capture_stats_get(audio_stats_t *out)
{
  out->frames        = stat_frames;
  out->slot0_nonzero = stat_slot0;
  out->slot1_nonzero = stat_slot1;
}

/* Runs in the DMA interrupt: one half of the DMA buffer is ready. */
static void deliver(const int32_t *frames)
{
  uint32_t nonzero0 = 0U;
  uint32_t nonzero1 = 0U;

  for (uint32_t i = 0U; i < AUDIO_BLOCK_SAMPLES; i++)
  {
    int32_t slot0 = frames[WORDS_PER_FRAME * i];
    int32_t slot1 = frames[WORDS_PER_FRAME * i + 1U];

    int32_t x     = (int32_t)((uint32_t)slot0 + (uint32_t)slot1);

    if (slot0 != 0) { nonzero0++; }
    if (slot1 != 0) { nonzero1++; }

#if AUDIO_HPF_SHIFT > 0
    /* y[n] = x[n] - x[n-1] + (1 - 2^-AUDIO_HPF_SHIFT) * y[n-1] */
    hpf_y     += ((int64_t)x - (int64_t)hpf_prev_x) - (hpf_y >> AUDIO_HPF_SHIFT);
    hpf_prev_x = x;

    int64_t y = hpf_y;
    if (y > INT32_MAX) { y = INT32_MAX; }
    if (y < INT32_MIN) { y = INT32_MIN; }
    mono_buf[i] = (int32_t)((uint32_t)(int32_t)y & 0xFFFFFF00U);   /* 24 bit result */
#else
    mono_buf[i] = x;
#endif
  }

  stat_frames += AUDIO_BLOCK_SAMPLES;
  stat_slot0  += nonzero0;
  stat_slot1  += nonzero1;
  block_count++;

  if (block_cb != 0)
  {
    block_cb(mono_buf, AUDIO_BLOCK_SAMPLES);
  }
}

/* HAL callbacks. They run in the DMA interrupt. */

void HAL_SAI_RxHalfCpltCallback(SAI_HandleTypeDef *hsai)
{
  if (hsai->Instance == SAI1_Block_A)
  {
    deliver(&dma_buf[0]);
  }
}

void HAL_SAI_RxCpltCallback(SAI_HandleTypeDef *hsai)
{
  if (hsai->Instance == SAI1_Block_A)
  {
    deliver(&dma_buf[HALF_WORDS]);
  }
}

void HAL_SAI_ErrorCallback(SAI_HandleTypeDef *hsai)
{
  if (hsai->Instance == SAI1_Block_A)
  {
    error_count++;
  }
}
