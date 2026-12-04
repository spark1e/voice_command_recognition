#include "recorder.h"
#include "audio_capture.h"
#include "kws.h"
#include "main.h"
#include "sai.h"
#include "usart.h"
#include "oled.h"
#include <string.h>

/* ----------------------------- Settings ----------------------------- */

/* Length of one recording in samples. 16000 = 1 second. */
#ifndef REC_SAMPLES
#define REC_SAMPLES             16000U
#endif

/* 0: send int16 samples, like a WAV file. Uses 32 KB of RAM. Normal mode.
   1: send the 32 bit samples (to check bit alignment and pick the gain).
      Uses 64 KB of RAM. */
#ifndef REC_SEND_RAW32
#define REC_SEND_RAW32          0
#endif

/* int16 mode only: digital gain is 2^REC_GAIN_SHIFT. 0 = top 16 bits.
   3 (gain x8) was picked from a "yes" spoken 15 to 20 cm from the
   microphone: peak -26.7 dBFS before the gain, about -9 dBFS after it. */
#ifndef REC_GAIN_SHIFT
#define REC_GAIN_SHIFT          3
#endif

/* Number of 20 ms blocks to skip after the button press.
   Raise it if the button click is audible in the recording. */
#ifndef REC_START_DELAY_BLOCKS
#define REC_START_DELAY_BLOCKS  0U
#endif

/* The model gives every word a probability. If the best one is below this
   value, the answer is printed as "not sure". */
#ifndef REC_SURE_PERCENT
#define REC_SURE_PERCENT        50U
#endif

#define REC_DEBOUNCE_MS         300U   /* ignore presses right after a recording */
#define REC_TIMEOUT_MS          3000U  /* no audio blocks for this long = error  */
#define UART_CHUNK_BYTES        1024U

/* Shown in every text line, so the PC log tells which firmware runs. */
#define FW_TAG                  "fw5"

/* The keyword model needs exactly 1 s of int16 samples. */
#if (REC_SEND_RAW32 == 0) && (REC_SAMPLES == KWS_SAMPLES)
#define REC_USE_KWS             1
#else
#define REC_USE_KWS             0
#endif

/* The microphone data line (SAI1_SD_A) is on PC3. */
#define SD_PIN_PORT             GPIOC
#define SD_PIN                  GPIO_PIN_3

/* ------------------------------ State ------------------------------- */

#if REC_SEND_RAW32
typedef int32_t rec_sample_t;
#else
typedef int16_t rec_sample_t;
#endif

typedef enum
{
  REC_IDLE = 0,       /* waiting for the button            */
  REC_RECORDING,      /* audio blocks are being stored     */
  REC_READY_TO_SEND   /* buffer is full, main loop sends it */
} rec_state_t;

static rec_sample_t         rec_buf[REC_SAMPLES];
static volatile rec_state_t state;
static volatile uint32_t    write_index;
static volatile uint32_t    skip_blocks;
static volatile uint32_t    start_ms;
static uint32_t             idle_since_ms;

/* Self check, collected during one recording. */
static volatile uint32_t    sd_reads;    /* direct reads of the SD pin        */
static volatile uint32_t    sd_high;     /* how many of them were high        */
static audio_stats_t        rec_stats;   /* what the SAI stored, per I2S slot */

#if REC_USE_KWS
static int                  kws_status;  /* result of kws_init(): 0 = model runs */
#endif

/* ------------------------------ UART -------------------------------- */

static void uart_send(const uint8_t *data, uint32_t len)
{
  while (len > 0U)
  {
    uint16_t n = (len > UART_CHUNK_BYTES) ? (uint16_t)UART_CHUNK_BYTES : (uint16_t)len;
    (void)HAL_UART_Transmit(&huart2, (uint8_t *)data, n, HAL_MAX_DELAY);
    data += n;
    len  -= n;
  }
}

static void uart_text(const char *text)
{
  uart_send((const uint8_t *)text, (uint32_t)strlen(text));
}

static void put_u32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)(v);
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

/* ---------------------------- Self check ----------------------------- */

