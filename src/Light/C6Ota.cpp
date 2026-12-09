#include "C6Ota.h"
#include "Arduino.h"
#include "C6OtaWire.h"
#ifdef ARDUINO_ARCH_ESP32
#include <WiFi.h>
#include <esp_ota_ops.h>
#include <esp_app_desc.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <lwip/sockets.h>
#include <fcntl.h>
#include <atomic>
#include "C6OtaSignature.h"
#include <mbedtls/sha256.h>
#endif

// Arduino 3.3.6 otherwise confirms PENDING_VERIFY before setup() runs.
// Its supported weak hook preserves the bootloader's pending state until our
// local startup and completed-loop checks have passed. Other targets retain
// their existing Arduino startup behavior.
#if defined(ARDUINO_ARCH_ESP32) && defined(FANARGB_LIGHT_C6) && defined(CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE)
extern "C" bool verifyRollbackLater() { return true; }
#endif

namespace lightota {
namespace {
bool trusted;
enum class BootState : uint8_t { Checking, Healthy, Failed };
BootState bootState = BootState::Checking;
const char* bootReason = "STARTUP";
bool bootStarted, bootInitialized, bootPending, bootFallback;
uint32_t bootStartedAt, bootActive;
uint8_t bootLoops;
constexpr uint32_t kBootSettleMs = 2000, kBootDeadlineMs = 15000;
#ifdef ARDUINO_ARCH_ESP32
esp_timer_handle_t bootTimer;
std::atomic<bool> bootWatchdogActive{false};
// The linker puts this directly after the standard ESP app descriptor.
#ifdef FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
__attribute__((used, retain, section(".rodata_custom_desc"))) const BoardIdentity binaryIdentity = kBoardIdentity;
#else
__attribute__((used, retain, section(".rodata_custom_desc"))) const Identity binaryIdentity = kIdentity;
#endif
uint8_t publisher[65];
int listener = -1;
WiFiClient client;
IPAddress local, subnet;
uint32_t armedAt, acceptedAt, activityAt, rebootAt;
std::atomic<uint32_t> linkEpoch{0};
uint32_t armedLinkEpoch;
bool armed, admitted, writing, rebooting;
size_t headerSize, received;
char header[1024];
uint8_t prefix[kUpdatePrefixSize];
uint8_t block[2048];
Request request;
struct LocalApproval { uint32_t peer = 0, size = 0; uint8_t hash[32] = {}; bool secure = false; };
LocalApproval approval;
unsigned windowMs() { return approval.peer ? kLocalWindowMs : kWindowMs; }
esp_ota_handle_t handle;
const esp_partition_t* destination;
mbedtls_sha256_context sha;

bool sameLink() {
    return linkEpoch.load() == armedLinkEpoch && WiFi.status() == WL_CONNECTED &&
           WiFi.localIP() == local && WiFi.subnetMask() == subnet;
}

const esp_partition_t* inactiveSlot() {
    const auto* current = esp_ota_get_running_partition();
    const auto* boot = esp_ota_get_boot_partition();
    const auto* a = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
    const auto* b = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);
    if (!a || !b || !current || !boot || boot->address != current->address ||
        a->address != 0x10000 || b->address != 0x150000 || a->size != 0x140000 || b->size != a->size) return nullptr;
    return current->address == a->address ? b : current->address == b->address ? a : nullptr;
}

void stopBootTimer() {
    bootWatchdogActive.store(false);
    if (!bootTimer) return;
    esp_timer_stop(bootTimer);
    esp_timer_delete(bootTimer);
    bootTimer = nullptr;
}

void failBoot(const char* reason) {
    bootState = BootState::Failed;
    bootReason = reason;
    stopBootTimer();
#ifdef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
    // Re-read immediately before rejecting: a confirmation may have succeeded
    // even when its subsequent readback failed. Never invalidate a valid app.
    esp_ota_img_states_t state;
    bootPending = esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
                  state == ESP_OTA_IMG_PENDING_VERIFY;
    if (bootPending) bootFallback = esp_ota_check_rollback_is_possible();
    if (bootPending && bootFallback) {
        // This API refuses to reboot if there is no valid previous image.
        // On a returned error stay failed and available for USB recovery.
        esp_ota_mark_app_invalid_rollback_and_reboot();
    }
#endif
}

#ifdef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
void bootExpired(void*) {
    // Runs independently of setup()/loop(). The timer exists only for a
    // pending application with a verified fallback; the bootloader will mark
    // this unconfirmed image aborted on the next boot.
    if (bootWatchdogActive.exchange(false)) esp_restart();
}
#endif

void closeClient() {
    if (writing) {
        esp_ota_abort(handle);
        mbedtls_sha256_free(&sha);
    }
    writing = admitted = false;
    client.stop();
    headerSize = received = 0;
}
void closeListener() {
    if (listener >= 0) close(listener);
    listener = -1;
}
void respond(const char* code, const char* message) {
    char response[220];
    const int size = snprintf(response, sizeof(response), "HTTP/1.1 %s\r\nContent-Type: text/plain\r\n"
        "Content-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n%s",
        code, unsigned(strlen(message)), message);
    if (client.fd() >= 0 && size > 0 && size < int(sizeof(response)))
        send(client.fd(), response, size, MSG_DONTWAIT);
    closeClient();
}

bool processHeader(uint32_t now) {
    unsigned budget = 384;
    while (budget-- && client.available()) {
        const int byte = client.read();
        if (byte < 0) break;
        if (!byte || headerSize == sizeof(header) - 1) { respond("400 Bad Request", "HEADER"); return false; }
        header[headerSize++] = static_cast<char>(byte);
        activityAt = now;
        if (headerSize < 4 || memcmp(header + headerSize - 4, "\r\n\r\n", 4)) continue;
        header[headerSize] = 0;
        destination = inactiveSlot();
        if (!destination || !parseRequest(header, destination->size, request, approval.peer != 0)) {
            respond("400 Bad Request", "INVALID_REQUEST"); return false;
        }
        if (approval.peer) {
            if (request.size != approval.size || memcmp(request.hash, approval.hash, sizeof(approval.hash))) {
                respond("403 Forbidden", "USB_APPROVAL"); return false;
            }
        } else if (!checkKey(publisher, &request)) {
            respond("403 Forbidden", "SIGNATURE"); return false;
        }
        if (millis() - armedAt >= windowMs() || !sameLink()) { disarm(); return false; }
        closeListener(); // one admitted attempt per physical USB arm
        admitted = true;
        return true;
    }
    return false;
}

bool processPrefix(uint32_t now) {
    const int got = client.read(prefix + received, sizeof(prefix) - received);
    if (got <= 0) return false;
    received += static_cast<size_t>(got);
    activityAt = now;
    if (received != sizeof(prefix)) return false;
    if (!validUpdatePrefix(prefix, sizeof(prefix)) || (approval.peer &&
        (prefix[1] > 16 || prefix[2] != 2 || prefix[3] != 0x20 || prefix[23] != 1))) {
        respond("409 Conflict", "TARGET_OR_VERSION"); return false;
    }
    if (millis() - armedAt >= windowMs() || !sameLink()) { disarm(); return false; }
    // Starting another update may erase the previously verified fallback.
    bootFallback = false;
    if (esp_ota_begin(destination, OTA_WITH_SEQUENTIAL_WRITES, &handle) != ESP_OK) {
        respond("500 Internal Server Error", "OTA_BEGIN"); return false;
    }
    mbedtls_sha256_init(&sha);
    writing = true;
    if (mbedtls_sha256_starts(&sha, 0) || mbedtls_sha256_update(&sha, prefix, sizeof(prefix)) ||
        esp_ota_write(handle, prefix, sizeof(prefix)) != ESP_OK) {
        respond("500 Internal Server Error", "OTA_WRITE"); return false;
    }
    return true;
}
#else
bool checkKey(const uint8_t*) { return false; } // host USB harness never enables a listener
#endif
}

