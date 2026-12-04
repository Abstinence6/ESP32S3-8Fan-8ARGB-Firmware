#include <cassert>
#include <iostream>
#include <string>
#include "WebFaultReset.h"
#include "WebRequest.h"

using namespace webcontrol;

int main() {
    constexpr char host[]="192.0.2.10:8080";
    const std::string hostHeader=std::string("Host: ")+host+"\r\n";
    const std::string originHeader=std::string("Origin: http://")+host+"\r\n";
    const std::string localHeader="X-FanARGB-Local: 1\r\n";
    const std::string valid=hostHeader+originHeader+localHeader;
    const std::string confirmed="channel=1&confirm=1";
    Action action;
    const auto parse=[&](const std::string& req){return parseRequest(req.c_str(),req.size(),host,action);};
    const auto frame=[](const std::string& headers,const std::string& body){
        return "POST /api/fault/reset HTTP/1.1\r\n"+headers+"Content-Length: "+std::to_string(body.size())+"\r\n\r\n"+body;
    };
    const auto req=frame(valid,confirmed);
    assert(parse(req.substr(0,req.size()-1))==Request::Pending);
    assert(parse(req)==Request::FaultReset && action.channel==1);
    assert(parse(frame(valid,"channel=8&confirm=1"))==Request::FaultReset && action.channel==8);
    assert(parse(frame(hostHeader+localHeader,confirmed))==Request::Forbidden);
    assert(parse(frame(hostHeader+originHeader,confirmed))==Request::Forbidden);
    assert(parse(frame(originHeader+localHeader,confirmed))==Request::Forbidden);
    assert(parse(frame("Host: other.lan\r\n"+originHeader+localHeader,confirmed))==Request::Forbidden);
    for (const auto& origin:{"null","http://other.lan","https://192.0.2.10:8080","http://192.0.2.10:8080/","http://192.0.2.10:8081"}) {
        assert(parse(frame(hostHeader+localHeader+"Origin: "+origin+"\r\n",confirmed))==Request::Forbidden);
    }
    for(const auto& extra:{originHeader,hostHeader,localHeader,std::string("Content-Length: 19\r\n"),std::string("Transfer-Encoding: chunked\r\n")}) {
        assert(parse(frame(valid+extra,confirmed))==Request::Invalid);
    }
    for(const auto& body:{"channel=1&confirm=0","channel=0&confirm=1","channel=9&confirm=1","channel=01&confirm=1","channel=1","channel=1,2&confirm=1","channel=1&confirm=1&channel=2"}) {
        assert(parse(frame(valid,body))==Request::Invalid);
    }
    assert(parse(req+"x")==Request::Invalid);
    assert(parse("GET /api/fault/reset HTTP/1.1\r\n"+valid+"\r\n")==Request::Invalid);
    assert(!allowedTopic("fan/1/fault/reset"));

    auto& pins=pinmap::settings();
    assert(pins.begin() && pins.start(1));
    assert(pins.set(0,3,0,1) && pins.set(1,3,0,1) && pins.commit(1) && pins.begin());
    assert(!pinmap::fanEnabled(3));
    FanController fans;
    assert(fans.begin());
    CoolingController cooling(fans,Serial);
    assert(cooling.begin());
    const auto step=[&](){mock::currentMs+=1000;fans.update(mock::currentMs);cooling.update(mock::currentMs);};
    mock::pulse(pinmap::tachPin(0),40);
    mock::pulse(pinmap::tachPin(1),40);
    step();
    for(int i=0;i<35;++i)step();
    assert(cooling.faulted(0)&&cooling.faulted(1));
    assert(cooling.setManual(2,37)); // sensor failsafe may still apply 100%
    assert(fans.setPercent(2,37)); // sentinel: rejected reset cannot touch it
    assert(resetFanFault(fans,cooling,3)==FaultResetResult::NotFaulted);
    assert(fans.getPercent(2)==37);
    assert(resetFanFault(fans,cooling,4)==FaultResetResult::Unavailable);
    assert(resetFanFault(fans,cooling,0)==FaultResetResult::Unavailable);
    assert(resetFanFault(fans,cooling,9)==FaultResetResult::Unavailable);
    const uint8_t historical=cooling.faultCount();
    assert(historical>=2);

    assert(cooling.setMasterFansEnabled(false,mock::currentMs));
    assert(resetFanFault(fans,cooling,1)==FaultResetResult::Blocked);
    assert(cooling.faulted(0)&&cooling.faulted(1));
    assert(cooling.setMasterFansEnabled(true,mock::currentMs));

    cooling.setTemperature(0,950,mock::currentMs);
    assert(cooling.setManual(0,30));
    assert(parse(req)==Request::FaultReset);
    assert(resetFanFault(fans,cooling,action.channel)==FaultResetResult::Cleared);
    assert(!cooling.faulted(0)&&cooling.faulted(1));
    assert(cooling.appliedPwm(0)==100&&cooling.appliedPwm(1)==100);
    assert(cooling.mode(0)==CoolingController::Mode::Manual);
    assert(cooling.faultCount()==historical);
    assert(resetFanFault(fans,cooling,1)==FaultResetResult::NotFaulted);
    step();
    assert(cooling.appliedPwm(0)==100); // spin-up and independent thermal safeguards
    for(int i=0;i<35;++i)step();
    assert(cooling.faulted(0)&&cooling.faulted(1)); // original stall can latch again
    std::cout << "PASS: HTTP reset intent/origin guards; real controller cleared one latch, held 100%, kept history and re-latched\n";
}
