#include "oled.h"
#include "i2c.h"
#include <string.h>

#if (OLED_HEIGHT != 64U) && (OLED_HEIGHT != 32U)
#error "OLED_HEIGHT must be 64 or 32."
#endif

/* The display memory is split into pages of 8 pixel rows. One byte is one
   column of a page, bit 0 is the top pixel. */
#define OLED_PAGES        (OLED_HEIGHT / 8U)

/* The first byte of every I2C message tells the SSD1306 what follows. */
#define CONTROL_COMMANDS  0x00U
#define CONTROL_PIXELS    0x40U

#define I2C_TIMEOUT_MS    50U
#define FONT_FIRST        32U     /* first character in the font: space */
#define FONT_LAST         126U    /* last character: ~ */
#define FONT_COLUMNS      5U
#define FONT_ROWS         7U

static uint8_t frame[OLED_PAGES * OLED_WIDTH];
static int     present;   /* 1 after oled_init() found the display */

/* Font 5 x 7, the usual one of small dot matrix displays. One character is
   5 bytes: one byte per column from left to right, bit 0 is the top pixel. */
static const uint8_t FONT[FONT_LAST - FONT_FIRST + 1U][FONT_COLUMNS] =
{
  { 0x00, 0x00, 0x00, 0x00, 0x00 },   /* space */
  { 0x00, 0x00, 0x5F, 0x00, 0x00 },   /* ! */
  { 0x00, 0x07, 0x00, 0x07, 0x00 },   /* " */
  { 0x14, 0x7F, 0x14, 0x7F, 0x14 },   /* # */
  { 0x24, 0x2A, 0x7F, 0x2A, 0x12 },   /* $ */
  { 0x23, 0x13, 0x08, 0x64, 0x62 },   /* % */
  { 0x36, 0x49, 0x55, 0x22, 0x50 },   /* & */
  { 0x00, 0x05, 0x03, 0x00, 0x00 },   /* ' */
  { 0x00, 0x1C, 0x22, 0x41, 0x00 },   /* ( */
  { 0x00, 0x41, 0x22, 0x1C, 0x00 },   /* ) */
  { 0x08, 0x2A, 0x1C, 0x2A, 0x08 },   /* * */
  { 0x08, 0x08, 0x3E, 0x08, 0x08 },   /* + */
  { 0x00, 0x50, 0x30, 0x00, 0x00 },   /* , */
  { 0x08, 0x08, 0x08, 0x08, 0x08 },   /* - */
  { 0x00, 0x60, 0x60, 0x00, 0x00 },   /* . */
  { 0x20, 0x10, 0x08, 0x04, 0x02 },   /* / */
  { 0x3E, 0x51, 0x49, 0x45, 0x3E },   /* 0 */
  { 0x00, 0x42, 0x7F, 0x40, 0x00 },   /* 1 */
  { 0x42, 0x61, 0x51, 0x49, 0x46 },   /* 2 */
  { 0x21, 0x41, 0x45, 0x4B, 0x31 },   /* 3 */
  { 0x18, 0x14, 0x12, 0x7F, 0x10 },   /* 4 */
  { 0x27, 0x45, 0x45, 0x45, 0x39 },   /* 5 */
  { 0x3C, 0x4A, 0x49, 0x49, 0x30 },   /* 6 */
  { 0x01, 0x71, 0x09, 0x05, 0x03 },   /* 7 */
  { 0x36, 0x49, 0x49, 0x49, 0x36 },   /* 8 */
  { 0x06, 0x49, 0x49, 0x29, 0x1E },   /* 9 */
  { 0x00, 0x36, 0x36, 0x00, 0x00 },   /* : */
  { 0x00, 0x56, 0x36, 0x00, 0x00 },   /* ; */
  { 0x00, 0x08, 0x14, 0x22, 0x41 },   /* < */
  { 0x14, 0x14, 0x14, 0x14, 0x14 },   /* = */
  { 0x41, 0x22, 0x14, 0x08, 0x00 },   /* > */
  { 0x02, 0x01, 0x51, 0x09, 0x06 },   /* ? */
  { 0x32, 0x49, 0x79, 0x41, 0x3E },   /* @ */
  { 0x7E, 0x11, 0x11, 0x11, 0x7E },   /* A */
  { 0x7F, 0x49, 0x49, 0x49, 0x36 },   /* B */
  { 0x3E, 0x41, 0x41, 0x41, 0x22 },   /* C */
  { 0x7F, 0x41, 0x41, 0x22, 0x1C },   /* D */
  { 0x7F, 0x49, 0x49, 0x49, 0x41 },   /* E */
  { 0x7F, 0x09, 0x09, 0x01, 0x01 },   /* F */
  { 0x3E, 0x41, 0x41, 0x51, 0x32 },   /* G */
  { 0x7F, 0x08, 0x08, 0x08, 0x7F },   /* H */
  { 0x00, 0x41, 0x7F, 0x41, 0x00 },   /* I */
  { 0x20, 0x40, 0x41, 0x3F, 0x01 },   /* J */
  { 0x7F, 0x08, 0x14, 0x22, 0x41 },   /* K */
  { 0x7F, 0x40, 0x40, 0x40, 0x40 },   /* L */
  { 0x7F, 0x02, 0x04, 0x02, 0x7F },   /* M */
  { 0x7F, 0x04, 0x08, 0x10, 0x7F },   /* N */
  { 0x3E, 0x41, 0x41, 0x41, 0x3E },   /* O */
  { 0x7F, 0x09, 0x09, 0x09, 0x06 },   /* P */
  { 0x3E, 0x41, 0x51, 0x21, 0x5E },   /* Q */
  { 0x7F, 0x09, 0x19, 0x29, 0x46 },   /* R */
  { 0x46, 0x49, 0x49, 0x49, 0x31 },   /* S */
  { 0x01, 0x01, 0x7F, 0x01, 0x01 },   /* T */
  { 0x3F, 0x40, 0x40, 0x40, 0x3F },   /* U */
  { 0x1F, 0x20, 0x40, 0x20, 0x1F },   /* V */
  { 0x7F, 0x20, 0x18, 0x20, 0x7F },   /* W */
  { 0x63, 0x14, 0x08, 0x14, 0x63 },   /* X */
  { 0x03, 0x04, 0x78, 0x04, 0x03 },   /* Y */
  { 0x61, 0x51, 0x49, 0x45, 0x43 },   /* Z */
  { 0x00, 0x00, 0x7F, 0x41, 0x41 },   /* [ */
  { 0x02, 0x04, 0x08, 0x10, 0x20 },   /* backslash */
  { 0x41, 0x41, 0x7F, 0x00, 0x00 },   /* ] */
  { 0x04, 0x02, 0x01, 0x02, 0x04 },   /* ^ */
  { 0x40, 0x40, 0x40, 0x40, 0x40 },   /* _ */
  { 0x00, 0x01, 0x02, 0x04, 0x00 },   /* ` */
  { 0x20, 0x54, 0x54, 0x54, 0x78 },   /* a */
  { 0x7F, 0x48, 0x44, 0x44, 0x38 },   /* b */
  { 0x38, 0x44, 0x44, 0x44, 0x20 },   /* c */
  { 0x38, 0x44, 0x44, 0x48, 0x7F },   /* d */
  { 0x38, 0x54, 0x54, 0x54, 0x18 },   /* e */
  { 0x08, 0x7E, 0x09, 0x01, 0x02 },   /* f */
  { 0x08, 0x14, 0x54, 0x54, 0x3C },   /* g */
  { 0x7F, 0x08, 0x04, 0x04, 0x78 },   /* h */
  { 0x00, 0x44, 0x7D, 0x40, 0x00 },   /* i */
  { 0x20, 0x40, 0x44, 0x3D, 0x00 },   /* j */
  { 0x00, 0x7F, 0x10, 0x28, 0x44 },   /* k */
  { 0x00, 0x41, 0x7F, 0x40, 0x00 },   /* l */
  { 0x7C, 0x04, 0x18, 0x04, 0x78 },   /* m */
  { 0x7C, 0x08, 0x04, 0x04, 0x78 },   /* n */
  { 0x38, 0x44, 0x44, 0x44, 0x38 },   /* o */
  { 0x7C, 0x14, 0x14, 0x14, 0x08 },   /* p */
  { 0x08, 0x14, 0x14, 0x18, 0x7C },   /* q */
  { 0x7C, 0x08, 0x04, 0x04, 0x08 },   /* r */
  { 0x48, 0x54, 0x54, 0x54, 0x20 },   /* s */
  { 0x04, 0x3F, 0x44, 0x40, 0x20 },   /* t */
  { 0x3C, 0x40, 0x40, 0x20, 0x7C },   /* u */
  { 0x1C, 0x20, 0x40, 0x20, 0x1C },   /* v */
  { 0x3C, 0x40, 0x30, 0x40, 0x3C },   /* w */
  { 0x44, 0x28, 0x10, 0x28, 0x44 },   /* x */
  { 0x0C, 0x50, 0x50, 0x50, 0x3C },   /* y */
  { 0x44, 0x64, 0x54, 0x4C, 0x44 },   /* z */
  { 0x00, 0x08, 0x36, 0x41, 0x00 },   /* { */
  { 0x00, 0x00, 0x7F, 0x00, 0x00 },   /* | */
  { 0x00, 0x41, 0x36, 0x08, 0x00 },   /* } */
  { 0x08, 0x04, 0x08, 0x10, 0x08 },   /* ~ */
};

