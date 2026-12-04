#ifndef KWS_FEATURES_H
#define KWS_FEATURES_H

#include <stdint.h>

/* MFCC features for the keyword model. Same math as the Python code that
   trained it (notebooks 01 and 03):

     1 s of audio at 16 kHz
       -> remove the mean, bring the loudness (RMS) to KWS_TARGET_RMS
       -> 49 frames of 40 ms, a new frame every 20 ms
       -> Hamming window, FFT with 1024 points, power spectrum
       -> 40 mel filters from 20 Hz to 4 kHz, log
       -> DCT, keep the first 10 coefficients

   The result is a 49 x 10 table of float values. */

#define KWS_FEAT_SAMPLES  16000U   /* input: 1 s at 16 kHz           */
#define KWS_FEAT_FRAMES   49U      /* output rows: one per frame     */
#define KWS_FEAT_COEFFS   10U      /* output columns: MFCC 0 to 9    */

/* Loudness the model was trained with: TARGET_RMS in notebook 03.
   1.0 is full scale. A recording quieter than KWS_MIN_RMS is not scaled. */
#define KWS_TARGET_RMS    0.059f
#define KWS_MIN_RMS       1.0e-4f

/* audio: KWS_FEAT_SAMPLES samples.
   mfcc:  KWS_FEAT_FRAMES * KWS_FEAT_COEFFS values, frame after frame.
   Takes about 0.1 s on the board. Call it from the main loop only. */
void kws_features(const int16_t *audio, float *mfcc);

#endif /* KWS_FEATURES_H */
