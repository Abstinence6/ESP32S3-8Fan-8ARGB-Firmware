#pragma once
#define ESP_IDF_VERSION_VAL(major, minor, patch) (((major) << 16) | ((minor) << 8) | (patch))
#define ESP_IDF_VERSION ESP_IDF_VERSION_VAL(5, 5, 2)
#ifdef __cplusplus
#include "../mock/Arduino.h"
#include <cstring>
#define PROGMEM
inline uint8_t pgm_read_byte(const uint8_t* p) { return *p; }
inline uint32_t micros() { static uint32_t us; return us += 301; }
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
typedef bool boolean;
typedef void* SemaphoreHandle_t;
#define portTICK_PERIOD_MS 1
#define pdTRUE 1
#define log_e(...) ((void)0)
#define RMT_TX_MODE 1
#define RMT_MEM_NUM_BLOCKS_1 1
#define RMT_WAIT_FOR_EVER UINT32_MAX
typedef struct { uint32_t duration0:15, level0:1, duration1:15, level1:1; } rmt_data_t;
SemaphoreHandle_t xSemaphoreCreateMutex(void);
int xSemaphoreTake(SemaphoreHandle_t, unsigned);
void xSemaphoreGive(SemaphoreHandle_t);
bool rmtInit(int, int, int, uint32_t);
bool rmtDeinit(int);
bool rmtWrite(int, rmt_data_t*, size_t, uint32_t);
#endif
