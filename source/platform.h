#ifndef BRAILLESCALE_PLATFORM_H
#define BRAILLESCALE_PLATFORM_H
#include <stddef.h>
#include "../shared/shell/platform.h"
int platform_text_frame(const char *text, int width, size_t pan, int computer,
                        unsigned long expected);
int platform_preferred_probe(void);
void platform_set_resume_handler(void (*handler)(const char *argument));
void platform_device_settings(void);
#endif
