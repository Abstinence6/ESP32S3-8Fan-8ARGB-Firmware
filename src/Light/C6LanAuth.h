#pragma once
#include <stddef.h>
#include <stdint.h>

class Stream;
namespace lightlan {
// FANARGB-LAN-SEC-1 uses two fresh nonces and separate directional keys.
constexpr size_t kSecureCommand = 768, kSecureReply = 1408;
void authBegin();
bool authPaired();
const char* authKeyId();
uint32_t authGeneration();
bool authConsole(const char* command, char*& arguments, Stream& out);

class SecureSession {
public:
    void reset();
    bool start(const char* deviceId, const char* clientHex, char* out, size_t cap, size_t& size);
    bool decrypt(const uint8_t* frame, size_t count, char* command, size_t& size);
    bool encrypt(const char* reply, size_t count, char* out, size_t cap, size_t& size);
    bool started() const { return started_; }
    bool confirmed() const { return confirmed_; }
    void confirm() { confirmed_ = true; }
private:
    bool derive(const uint8_t* shared);
    size_t aad(char* out, size_t cap, const char* direction) const;
    uint8_t requestKey_[32] = {}, replyKey_[32] = {}, client_[16] = {}, device_[16] = {};
    char id_[13] = {}, clientHex_[33] = {}, deviceHex_[33] = {};
    uint32_t counter_ = 0;
    bool started_ = false, confirmed_ = false, awaitingReply_ = false;
    // Avoid large crypto scratch buffers on the ESP main loop stack.
    uint8_t scratch_[kSecureReply + 16] = {};
};
}
