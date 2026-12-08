#include <Arduino.h>
#include <Preferences.h>
#include "C6LanAuth.h"
#include <cassert>
#include <cstring>
#include <string>

static std::string console(std::string line) {
    Serial.out.clear(); char* args = nullptr;
    const char* command = strtok_r(line.data()," ",&args);
    assert(lightlan::authConsole(command,args,Serial)); return Serial.out;
}
int main() {
    using namespace lightlan;
    Preferences::reset(); authBegin();
    assert(!authPaired() && !strcmp(authKeyId(),"-"));
    assert(console("LANAUTH?") == "LANAUTH V=1 PAIRED=0 KEY_ID=-\n");
    const auto writes = Preferences::writeCount();
    assert(console("LANAUTH SET " + std::string(64,'0')) == "ERR LANAUTH arguments\n");
    assert(console("LANAUTH SET " + std::string(64,'G')) == "ERR LANAUTH arguments\n");
    assert(Preferences::writeCount() == writes);
    assert(console("LANAUTH SET " + std::string(64,'1')) == "OK LANAUTH KEY_ID=02d449a31fbb267c\n");
    assert(authPaired());
    const auto generation = authGeneration();
    Preferences::failNextWrite();
    assert(console("LANAUTH SET " + std::string(64,'2')) == "ERR LANAUTH NVS\n");
    assert(authGeneration() == generation && !strcmp(authKeyId(),"02d449a31fbb267c"));
    authBegin(); assert(authPaired() && !strcmp(authKeyId(),"02d449a31fbb267c"));
    SecureSession session; char reply[256]; size_t count = 0;
    assert(!session.start("02a1b203dcfe","bad",reply,sizeof(reply),count));
    assert(session.start("02a1b203dcfe","00112233445566778899aabbccddeeff",reply,sizeof(reply),count));
    assert(std::string(reply,count).find("LANSEC READY V=1 DEVICE_ID=02a1b203dcfe KEY_ID=02d449a31fbb267c CLIENT=00112233445566778899aabbccddeeff DEVICE=") == 0);
    assert(!session.confirmed() && !session.start("02a1b203dcfe","00112233445566778899aabbccddeeff",reply,sizeof(reply),count));
    session.reset(); assert(!session.started());
    Preferences corrupt; assert(corrupt.begin("light-c6-auth",false));
    uint8_t bad[40] = {}; assert(corrupt.putBytes("key",bad,sizeof(bad)) == sizeof(bad));
    authBegin(); assert(authPaired() && !strcmp(authKeyId(),"-"));
    assert(!session.start("02a1b203dcfe","00112233445566778899aabbccddeeff",reply,sizeof(reply),count));
    assert(console("LANAUTH CLEAR") == "OK LANAUTH_CLEARED\n");
    authBegin(); assert(!authPaired());
    assert(console("LANAUTH SET " + std::string(64,'1')).rfind("OK ",0) == 0);
    Preferences::failNextOpen(); authBegin();
    assert(authPaired() && !strcmp(authKeyId(),"-"));
    assert(console("LANAUTH CLEAR") == "ERR LANAUTH NVS\n");
}
