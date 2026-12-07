#include <cassert>
#include "../../src/Light/C6PowerPulse.h"
struct Fake { bool high=false; bool fail=false; unsigned ms=0; };
static bool arm(uint32_t ms, void* p) { auto& f=*static_cast<Fake*>(p); f.ms=ms; return !f.fail; }
static void drive(bool high, void* p) { static_cast<Fake*>(p)->high=high; }
int main() {
    Fake f; lightpower::Pulse p(arm, drive, &f);
    assert(p.start(false, false)==lightpower::PulseResult::Unavailable && !f.high);
    f.fail=true; assert(p.start(true, false)==lightpower::PulseResult::TimerFailed && !f.high);
    f.fail=false; assert(p.start(true, false)==lightpower::PulseResult::Started && f.high && f.ms==500);
    assert(p.start(true, true)==lightpower::PulseResult::Busy && f.ms==500);
    p.release(); assert(!f.high && !p.active());
    assert(p.start(true, true)==lightpower::PulseResult::Started && f.high && f.ms==2000);
    p.release(); assert(!f.high && !p.active());
}