/* Settings sent once at start. Values are from the SSD1306 data sheet. */
static const uint8_t INIT_COMMANDS[] =
{
  0xAE,                       /* display off while it is being set up      */
  0xD5, 0x80,                 /* clock: default divide ratio and frequency */
  0xA8, OLED_HEIGHT - 1U,     /* number of pixel rows                      */
  0xD3, 0x00,                 /* no vertical shift                         */
  0x40,                       /* display starts at memory row 0            */
  0x8D, 0x14,                 /* charge pump on: makes the OLED voltage    */
  0x20, 0x02,                 /* page addressing mode                      */
  0xA1,                       /* mirror left and right                     */
  0xC8,                       /* mirror top and bottom                     */
#if OLED_HEIGHT == 64U
  0xDA, 0x12,                 /* wiring of the rows inside a 128 x 64 panel */
#else
  0xDA, 0x02,                 /* wiring of the rows inside a 128 x 32 panel */
#endif
  0x81, 0xCF,                 /* brightness (contrast)                     */
  0xD9, 0xF1,                 /* pre-charge period                         */
  0xDB, 0x40,                 /* VCOMH level                               */
  0xA4,                       /* show the memory content                   */
  0xA6,                       /* a 1 bit is a lit pixel                    */
  0x2E,                       /* scrolling off                             */
};

