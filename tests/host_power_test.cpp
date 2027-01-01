#include "../host/power.hpp"
#include <iostream>
#include <vector>
#include <string>
int main(){
    using namespace power;
    std::vector<uint32_t> calls;
    std::vector<std::string> messages;
    auto log=[&](const char* message){messages.emplace_back(message);};
    // No request until explicitly authenticated by the caller.
    {SessionRequest idle([&](uint32_t flags){calls.push_back(flags);return continuous;},log);}
    if(!calls.empty()||!messages.empty())return 1;
    // Normal startup, retry, then release. A refresh must not replace the
    // original saved state with our own acquired flags.
    {
        SessionRequest request([&](uint32_t flags){
            calls.push_back(flags);
            return calls.size()==1?continuous:sessionFlags;
        },log);
        if(!request.request()||!request.request())return 2;
    }
    if(calls!=std::vector<uint32_t>{sessionFlags,sessionFlags,continuous})return 3;
    if(messages.size()!=3||messages.back().find("released")==std::string::npos)return 4;
    calls.clear();messages.clear();
    // Initialization failure never clears a request we did not acquire.
    {SessionRequest request([&](uint32_t flags){calls.push_back(flags);return 0u;},log);
        if(request.request())return 5;}
    if(calls!=std::vector<uint32_t>{sessionFlags}||messages.size()!=1)return 6;
    calls.clear();messages.clear();
    // Preserve a pre-existing caller state; cleanup still happens after a
    // failed refresh (equivalent to an early return from capture startup).
    {
        SessionRequest request([&](uint32_t flags){
            calls.push_back(flags);
            return calls.size()==1?continuous|systemRequired:calls.size()==2?0u:sessionFlags;
        },log);
        if(!request.request()||request.request())return 7;
    }
    if(calls!=std::vector<uint32_t>{sessionFlags,sessionFlags,continuous|systemRequired})return 8;
    calls.clear();messages.clear();
    // A failed initial call can acquire successfully on retry and restore.
    {
        SessionRequest request([&](uint32_t flags){calls.push_back(flags);return calls.size()==1?0u:continuous;},log);
        if(request.request()||!request.request())return 9;
    }
    if(calls!=std::vector<uint32_t>{sessionFlags,sessionFlags,continuous})return 10;
    calls.clear();messages.clear();
    {SessionRequest request([&](uint32_t flags){calls.push_back(flags);return calls.size()==1?continuous:0u;},log);
        if(!request.request())return 11;}
    if(messages.back().find("restoring thread execution state failed")==std::string::npos)return 12;
    std::cout<<"Session power-request acquisition, retry and restoration tests passed\n";
}
