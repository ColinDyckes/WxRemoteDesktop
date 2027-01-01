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
    std::cout<<"Host capture error classification and watchdog timeout tests passed\n";
}