void bootBegin(uint32_t now) {
    bootStarted = true;
    bootInitialized = bootPending = bootFallback = false;
    bootStartedAt = now;
    bootActive = bootLoops = 0;
    bootState = BootState::Checking;
    bootReason = "STARTUP";
#ifdef ARDUINO_ARCH_ESP32
    stopBootTimer();
    const auto* current = esp_ota_get_running_partition();
    if (current) bootActive = current->address;
    if (!inactiveSlot()) { failBoot("PARTITIONS"); return; }
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    const auto result = esp_ota_get_state_partition(current, &state);
    // A first serial installation can have no application state in otadata.
    if (result != ESP_OK && result != ESP_ERR_NOT_FOUND) { failBoot("OTA_STATE"); return; }
    if (result == ESP_OK && state != ESP_OTA_IMG_VALID && state != ESP_OTA_IMG_UNDEFINED &&
        state != ESP_OTA_IMG_PENDING_VERIFY) { failBoot("OTA_STATE"); return; }
    bootPending = result == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
    const auto* app = esp_app_get_description();
    uint8_t any = 0;
    if (app) for (uint8_t byte : app->app_elf_sha256) any |= byte;
    if (!any) { failBoot("IDENTITY"); return; }
#ifdef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
    bootFallback = esp_ota_check_rollback_is_possible();
    if (bootPending && bootFallback) {
        esp_timer_create_args_t args{};
        args.callback = bootExpired;
        args.name = "ota-check";
        bootWatchdogActive.store(true);
        if (esp_timer_create(&args, &bootTimer) != ESP_OK ||
            esp_timer_start_once(bootTimer, uint64_t(kBootDeadlineMs) * 1000U) != ESP_OK) {
            failBoot("WATCHDOG");
        }
    }
#endif
#endif
}