static int send(uint8_t control, const uint8_t *data, uint16_t count)
{
  /* The control byte goes out right after the address, like a register
     number, so HAL_I2C_Mem_Write() fits exactly. */
  if (HAL_I2C_Mem_Write(&hi2c1, (uint16_t)(OLED_I2C_ADDRESS << 1), control,
                        I2C_MEMADD_SIZE_8BIT, (uint8_t *)data, count,
                        I2C_TIMEOUT_MS) != HAL_OK)
  {
    return -1;
  }
  return 0;
}

static uint32_t text_width(uint32_t scale, const char *text)
{
  uint32_t length = (uint32_t)strlen(text);

  /* The last character does not need the empty column after it. */
  return (length == 0U) ? 0U : (length * OLED_CHAR_WIDTH - 1U) * scale;
}

/* Sets a square of scale x scale pixels. Pixels outside the display are skipped. */
static void fill_square(uint32_t x, uint32_t y, uint32_t scale)
{
  for (uint32_t py = y; py < (y + scale); py++)
  {
    for (uint32_t px = x; px < (x + scale); px++)
    {
      if ((px < OLED_WIDTH) && (py < OLED_HEIGHT))
      {
        frame[(py / 8U) * OLED_WIDTH + px] |= (uint8_t)(1U << (py % 8U));
      }
    }
  }
}

