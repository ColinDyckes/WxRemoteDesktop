#include "../host/recovery.hpp"
#include <iostream>
int main(){
    using namespace recovery;
    if(classify("[Parsed_ddagrab_0 @ 000] AcquireNextFrame failed: 887a0026")!=CaptureFailure::accessLost)return 1;
    if(classify("[Parsed_ddagrab_0 @ 000] Desktop duplication access denied")!=CaptureFailure::accessDenied)return 2;
    if(classify("[Parsed_ddagrab_0] AcquireNextFrame failed: 887A0005")!=CaptureFailure::otherCapture)return 3;
    if(classify("[h264_qsv] Could not open encoder before EOF")!=CaptureFailure::none)return 4;
    if(classify("[Parsed_ddagrab_0] EOF timestamp not reliable")!=CaptureFailure::none)return 5;
    if(stall(stallMs-1,-1)||!stall(stallMs,-1)||stall(stallMs,stallMs-1)||!stall(stallMs,stallMs))return 6;
    if(startupAttempts!=2||retryDelayMs<=0||desktopWaitMs<retryDelayMs)return 7;
    StartupDenials d;
    d.record(CaptureFailure::accessDenied,true);if(d.restart())return 8;
    d.record(CaptureFailure::accessLost,true);if(d.restart())return 9;
    d.record(CaptureFailure::accessDenied,true);d.record(CaptureFailure::accessDenied,false);if(d.restart())return 10;
    d.record(CaptureFailure::accessDenied,true);if(d.restart())return 11;
    d.record(CaptureFailure::accessDenied,true);if(!d.restart())return 12;
    RestartBudget b;
    if(!b.allow(0)||!b.allow(1)||!b.allow(2)||b.allow(3)||b.allow(59999)||!b.allow(60000)||b.allow(60000))return 13;
    if(quoteArgument(L"")!=L"\"\""||quoteArgument(L"C:\\Program Files\\ffmpeg.exe")!=L"\"C:\\Program Files\\ffmpeg.exe\"")return 14;
    if(quoteArgument(L"C:\\")!=L"\"C:\\\\\"")return 15;
    std::cout<<"Host capture error classification and watchdog timeout tests passed\n";
}
