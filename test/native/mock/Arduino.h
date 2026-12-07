#pragma once

#include <array>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

#define IRAM_ATTR
#define INPUT_PULLUP 1
#define FALLING 2
#define INPUT 0
#define OUTPUT_OPEN_DRAIN 3
#define OUTPUT 4
#define HIGH 1
#define LOW 0
#define F(s) s

typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
inline void portENTER_CRITICAL(portMUX_TYPE*) {}
inline void portEXIT_CRITICAL(portMUX_TYPE*) {}
inline void portENTER_CRITICAL_ISR(portMUX_TYPE*) {}
inline void portEXIT_CRITICAL_ISR(portMUX_TYPE*) {}

namespace mock {
extern uint32_t currentMs;
extern uint32_t xtalFrequencyMhz;
extern std::array<uint32_t, 8> duty;
extern std::array<uint8_t, 8> pin;
extern std::array<double, 8> pwmFrequencyHz;
extern std::array<uint8_t, 8> pwmResolutionBits;
extern size_t pwmSetupCalls;
extern std::vector<uint32_t> pwmSetupFrequencyRequests;
extern std::array<size_t, 8> pwmSetupCallsByChannel;
extern std::vector<size_t> pwmSetupFailures;
extern std::array<int, 64> digitalLevels;
extern std::array<uint8_t, 64> pinModes;
struct GpioEvent {
    enum Kind { Write, Mode } kind;
    uint8_t pin;
    uint8_t value;
};
extern std::vector<GpioEvent> gpioEvents;
extern std::array<uint32_t, 64> analogMillivolts;
extern std::array<void(*)(void*), 64> handlers;
extern std::array<void*, 64> handlerArgs;
void pulse(uint8_t inputPin, unsigned count);
}

uint32_t millis();
uint32_t getXtalFrequencyMhz();
void delay(uint32_t);
uint32_t ledcSetup(uint8_t channel, uint32_t freq, uint8_t bits);
void ledcAttachPin(uint8_t pin, uint8_t channel);
void ledcWrite(uint8_t channel, uint32_t value);
void pinMode(uint8_t, uint8_t);
int digitalRead(uint8_t);
uint32_t analogReadMilliVolts(uint8_t);
void digitalWrite(uint8_t, uint8_t);
int digitalPinToInterrupt(uint8_t pin);
void attachInterruptArg(int pin, void (*isr)(void*), void* arg, int mode);

class Stream {
public:
    virtual ~Stream() = default;
    virtual int available() = 0;
    virtual int read() = 0;
    virtual void emit(const std::string&) = 0;
    virtual size_t write(const uint8_t* data, size_t size) {
        emit(std::string(reinterpret_cast<const char*>(data), size));
        return size;
    }
    void print(const char* s) { emit(s); }
    void println(const char* s) { emit(s); emit("\n"); }
    template<typename T> void print(T t) { std::ostringstream ss; ss << +t; emit(ss.str()); }
    template<typename T> void println(T t) { print(t); emit("\n"); }
};

#if ARDUINO_USB_CDC_ON_BOOT
using esp_event_base_t = const char*;
constexpr int ARDUINO_HW_CDC_BUS_RESET_EVENT = 1;
#endif

class MockSerial : public Stream {
public:
    void begin(uint32_t) {}
    void setRxBufferSize(size_t) {}
#if ARDUINO_USB_CDC_ON_BOOT
    size_t setTxBufferSize(size_t size) {
        if (txCapacity != static_cast<size_t>(-1)) txCapacity = size;
        return size;
    }
    int availableForWrite() const {
        return static_cast<int>(txCapacity == static_cast<size_t>(-1) ? 4096 : txCapacity - out.size());
    }
    using EventHandler = void (*)(void*, esp_event_base_t, int32_t, void*);
    void onEvent(int, EventHandler callback) { reset_ = callback; }
    void simulateBusReset() { reset_(this, "cdc", ARDUINO_HW_CDC_BUS_RESET_EVENT, nullptr); }
    bool isPlugged() const { return true; }
#endif
    std::string in, out;
    int available() override { return static_cast<int>(in.size()); }
    int read() override {
        if (in.empty()) return -1;
        const int c = static_cast<unsigned char>(in[0]);
        in.erase(0, 1);
        return c;
    }
    void emit(const std::string& value) override {
        out.append(value, 0, txCapacity > out.size() ? txCapacity - out.size() : 0);
    }
    size_t write(const uint8_t* data, size_t size) override {
        const size_t before = out.size();
        emit(std::string(reinterpret_cast<const char*>(data), size));
        return out.size() - before;
    }
    size_t txCapacity = static_cast<size_t>(-1);
    void send(const std::string& s) { in += s; }
#if ARDUINO_USB_CDC_ON_BOOT
private:
    EventHandler reset_ = nullptr;
#endif
};
extern MockSerial Serial;
struct MockEsp {
    unsigned restartCalls = 0;
    void restart() { ++restartCalls; }
    uint64_t getEfuseMac() const { return 0x123456789abcULL; }
};
inline MockEsp ESP;
