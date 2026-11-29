#pragma once
#include <stdint.h>
typedef struct { uint32_t version; volatile uint32_t *report_seq; volatile uint8_t *report; } recorder_kernel;
extern recorder_kernel *WUPK;
