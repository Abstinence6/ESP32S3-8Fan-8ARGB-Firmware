#pragma once
inline bool didRestart;
inline void esp_restart() { didRestart = true; }