static char *put_str(char *p, const char *s)
{
  while (*s != '\0')
  {
    *p++ = *s++;
  }
  return p;
}

static char *put_dec(char *p, uint32_t v)
{
  char     tmp[10];
  uint32_t n = 0U;

  do
  {
    tmp[n++] = (char)('0' + (char)(v % 10U));
    v /= 10U;
  } while (v != 0U);

  while (n > 0U)
  {
    *p++ = tmp[--n];
  }
  return p;
}

static char *put_hex(char *p, uint32_t v)
{
  static const char digits[] = "0123456789ABCDEF";

  for (int32_t shift = 28; shift >= 0; shift -= 4)
  {
    *p++ = digits[(v >> shift) & 0xFU];
  }
  return p;
}

/*
 * Three text lines before every recording. They tell where the signal stops:
 *   line 1: the SD pin itself. While the LED is on, the main loop reads PC3
 *           directly. A working microphone is high about 5 to 30 % of the
 *           time. 0 % means the pin never sees the microphone.
 *   line 2: what the SAI stored. Frames with a word that is not zero,
 *           for slot 0 (WS low) and slot 1 (WS high).
 *   line 3: SAI and GPIOC register values.
 */
static void send_report(void)
{
  char     line[160];
  char    *p;
  uint32_t reads = sd_reads;
  uint32_t high  = sd_high;

  p = put_str(line, FW_TAG " SD pin PC3 high ");
  if (reads == 0U)
  {
    p = put_str(p, "? (no reads)");
  }
  else
  {
    uint32_t tenths = (uint32_t)(((uint64_t)high * 1000U) / reads);

    p = put_dec(p, tenths / 10U);
    *p++ = '.';
    p = put_dec(p, tenths % 10U);
    p = put_str(p, " % of ");
    p = put_dec(p, reads);
    p = put_str(p, " reads");
  }
  p = put_str(p, "\r\n");
  uart_send((const uint8_t *)line, (uint32_t)(p - line));

  p = put_str(line, FW_TAG " SAI words not zero: slot 0 = ");
  p = put_dec(p, rec_stats.slot0_nonzero);
  p = put_str(p, ", slot 1 = ");
  p = put_dec(p, rec_stats.slot1_nonzero);
  p = put_str(p, ", of ");
  p = put_dec(p, rec_stats.frames);
  p = put_str(p, " frames\r\n");
  uart_send((const uint8_t *)line, (uint32_t)(p - line));

  p = put_str(line, FW_TAG " SAI CR1 ");
  p = put_hex(p, SAI1_Block_A->CR1);
  p = put_str(p, " FRCR ");
  p = put_hex(p, SAI1_Block_A->FRCR);
  p = put_str(p, " SLOTR ");
  p = put_hex(p, SAI1_Block_A->SLOTR);
  p = put_str(p, " SR ");
  p = put_hex(p, SAI1_Block_A->SR);
  p = put_str(p, " GPIOC MODER ");
  p = put_hex(p, SD_PIN_PORT->MODER);
  p = put_str(p, " PUPDR ");
  p = put_hex(p, SD_PIN_PORT->PUPDR);
  p = put_str(p, " AFRL ");
  p = put_hex(p, SD_PIN_PORT->AFR[0]);
  p = put_str(p, "\r\n");
  uart_send((const uint8_t *)line, (uint32_t)(p - line));
}

/* ------------------------- Keyword recognition ----------------------- */

#if REC_USE_KWS

static char *put_tenths(char *p, uint32_t tenths)
{
  p = put_dec(p, tenths / 10U);
  *p++ = '.';
  return put_dec(p, tenths % 10U);
}

/*
 * Runs the model on the recording and prints three text lines:
 *   line 1: the word and its probability
 *   line 2: the probability of every class
 *   line 3: how long the features and the model took
 */
