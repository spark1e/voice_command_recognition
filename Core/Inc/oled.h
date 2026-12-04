#ifndef OLED_H
#define OLED_H

#include <stdint.h>

/* Small OLED display with an SSD1306 controller on I2C1 (CubeMX handle hi2c1).
   Text only. Drawing goes into a frame buffer in RAM (1 KB), and
   oled_update() sends that buffer to the display.

   If no display answers, oled_init() returns -1 and all other functions do
   nothing, so the firmware also runs without a display. */

/* ----------------------------- Settings ----------------------------- */

#define OLED_WIDTH          128U
#define OLED_HEIGHT         64U     /* 64 for a 0.96 inch display, 32 for a 0.91 inch one */
#define OLED_I2C_ADDRESS    0x3CU   /* 7 bit address. A few modules use 0x3D. */
#define OLED_COLUMN_OFFSET  0U      /* 2 for a 1.3 inch display with an SH1106 controller */

/* ------------------------------ Text -------------------------------- */

/* One character takes 6 x 8 pixels at scale 1, 12 x 16 at scale 2, and so on. */
#define OLED_CHAR_WIDTH     6U
#define OLED_CHAR_HEIGHT    8U

/* Switches the display on. Call it once, after MX_I2C1_Init().
   Returns 0 on success, -1 if no display answers on the I2C bus. */
int oled_init(void);

/* Clears the frame buffer (all pixels off). */
void oled_clear(void);

/* Draws text into the frame buffer. x, y is the top left corner in pixels. */
void oled_text(uint32_t x, uint32_t y, uint32_t scale, const char *text);

/* Same, centered between the left and the right edge. */
void oled_text_center(uint32_t y, uint32_t scale, const char *text);

/* Sends the frame buffer to the display. Takes about 25 ms at 400 kHz.
   Returns 0 on success. Call it from the main loop, not from an interrupt. */
int oled_update(void);

/* A whole screen in one call: "big" in capital letters, as large as fits,
   "small" in one line of small letters below it. Clears and updates. */
void oled_show(const char *big, const char *small);

#endif /* OLED_H */
