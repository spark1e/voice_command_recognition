/* This file is all math. The pragma compiles it with optimization even in a
   Debug build, where the rest of the project uses -O0. Without it the
   features take several times longer. */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("O2")
#endif

#include "kws_features.h"
#include "kws_tables.h"
#include <math.h>

#if (KWS_TAB_FRAMES != KWS_FEAT_FRAMES) || (KWS_TAB_COEFFS != KWS_FEAT_COEFFS)
#error "kws_tables.h does not match kws_features.h. Run tools/make_kws_tables.py again."
#endif
#if (KWS_FEAT_SAMPLES != (KWS_FRAME_LEN + (KWS_FEAT_FRAMES - 1U) * KWS_FRAME_HOP))
#error "The frames do not cover the recording exactly."
#endif

/* Work buffers of the FFT: real and imaginary part. 8 KB of RAM. */
static float fft_re[KWS_NFFT];
static float fft_im[KWS_NFFT];

/*
 * FFT with KWS_NFFT points, in place (radix 2, decimation in time).
 * Input: real values in fft_re, already in bit reversed order (KWS_BITREV).
 * fft_im does not need to be cleared before the call.
 */
static void fft(void)
{
  /* First stage: pairs of neighbours. The rotation factor is 1 and the
     input is real, so the imaginary part is zero after this stage. */
  for (uint32_t a = 0U; a < KWS_NFFT; a += 2U)
  {
    float x0 = fft_re[a];
    float x1 = fft_re[a + 1U];

    fft_re[a]      = x0 + x1;
    fft_re[a + 1U] = x0 - x1;
    fft_im[a]      = 0.0f;
    fft_im[a + 1U] = 0.0f;
  }

  /* Other stages: blocks of 4, 8, ... KWS_NFFT points. */
  for (uint32_t len = 4U; len <= KWS_NFFT; len <<= 1)
  {
    uint32_t half = len >> 1;
    uint32_t step = KWS_NFFT / len;

    for (uint32_t j = 0U; j < half; j++)
    {
      /* w = exp(-2 pi i j / len) */
      float wr =  KWS_FFT_COS[j * step];
      float wi = -KWS_FFT_SIN[j * step];

      for (uint32_t a = j; a < KWS_NFFT; a += len)
      {
        uint32_t b  = a + half;
        float    ar = fft_re[a];
        float    ai = fft_im[a];
        float    br = fft_re[b];
        float    bi = fft_im[b];
        float    xr = br * wr - bi * wi;      /* (br + i bi) * w */
        float    xi = br * wi + bi * wr;

        fft_re[a] = ar + xr;
        fft_im[a] = ai + xi;
        fft_re[b] = ar - xr;
        fft_im[b] = ai - xi;
      }
    }
  }
}

void kws_features(const int16_t *audio, float *mfcc)
{
  /* ---- 1. Loudness of the whole recording: mean and RMS, exact sums ---- */
  int32_t  sum    = 0;
  uint64_t sum_sq = 0U;

  for (uint32_t i = 0U; i < KWS_FEAT_SAMPLES; i++)
  {
    int32_t s = audio[i];

    sum    += s;
    sum_sq += (uint64_t)(uint32_t)(s * s);
  }

  /* N^2 * variance = N * sum(s^2) - (sum s)^2. All values fit in 64 bits. */
  uint64_t n2_var = (uint64_t)KWS_FEAT_SAMPLES * sum_sq
                    - (uint64_t)((int64_t)sum * (int64_t)sum);

  float mean = (float)sum / (float)KWS_FEAT_SAMPLES;                      /* int16 units */
  float rms  = sqrtf((float)n2_var) / ((float)KWS_FEAT_SAMPLES * 32768.0f);   /* 1.0 = full scale */

  /* One factor does two jobs: int16 to the range -1 .. 1, and the loudness
     to KWS_TARGET_RMS. Almost silent recordings are not made louder. */
  float gain = 1.0f / 32768.0f;
  if (rms > KWS_MIN_RMS)
  {
    gain = KWS_TARGET_RMS / (rms * 32768.0f);
  }

  /* ---- 2. One row of MFCC values per frame ---- */
  for (uint32_t frame = 0U; frame < KWS_FEAT_FRAMES; frame++)
  {
    const int16_t *x = &audio[frame * KWS_FRAME_HOP];
    float          log_mel[KWS_NMEL];

    /* Window the frame and put it into the FFT buffer in bit reversed
       order. The points after the frame are zero (zero padding). */
    for (uint32_t i = 0U; i < KWS_FRAME_LEN; i++)
    {
      float v = ((float)x[i] - mean) * gain;

      if (v > 1.0f)
      {
        v = 1.0f;
      }
      if (v < -1.0f)
      {
        v = -1.0f;
      }
      fft_re[KWS_BITREV[i]] = v * KWS_WINDOW[i];
    }
    for (uint32_t i = KWS_FRAME_LEN; i < KWS_NFFT; i++)
    {
      fft_re[KWS_BITREV[i]] = 0.0f;
    }

    fft();

    /* Power spectrum. Only the bins that the mel filters use. */
    for (uint32_t k = 0U; k <= KWS_LAST_BIN; k++)
    {
      fft_re[k] = fft_re[k] * fft_re[k] + fft_im[k] * fft_im[k];
    }

    /* Mel filters (triangles), then log. */
    const float *weight = KWS_MEL_WEIGHT;

    for (uint32_t m = 0U; m < KWS_NMEL; m++)
    {
      const float *power  = &fft_re[KWS_MEL_START[m]];
      uint32_t     count  = KWS_MEL_COUNT[m];
      float        energy = 0.0f;

      for (uint32_t i = 0U; i < count; i++)
      {
        energy += weight[i] * power[i];
      }
      weight    += count;
      log_mel[m] = logf(energy + 1.0e-6f);
    }

    /* DCT: the first KWS_FEAT_COEFFS coefficients. */
    float *out = &mfcc[frame * KWS_FEAT_COEFFS];

    for (uint32_t k = 0U; k < KWS_FEAT_COEFFS; k++)
    {
      float acc = 0.0f;

      for (uint32_t m = 0U; m < KWS_NMEL; m++)
      {
        acc += KWS_DCT[k][m] * log_mel[m];
      }
      out[k] = acc;
    }
  }
}
