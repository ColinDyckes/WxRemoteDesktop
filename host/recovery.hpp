#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <array>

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
// Only consecutive, confirmed access denials on the normal interactive
// desktop warrant recycling the entire worker, not ordinary encoder errors.
constexpr int restartExitCode=73;
struct StartupDenials {
    int count=0;
    void record(CaptureFailure failure,bool interactive) {
        count=(failure==CaptureFailure::accessDenied&&interactive)?count+1:0;
    }
    bool restart() const {return count>=startupAttempts;}
};
// Always quote one argv element according to Windows CRT rules. Backslashes
// before quotes and the closing delimiter need doubling.
inline std::wstring quoteArgument(const std::wstring& arg) {
    std::wstring result=L"\"";size_t slashes=0;
    for(wchar_t ch:arg){
        if(ch==L'\\'){++slashes;continue;}
        result.append(ch==L'\"'?slashes*2+1:slashes,L'\\');
        slashes=0;result+=ch;
    }
    result.append(slashes*2,L'\\');result+=L'\"';return result;
}
struct RestartBudget {
    static constexpr int64_t windowMs=60000;
    static constexpr unsigned maximum=3;
    std::array<int64_t,maximum> times{};
    unsigned count=0;
    bool allow(int64_t now) {
        unsigned kept=0;
        for(unsigned i=0;i<count;++i)if(now-times[i]<windowMs)times[kept++]=times[i];
        count=kept;
        if(count==maximum)return false;
        times[count++]=now;return true;
    }
};
constexpr int desktopWaitMs=3000;
constexpr int64_t stallMs=10000;
inline bool stall(int64_t elapsed,int64_t age) {
    return elapsed>=stallMs&&(age<0||age>=stallMs);
}
}
