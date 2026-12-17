#ifndef VAXCPU8_DEBUGGER_H
#define VAXCPU8_DEBUGGER_H

#include <stddef.h>
#include <stdint.h>

int debugger_run(const uint8_t *image, size_t image_len, uint16_t origin,
                 uint64_t max_cycles, const char *image_path, const char *listing_path);

#endif
