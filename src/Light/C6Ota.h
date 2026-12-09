#pragma once
#include <stdint.h>
class Stream;
namespace lightota {
// Startup-only self-check. Call begin before setup, ready after local
// initialization, and poll only after a complete normal main-loop iteration.
void bootBegin(uint32_t now);
void bootReady(bool initialized);
void bootPoll(uint32_t now);
void bootStatus(Stream& out, uint32_t now);
bool parseTrust(const char* value, uint8_t (&out)[65]);
void setTrust(const uint8_t (&key)[65]);
bool arm(uint32_t now, bool connected);
bool armLocal(uint32_t now, bool connected, const char* peerHex, const char* size, const char* hash);
void disarmLocal();
bool armSecure(uint32_t now, bool connected, uint32_t peer, const char* size, const char* hash);
void disarmSecure();
bool busy();
bool writingOrRebooting();
void disarm();
void networkLost();
void poll(uint32_t now, bool connected);
void status(Stream& out, uint32_t now);
}
