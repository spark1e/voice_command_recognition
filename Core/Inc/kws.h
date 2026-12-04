#ifndef KWS_H
#define KWS_H

#include <stdint.h>

/* Keyword spotting: which word is in a 1 s recording?
   The neural network is the one CubeMX generated with X-CUBE-AI (name
   "network", from ds_cnn_s_int8.tflite). The word list and the numbers
   from training are in kws_params.h, written by notebook 02. */

#define KWS_SAMPLES  16000U   /* one recording: 1 s at 16 kHz */
#define KWS_CLASSES  12U      /* silence, unknown and 10 words */

typedef struct
{
  uint32_t best;                  /* index of the most likely class          */
  uint16_t tenths[KWS_CLASSES];   /* probability of every class, 1 = 0.1 %   */
  uint32_t features_ms;           /* time spent on the MFCC features         */
  uint32_t model_ms;              /* time spent in the neural network        */
} kws_result_t;

/* Starts the neural network. Call it once, after the HAL is set up.
   Returns 0 on success.
     -1: X-CUBE-AI could not create the network
     -2: the network has no input or output buffer
     -3: the network does not match kws_params.h (other model?) */
int kws_init(void);

/* Classifies KWS_SAMPLES samples. Returns 0 on success.
   Takes about 0.2 s. Call it from the main loop, not from an interrupt. */
int kws_classify(const int16_t *audio, kws_result_t *result);

/* Name of a class, for example "yes". */
const char *kws_label(uint32_t index);

#endif /* KWS_H */
