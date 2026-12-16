#pragma once
#include <cstdint>
#include "esp_err.h"
typedef void (*esp_timer_cb_t)(void*);
struct esp_timer_create_args_t { esp_timer_cb_t callback; void* arg; int dispatch_method; const char* name; bool skip_unhandled_events; };
struct FakeTimer { esp_timer_cb_t callback; void* arg; uint64_t micros; bool fail; bool failCreate; };
using esp_timer_handle_t = FakeTimer*;
extern FakeTimer testTimer;
inline esp_err_t esp_timer_create(const esp_timer_create_args_t* args, esp_timer_handle_t* out) { if(testTimer.failCreate) return ESP_FAIL; testTimer.callback=args->callback; testTimer.arg=args->arg; *out=&testTimer; return ESP_OK; }
inline esp_err_t esp_timer_start_once(esp_timer_handle_t timer, uint64_t micros) { if(timer->fail) return ESP_FAIL; timer->micros=micros; return ESP_OK; }
inline esp_err_t esp_timer_stop(esp_timer_handle_t timer) { timer->micros=0; return ESP_OK; }
inline esp_err_t esp_timer_delete(esp_timer_handle_t) { return ESP_OK; }