void bootReady(bool initialized) {
    if (!bootStarted || bootState != BootState::Checking) return;
    if (!initialized) {
#ifdef ARDUINO_ARCH_ESP32
        failBoot("LOCAL_INIT");
#else
        bootState = BootState::Failed; bootReason = "LOCAL_INIT";
#endif
        return;
    }
    bootInitialized = true;
    bootReason = "SETTLING";
}

void bootPoll(uint32_t now) {
    if (!bootStarted || bootState != BootState::Checking) return;
    if (now - bootStartedAt >= kBootDeadlineMs) {
#ifdef ARDUINO_ARCH_ESP32
        failBoot("TIMEOUT");
#else
        bootState = BootState::Failed; bootReason = "TIMEOUT";
#endif
        return;
    }
    if (!bootInitialized) return;
    if (bootLoops < 4) ++bootLoops;
    if (bootLoops < 4 || now - bootStartedAt < kBootSettleMs) return;
#ifdef ARDUINO_ARCH_ESP32
    if (bootPending) {
#ifdef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
        esp_ota_img_states_t state;
        if (esp_ota_mark_app_valid_cancel_rollback() != ESP_OK ||
            esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK ||
            state != ESP_OTA_IMG_VALID) { failBoot("CONFIRM"); return; }
        bootPending = false;
#else
        failBoot("ROLLBACK_DISABLED"); return;
#endif
    }
    stopBootTimer();
#endif
    bootState = BootState::Healthy;
    bootReason = "NONE";
}

void bootStatus(Stream& out, uint32_t now) {
    out.print(F("BOOTHEALTH VERSION=1 STATE="));
    out.print(bootState == BootState::Healthy ? "HEALTHY" : bootState == BootState::Failed ? "FAILED" : "CHECKING");
    out.print(F(" REASON=")); out.print(bootReason);
    out.print(F(" RELEASE=")); out.print(kIdentity.version);
    out.print(F(" ELF="));
#ifdef ARDUINO_ARCH_ESP32
    const auto* app = esp_app_get_description();
    if (app) {
        constexpr char hex[] = "0123456789abcdef";
        for (uint8_t byte : app->app_elf_sha256) {
            const char digit[] = {hex[byte >> 4], hex[byte & 15], 0}; out.print(digit);
        }
    } else out.print('-');
#else
    out.print('-');
#endif
    out.print(F(" ACTIVE=")); out.print(bootActive);
    out.print(F(" ROLLBACK=")); out.print(bootFallback ? 1 : 0);
    out.print(F(" PENDING=")); out.print(bootPending ? 1 : 0);
    out.print(F(" UPTIME_MS=")); out.println(now);
}

