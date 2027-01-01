#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>

namespace recovery {
enum class CaptureFailure { none, accessDenied, accessLost, otherCapture };
inline CaptureFailure classify(std::string line) {
    std::transform(line.begin(),line.end(),line.begin(),[](unsigned char c){return char(std::tolower(c));});
    if(line.find("ddagrab")==std::string::npos)return CaptureFailure::none;
    if(line.find("access denied")!=std::string::npos||line.find("80070005")!=std::string::npos)
        return CaptureFailure::accessDenied;
    if(line.find("887a0026")!=std::string::npos||line.find("access lost")!=std::string::npos)
        return CaptureFailure::accessLost;
    if(line.find("acquirenextframe failed")!=std::string::npos||line.find("desktop duplication")!=std::string::npos)
        return CaptureFailure::otherCapture;
    return CaptureFailure::none;
}
inline const char* description(CaptureFailure f) {
    switch(f){
    case CaptureFailure::accessDenied:return "desktop duplication access denied";
    case CaptureFailure::accessLost:return "desktop duplication access lost";
    case CaptureFailure::otherCapture:return "desktop capture failure";
    default:return "no classified capture failure";
    }
}
constexpr int startupAttempts=2;
constexpr int retryDelayMs=1000;
constexpr int desktopWaitMs=3000;
constexpr int64_t stallMs=10000;
inline bool stall(int64_t elapsed,int64_t age) {
    return elapsed>=stallMs&&(age<0||age>=stallMs);
}
}