int oled_init(void)
{
  static const uint8_t display_on = 0xAF;

  present = 0;
  HAL_Delay(50U);   /* the display needs a moment after power on */

  if (HAL_I2C_IsDeviceReady(&hi2c1, (uint16_t)(OLED_I2C_ADDRESS << 1), 3U, 10U) != HAL_OK)
  {
    return -1;
  }
  if (send(CONTROL_COMMANDS, INIT_COMMANDS, (uint16_t)sizeof(INIT_COMMANDS)) != 0)
  {
    return -1;
  }

  /* Clear the display memory first, then switch the pixels on. */
  present = 1;
  oled_clear();
  if ((oled_update() != 0) || (send(CONTROL_COMMANDS, &display_on, 1U) != 0))
  {
    present = 0;
    return -1;
  }
  return 0;
}

void oled_clear(void)
{
  memset(frame, 0, sizeof(frame));
}

void oled_text(uint32_t x, uint32_t y, uint32_t scale, const char *text)
{
  if (scale == 0U)
  {
    return;
  }

  for (; *text != '\0'; text++)
  {
    uint32_t c = (uint8_t)*text;

    if ((c < FONT_FIRST) || (c > FONT_LAST))
    {
      c = '?';
    }

    const uint8_t *columns = FONT[c - FONT_FIRST];

    for (uint32_t col = 0U; col < FONT_COLUMNS; col++)
    {
      for (uint32_t row = 0U; row < FONT_ROWS; row++)
      {
        if ((columns[col] & (1U << row)) != 0U)
        {
          fill_square(x + col * scale, y + row * scale, scale);
        }
      }
    }
    x += OLED_CHAR_WIDTH * scale;
  }
}

void oled_text_center(uint32_t y, uint32_t scale, const char *text)
{
  uint32_t width = text_width(scale, text);
  uint32_t x     = (width < OLED_WIDTH) ? ((OLED_WIDTH - width) / 2U) : 0U;

  oled_text(x, y, scale, text);
}

int oled_update(void)
{
  if (present == 0)
  {
    return -1;
  }

  for (uint32_t page = 0U; page < OLED_PAGES; page++)
  {
    /* Go to the first column of this page, then send its 128 bytes. */
    uint8_t go_to[3];

    go_to[0] = (uint8_t)(0xB0U | page);                                  /* page number        */
    go_to[1] = (uint8_t)(0x00U | (OLED_COLUMN_OFFSET & 0x0FU));          /* column, low 4 bits  */
    go_to[2] = (uint8_t)(0x10U | ((OLED_COLUMN_OFFSET >> 4) & 0x0FU));   /* column, high 4 bits */

    if ((send(CONTROL_COMMANDS, go_to, (uint16_t)sizeof(go_to)) != 0) ||
        (send(CONTROL_PIXELS, &frame[page * OLED_WIDTH], (uint16_t)OLED_WIDTH) != 0))
    {
      return -1;
    }
  }
  return 0;
}

void oled_show(const char *big, const char *small)
{
  /* The small line uses the bottom 12 pixel rows, the big text gets the rest. */
  uint32_t top_rows = OLED_HEIGHT - 12U;
  uint32_t scale    = 4U;

  char     caps[22];   /* 21 characters fill the width at scale 1 */
  uint32_t length = 0U;

  if (present == 0)
  {
    return;
  }

  /* The big text is drawn in capital letters. In this font they are much
     easier to read from a distance: "GO" instead of "go". */
  for (; (big[length] != '\0') && (length < (sizeof(caps) - 1U)); length++)
  {
    char c = big[length];

    caps[length] = ((c >= 'a') && (c <= 'z')) ? (char)(c - 'a' + 'A') : c;
  }
  caps[length] = '\0';

  while ((scale > 1U) &&
         ((text_width(scale, caps) > OLED_WIDTH) || ((FONT_ROWS * scale) > top_rows)))
  {
    scale--;
  }

  oled_clear();
  oled_text_center((top_rows - FONT_ROWS * scale) / 2U, scale, caps);
  oled_text_center(OLED_HEIGHT - 9U, 1U, small);
  (void)oled_update();
}