bool parseTrust(const char* value, uint8_t (&out)[65]) {
    if (!strcmp(value, "OFF")) { memset(out, 0, sizeof(out)); return true; }
    return decode(value, out, sizeof(out)) && checkKey(out);
}
void setTrust(const uint8_t (&key)[65]) {
    disarm();
    trusted = checkKey(key);
#ifdef ARDUINO_ARCH_ESP32
    if (trusted) memcpy(publisher, key, sizeof(publisher));
    else memset(publisher, 0, sizeof(publisher));
#endif
}
#ifdef ARDUINO_ARCH_ESP32
static bool openWindow(uint32_t now, bool connected, const LocalApproval& selected) {
    const auto* slot = inactiveSlot();
    if (!connected || armed || rebooting || !slot || (!selected.peer && !trusted) ||
        (bootStarted && bootState != BootState::Healthy)) return false;
    armedLinkEpoch = linkEpoch.load();
    local = WiFi.localIP(); subnet = WiFi.subnetMask();
    if (uint32_t(local) == 0 || uint32_t(subnet) == 0) return false;
    if (selected.peer) {
        const uint32_t network = uint32_t(local) & uint32_t(subnet);
        if (selected.size > slot->size || selected.peer == uint32_t(local) || selected.peer == network ||
            selected.peer == (network | ~uint32_t(subnet)) || (selected.peer & uint32_t(subnet)) != network) return false;
    }
    // Use an IPv4 socket bound to this station address; dual-stack Arduino
    // NetworkServer may bind wildcard instead of the supplied IPv4 address.
    listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener < 0) return false;
    const int reuse = 1;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(kPort);
    address.sin_addr.s_addr = uint32_t(local);
    if (setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) ||
        bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) ||
        listen(listener, 1) || fcntl(listener, F_SETFL, O_NONBLOCK) < 0 || !sameLink()) {
        closeListener(); return false;
    }
    approval = selected;
    armedAt = now;
    return armed = true;
}
#endif
bool arm(uint32_t now, bool connected) {
#ifdef ARDUINO_ARCH_ESP32
    return openWindow(now, connected, {});
#else
    (void)now; (void)connected;
    return false;
#endif
}
bool armLocal(uint32_t now, bool connected, const char* peerHex, const char* size, const char* hash) {
#if defined(ARDUINO_ARCH_ESP32) && defined(FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED) && ARDUINO_USB_CDC_ON_BOOT
    LocalApproval selected;
    uint8_t octets[4];
    if (!decode(peerHex, octets, sizeof(octets)) || !metadatawire::number(size, UINT32_MAX, selected.size) ||
        selected.size < 1024 || !decode(hash, selected.hash, sizeof(selected.hash))) return false;
    memcpy(&selected.peer, octets, sizeof(octets)); // same network byte order as accept()
    return selected.peer && openWindow(now, connected, selected);
#else
    (void)now; (void)connected; (void)peerHex; (void)size; (void)hash;
    return false;
#endif
}
void disarmLocal() {
#ifdef ARDUINO_ARCH_ESP32
    if (approval.peer && !approval.secure) disarm();
#endif
}
bool armSecure(uint32_t now, bool connected, uint32_t peer, const char* size, const char* hash) {
#ifdef ARDUINO_ARCH_ESP32
    LocalApproval selected;
    selected.peer = peer; selected.secure = true;
    return peer && metadatawire::number(size, UINT32_MAX, selected.size) && selected.size >= 1024 &&
           decode(hash, selected.hash, sizeof(selected.hash)) && openWindow(now, connected, selected);
#else
    (void)now; (void)connected; (void)peer; (void)size; (void)hash;
    return false;
#endif
}
void disarmSecure() {
#ifdef ARDUINO_ARCH_ESP32
    // An accepted image must still reboot after the control socket closes.
    if (approval.secure && !rebooting) disarm();
#endif
}
void disarm() {
#ifdef ARDUINO_ARCH_ESP32
    armed = false;
    approval = {};
    closeClient();
    closeListener();
#endif
}
bool busy() {
#ifdef ARDUINO_ARCH_ESP32
    return armed || rebooting;
#else
    return false;
#endif
}
void networkLost() {
#ifdef ARDUINO_ARCH_ESP32
    ++linkEpoch;
#endif
}
bool writingOrRebooting() {
#ifdef ARDUINO_ARCH_ESP32
    return writing || rebooting;
#else
    return false;
#endif
}
void status(Stream& out, uint32_t now) {
    uint32_t active = 0, maximum = 0, window = 0;
    const char* ip = "-";
#ifdef ARDUINO_ARCH_ESP32
    const auto* slot = inactiveSlot();
    const auto* current = esp_ota_get_running_partition();
    if (slot && current) { active = current->address; maximum = slot->size; }
    if (armed && listener >= 0 && sameLink() && now - armedAt < windowMs()) window = windowMs() - (now - armedAt);
    const String address = WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String("-");
    ip = address.c_str();
#else
    (void)now;
#endif
    out.print(F("OTA READY=")); out.print(maximum ? 1 : 0);
    out.print(F(" TRUSTED=")); out.print(trusted ? 1 : 0);
    out.print(F(" ARMED=")); out.print(window ? 1 : 0);
    out.print(F(" TARGET=")); out.print(kIdentity.target);
    out.print(F(" IP=")); out.print(ip);
    out.print(F(" PORT=")); out.print(kPort);
    out.print(F(" ACTIVE=")); out.print(active);
    out.print(F(" MAX=")); out.print(maximum);
    out.print(F(" MAP_HEX="));
    constexpr char hex[] = "0123456789abcdef";
    for (uint8_t pin : kIdentity.imagePins) { const char digit[] = {hex[pin >> 4], hex[pin & 15], 0}; out.print(digit); }
    out.print(F(" VERSION=")); out.print(kIdentity.version);
    out.print(F(" WINDOW_MS="));
    out.print(window);
    out.print(F(" SECURE=1"));
#ifdef FANARGB_LIGHT_C6_WAVESHARE_ZERO_STATUS_LED
    out.print(F(" BOARD=")); out.print(kBoard);
#ifdef ARDUINO_ARCH_ESP32
    // Already-provisioned public key; never write trust from a release.
    if (trusted) {
        out.print(F(" PUBLISHER="));
        for (uint8_t byte : publisher) {
            const char digit[] = {hex[byte >> 4], hex[byte & 15], 0}; out.print(digit);
        }
    }
#if ARDUINO_USB_CDC_ON_BOOT
    out.print(F(" LOCAL=1"));
    if (window && approval.peer && !approval.secure) out.print(F(" ARM_MODE=LOCAL"));
#endif
#endif
#endif
#ifdef ARDUINO_ARCH_ESP32
    if (window && approval.secure) out.print(F(" ARM_MODE=SECURE"));
#endif
    out.println("");
}
void poll(uint32_t now, bool connected) {
#ifdef ARDUINO_ARCH_ESP32
    if (rebooting) { if (now - rebootAt >= 350U) esp_restart(); return; }
    if (!armed) return;
    if (!connected || now - armedAt >= windowMs() || !sameLink()) {
        disarm(); return;
    }
    if (client.fd() < 0) {
        if (listener < 0) { disarm(); return; }
        sockaddr_in address{};
        socklen_t length = sizeof(address);
        const int fd = accept(listener, reinterpret_cast<sockaddr*>(&address), &length);
        if (fd < 0) return;
        const uint32_t peer = address.sin_addr.s_addr;
        if (address.sin_family != AF_INET || !peer || (approval.peer && peer != approval.peer) ||
            (peer & uint32_t(subnet)) != (uint32_t(local) & uint32_t(subnet)) || fcntl(fd, F_SETFL, O_NONBLOCK) < 0) {
            close(fd); return;
        }
        client = WiFiClient(fd);
        acceptedAt = activityAt = now;
    }
    if ((!client.connected() && !client.available()) || now - activityAt >= (admitted ? 6000U : 1500U) ||
        (!admitted && now - acceptedAt >= 4000U)) {
        respond("408 Request Timeout", "INCOMPLETE"); return;
    }
    if (!admitted && !processHeader(now)) return;
    if (!writing && !processPrefix(now)) return;
    const size_t remaining = request.size - received;
    const int got = client.read(block, remaining < sizeof(block) ? remaining : sizeof(block));
    if (got <= 0) return;
    received += static_cast<size_t>(got);
    activityAt = now;
    if (mbedtls_sha256_update(&sha, block, got) || esp_ota_write(handle, block, got) != ESP_OK) {
        respond("500 Internal Server Error", "OTA_WRITE"); return;
    }
    if (received != request.size) return;
    uint8_t digest[32];
    if (client.available() || mbedtls_sha256_finish(&sha, digest) || memcmp(digest, request.hash, sizeof(digest))) {
        respond("400 Bad Request", "LENGTH_OR_DIGEST"); return;
    }
    if (millis() - armedAt >= windowMs() || !inactiveSlot()) { disarm(); return; }
    mbedtls_sha256_free(&sha);
    writing = false; // esp_ota_end always releases its handle
    if (esp_ota_end(handle) != ESP_OK || millis() - armedAt >= windowMs() || !sameLink() ||
        esp_ota_set_boot_partition(destination) != ESP_OK) {
        respond("409 Conflict", "IMAGE_OR_SLOT"); return;
    }
    respond("200 OK", "UPDATE_ACCEPTED");
    disarm();
    rebooting = true;
    rebootAt = millis();
#else
    (void)now; (void)connected;
#endif
}
}
