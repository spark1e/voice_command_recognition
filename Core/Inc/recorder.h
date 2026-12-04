/*
 * recorder: press the blue button, record 1 second, send it to the PC.
 *
 * Usage in main.c:
 *   recorder_init();   once, after all MX_..._Init() calls
 *   recorder_task();   inside while (1)
 */
#ifndef RECORDER_H
#define RECORDER_H

void recorder_init(void);
void recorder_task(void);

#endif /* RECORDER_H */