static void send_word(void)
{
  static kws_result_t result;
  char                line[200];
  char               *p;
  int                 status;

  if (kws_status != 0)
  {
    uart_text(FW_TAG " ERROR: the model did not start, no word.\r\n");
    return;
  }

  status = kws_classify(rec_buf, &result);
  if (status != 0)
  {
    uart_text(FW_TAG " ERROR: the model could not run.\r\n");
    return;
  }



  p = put_str(line, FW_TAG " heard: ");
  if (result.tenths[result.best] < (REC_SURE_PERCENT * 10U))
  {
    p = put_str(p, "not sure (best guess: ");
    p = put_str(p, kws_label(result.best));
    *p++ = ' ';
    p = put_tenths(p, result.tenths[result.best]);
    p = put_str(p, " %)");
  }
  else
  {
    p = put_str(p, kws_label(result.best));
    *p++ = ' ';
    p = put_tenths(p, result.tenths[result.best]);
    p = put_str(p, " %");
  }
  p = put_str(p, "\r\n");
  uart_send((const uint8_t *)line, (uint32_t)(p - line));

  /* OLED: the word in large letters, the probability below it. */
  {
    char  small[32];
    char *q    = small;
    int   sure = (result.tenths[result.best] >= (REC_SURE_PERCENT * 10U));

    if (!sure)
    {
      q = put_str(q, kws_label(result.best));
      *q++ = ' ';
    }
    q = put_tenths(q, result.tenths[result.best]);
    q = put_str(q, " %");
    *q = '\0';
    oled_show(sure ? kws_label(result.best) : "not sure", small);
  }

  p = put_str(line, FW_TAG " scores %: ");
  for (uint32_t c = 0U; c < KWS_CLASSES; c++)
  {
    if (c > 0U)
    {
      p = put_str(p, ", ");
    }
    p = put_str(p, kws_label(c));
    *p++ = ' ';
    p = put_tenths(p, result.tenths[c]);
  }
  p = put_str(p, "\r\n");
  uart_send((const uint8_t *)line, (uint32_t)(p - line));

  p = put_str(line, FW_TAG " time: features ");
  p = put_dec(p, result.features_ms);
  p = put_str(p, " ms, model ");
  p = put_dec(p, result.model_ms);
  p = put_str(p, " ms\r\n");
  uart_send((const uint8_t *)line, (uint32_t)(p - line));
}

#endif /* REC_USE_KWS */

/*
 * Frame sent to the PC, all values little endian:
 *   bytes 0..3    "AUD1"
 *   bytes 4..7    sample rate in Hz
 *   bytes 8..11   number of samples
 *   byte  12      bytes per sample (4 = raw int32, 2 = int16)
 *   byte  13      gain shift used (int16 mode)
 *   bytes 14..15  SAI error count since start
 *   payload       samples
 *   last 4 bytes  checksum: sum of all payload bytes
 */
static void send_recording(void)
{
  uint8_t        hdr[16];
  const uint8_t *payload     = (const uint8_t *)rec_buf;
  uint32_t       payload_len = REC_SAMPLES * (uint32_t)sizeof(rec_sample_t);
  uint32_t       errors      = audio_capture_error_count();
  uint32_t       checksum    = 0U;

  memcpy(hdr, "AUD1", 4);
  put_u32(&hdr[4], AUDIO_SAMPLE_RATE_HZ);
  put_u32(&hdr[8], REC_SAMPLES);
  hdr[12] = (uint8_t)sizeof(rec_sample_t);
  hdr[13] = (uint8_t)REC_GAIN_SHIFT;
  hdr[14] = (uint8_t)(errors & 0xFFU);
  hdr[15] = (uint8_t)((errors >> 8) & 0xFFU);

  for (uint32_t i = 0U; i < payload_len; i++)
  {
    checksum += payload[i];
  }

  send_report();

  uart_send(hdr, sizeof(hdr));
  uart_send(payload, payload_len);
  put_u32(hdr, checksum);
  uart_send(hdr, 4U);
}

/* ------------------- Interrupt context: audio block ------------------ */

