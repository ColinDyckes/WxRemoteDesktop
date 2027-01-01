#pragma once
#include <cstdint>
#include <functional>
#include <utility>

namespace power {
// Values of Win32 EXECUTION_STATE flags, checked against the SDK in main.cpp.
constexpr uint32_t continuous=0x80000000u;
constexpr uint32_t displayRequired=0x2u;
constexpr uint32_t systemRequired=0x1u;
constexpr uint32_t sessionFlags=continuous|displayRequired|systemRequired;
constexpr int initialWakeDelayMs=500;

// Instantiate, request and destroy on the same listener thread. No request is
// made merely by constructing the guard. Restore the initial state even if
// subsequent wake requests fail or startup exits early.
class SessionRequest {
    using Apply=std::function<uint32_t(uint32_t)>;
    using Log=std::function<void(const char*)>;
    Apply apply_;
    Log log_;
    uint32_t previous_=0;
public:
    SessionRequest(Apply apply,Log log):apply_(std::move(apply)),log_(std::move(log)){}
    SessionRequest(const SessionRequest&)=delete;
    SessionRequest& operator=(const SessionRequest&)=delete;
    bool request(){
        auto result=apply_(sessionFlags);
        if(result){
            if(!previous_)previous_=result;
            log_("Power: display wake/keep-awake request accepted (physical display state not confirmed)");
            return true;
        }
        log_("Power: SetThreadExecutionState request failed; capture will still be attempted");
        return false;
    }
    ~SessionRequest() noexcept {
        if(!previous_)return;
        try{
            auto result=apply_(previous_|continuous);
            log_(result?"Power: session request released; prior idle policy restored":
                        "Power: restoring thread execution state failed");
        }catch(...){}
    }
};
}
