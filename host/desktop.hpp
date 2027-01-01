#pragma once
#include <windows.h>
#include <string>

namespace desktop {
struct State {
    DWORD session=0xffffffff;
    DWORD console=0xffffffff;
    DWORD error=0;
    bool interactive=false;
    bool operator==(const State& o) const {
        return session==o.session&&console==o.console&&error==o.error&&interactive==o.interactive;
    }
};
inline bool name(HANDLE handle,std::wstring& result,DWORD& error) {
    if(!handle){error=GetLastError();return false;}
    wchar_t buf[256]{};
    DWORD required=0;
    if(!GetUserObjectInformationW(handle,UOI_NAME,buf,sizeof(buf),&required)){
        error=GetLastError();return false;
    }
    result=buf;return true;
}
// Never switch desktops, capture Winlogon/UAC, or elevate. Query only.
inline State inspect() {
    State s;
    if(!ProcessIdToSessionId(GetCurrentProcessId(),&s.session)){
        s.error=GetLastError();return s;
    }
    s.console=WTSGetActiveConsoleSessionId();
    std::wstring station,thread,input;
    if(!name(GetProcessWindowStation(),station,s.error)||
       !name(GetThreadDesktop(GetCurrentThreadId()),thread,s.error))return s;
    HDESK d=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
    if(!d){s.error=GetLastError();return s;}
    bool ok=name(d,input,s.error);
    CloseDesktop(d);
    s.interactive=ok&&_wcsicmp(station.c_str(),L"WinSta0")==0&&
        _wcsicmp(thread.c_str(),L"Default")==0&&_wcsicmp(input.c_str(),L"Default")==0;
    return s;
}
inline std::string describe(const State& s) {
    return std::string("desktop=")+(s.interactive?"interactive Default":"unavailable/non-default")+
        " process session="+std::to_string(s.session)+" console session="+std::to_string(s.console)+
        " query error="+std::to_string(s.error);
}
}