/* Called every 20 ms from the DMA interrupt with 320 new samples. */
static void on_audio_block(const int32_t *samples, uint32_t count)
{
  if (state != REC_RECORDING)
  {
    return;
  }
  if (skip_blocks > 0U)
  {
    skip_blocks--;
    return;
  }

  uint32_t room = REC_SAMPLES - write_index;
  if (count > room)
  {
    count = room;
  }

#if REC_SEND_RAW32
  memcpy(&rec_buf[write_index], samples, count * sizeof(int32_t));
#else
  for (uint32_t i = 0U; i < count; i++)
  {
    int32_t v = samples[i] >> (16 - REC_GAIN_SHIFT);
    if (v > 32767)
    {
      v = 32767;
    }
    if (v < -32768)
    {
      v = -32768;
    }
    rec_buf[write_index + i] = (int16_t)v;
  }
#endif

  write_index += count;

  if (write_index >= REC_SAMPLES)
  {
    audio_capture_stats_get(&rec_stats);
    HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, GPIO_PIN_RESET);
    state = REC_READY_TO_SEND;
  }
}

/* ---------------- Interrupt context: blue button B1 ------------------ */

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin != B1_Pin)
  {
    return;
  }
  if (state != REC_IDLE)
  {
    return;   /* busy recording or sending */
  }
  if ((HAL_GetTick() - idle_since_ms) < REC_DEBOUNCE_MS)
  {
    return;
  }

  write_index = 0U;
  skip_blocks = REC_START_DELAY_BLOCKS;
  start_ms    = HAL_GetTick();
  sd_reads    = 0U;
  sd_high     = 0U;
  audio_capture_stats_reset();
  HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, GPIO_PIN_SET);   /* LED on = recording */
  state       = REC_RECORDING;
}

/* ----------------------------- Public API ---------------------------- */

void recorder_init(void)
{
  state         = REC_IDLE;
  idle_since_ms = HAL_GetTick();
  HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, GPIO_PIN_RESET);

  uart_text("\r\nvoice_commands recorder ready (" FW_TAG "). Press the blue button.\r\n");

  if (oled_init() != 0)
  {
    uart_text("OLED not found on I2C1. Check the wiring.\r\n");
  }
  oled_show("ready", "press the button");

#if REC_USE_KWS
  kws_status = kws_init();
  if (kws_status != 0)
  {
    char  line[64];
    char *p = put_str(line, "ERROR: could not start the model, code -");

    p = put_dec(p, (uint32_t)(-kws_status));
    p = put_str(p, ".\r\n");
    uart_send((const uint8_t *)line, (uint32_t)(p - line));
  }
#endif

  if (audio_capture_start(on_audio_block) != 0)
  {
    uart_text("ERROR: could not start SAI with DMA.\r\n");
  }
}

void recorder_task(void)
{
	  /* OLED: show "listening" once, when a recording starts. */
	  static rec_state_t shown_state = REC_IDLE;
	  rec_state_t        now_state   = state;

	  if ((now_state == REC_RECORDING) && (shown_state != REC_RECORDING))
	  {
		oled_show("listening", "speak now");
	  }
	  shown_state = now_state;

	if (state == REC_READY_TO_SEND)
  {
#if REC_USE_KWS
    send_word();        /* the word first: it takes 0.2 s, the audio 2.8 s */
#endif
    send_recording();
    idle_since_ms = HAL_GetTick();
    state         = REC_IDLE;
    return;
  }

  /* Safety net: the button was pressed but no audio blocks arrive. */
  if (state == REC_RECORDING)
  {
    uint32_t timed_out = 0U;

    /* Self check: look at the SD pin directly, many times per recording. */
    sd_reads++;
    if (HAL_GPIO_ReadPin(SD_PIN_PORT, SD_PIN) == GPIO_PIN_SET)
    {
      sd_high++;
    }

    __disable_irq();
    if ((state == REC_RECORDING) && ((HAL_GetTick() - start_ms) > REC_TIMEOUT_MS))
    {
      state     = REC_IDLE;
      timed_out = 1U;
    }
    __enable_irq();

    if (timed_out != 0U)
    {
      HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, GPIO_PIN_RESET);
      idle_since_ms = HAL_GetTick();
      uart_text("ERROR: no audio blocks from SAI. Check SAI and DMA setup.\r\n");
    }
  }
}
