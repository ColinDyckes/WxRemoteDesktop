// Wx Remote Desktop 0.1.6 -- interactive Windows host, trusted LAN or VPN only.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include "../common/protocol.hpp"
#include "../common/diagnostics.hpp"
#include <mutex>
#include <atomic>
#include <thread>
#include <iostream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <set>
#include <string>
#include <cstring>
#include <memory>
#include <filesystem>
#include <fstream>
#include <codecvt>
#include <locale>
#include "config.hpp"
#include "displays.hpp"
#include "desktop.hpp"
#include "recovery.hpp"
#include "power.hpp"
#include <wincrypt.h>
#include "resource.h"

#pragma comment(lib,"ws2_32.lib")
#pragma comment(lib,"bcrypt.lib")
using namespace wxrd;
static_assert(power::continuous==static_cast<uint32_t>(ES_CONTINUOUS));
static_assert(power::displayRequired==static_cast<uint32_t>(ES_DISPLAY_REQUIRED));
static_assert(power::systemRequired==static_cast<uint32_t>(ES_SYSTEM_REQUIRED));
using Digest=std::array<uint8_t,32>;
struct Handle {
    HANDLE h=nullptr;
    ~Handle(){if(h && h!=INVALID_HANDLE_VALUE) CloseHandle(h);}
    Handle()=default;
    Handle(const Handle&)=delete; Handle& operator=(const Handle&)=delete;
};
struct Socket {
    SOCKET s=INVALID_SOCKET;
    ~Socket(){if(s!=INVALID_SOCKET)closesocket(s);}
};
bool sendAll(SOCKET s,const void* data,size_t n) {
    auto p=static_cast<const char*>(data);
    while(n){int m=send(s,p,int(std::min<size_t>(n,65536)),0);if(m<=0)return false;p+=m;n-=m;}return true;
}
bool readAll(SOCKET s,void* data,size_t n) {
    auto p=static_cast<char*>(data);
    while(n){int m=recv(s,p,int(std::min<size_t>(n,65536)),0);if(m<=0)return false;p+=m;n-=m;}return true;
}
bool random(Digest& d){return BCryptGenRandom(nullptr,d.data(),ULONG(d.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)>=0;}
std::string hex(const Digest& d) {
    std::ostringstream s;for(auto b:d)s<<std::hex<<std::setw(2)<<std::setfill('0')<<int(b);return s.str();
}
bool hmac(const std::string& password,const Digest& nonce,Digest& result) {
    BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
    DWORD len=0,got=0;
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,BCRYPT_ALG_HANDLE_HMAC_FLAG)<0)return false;
    bool ok=BCryptGetProperty(alg,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&len),sizeof(len),&got,0)>=0;
    Bytes storage(ok?len:0);
    if(ok)ok=BCryptCreateHash(alg,&hash,storage.data(),len,reinterpret_cast<PUCHAR>(const_cast<char*>(password.data())),ULONG(password.size()),0)>=0;
    if(ok)ok=BCryptHashData(hash,const_cast<PUCHAR>(nonce.data()),ULONG(nonce.size()),0)>=0;
    if(ok)ok=BCryptFinishHash(hash,result.data(),ULONG(result.size()),0)>=0;
    if(hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg,0);return ok;
}
const char* authenticate(SOCKET s,const std::string& token) {
    Digest nonce{},expected{},actual{};
    if(!random(nonce)||!hmac(token,nonce,expected))return "challenge generation failed";
    if(!sendAll(s,nonce.data(),nonce.size()))return "challenge send failed/disconnected";
    if(!readAll(s,actual.data(),actual.size()))return "response incomplete/disconnected";
    unsigned diff=0;for(size_t i=0;i<actual.size();++i)diff|=actual[i]^expected[i];
    return diff==0?nullptr:"HMAC mismatch";
}
bool extendedKey(WORD k){
    switch(k){case VK_RCONTROL:case VK_RMENU:case VK_INSERT:case VK_DELETE:case VK_HOME:case VK_END:
    case VK_PRIOR:case VK_NEXT:case VK_LEFT:case VK_RIGHT:case VK_UP:case VK_DOWN:case VK_DIVIDE:
    case VK_LWIN:case VK_RWIN:case VK_APPS:case VK_NUMLOCK:return true;default:return false;}
}
struct RemoteInput {
    RECT monitor;
    std::set<WORD> keys;
    std::set<DWORD> buttons;
    explicit RemoteInput(RECT r):monitor(r){}
    static void mouse(DWORD flags,LONG x=0,LONG y=0,DWORD data=0){
        INPUT in{};in.type=INPUT_MOUSE;in.mi.dx=x;in.mi.dy=y;in.mi.dwFlags=flags;in.mi.mouseData=data;
        SendInput(1,&in,sizeof(in));
    }
    static void key(WORD vk,bool down){
        INPUT in{};in.type=INPUT_KEYBOARD;in.ki.wVk=vk;
        in.ki.dwFlags=(down?0:KEYEVENTF_KEYUP)|(extendedKey(vk)?KEYEVENTF_EXTENDEDKEY:0);
        SendInput(1,&in,sizeof(in));
    }
    static void button(DWORD b,bool down){
        static const DWORD downs[]={0,MOUSEEVENTF_LEFTDOWN,MOUSEEVENTF_RIGHTDOWN,MOUSEEVENTF_MIDDLEDOWN,MOUSEEVENTF_XDOWN,MOUSEEVENTF_XDOWN};
        static const DWORD ups[]={0,MOUSEEVENTF_LEFTUP,MOUSEEVENTF_RIGHTUP,MOUSEEVENTF_MIDDLEUP,MOUSEEVENTF_XUP,MOUSEEVENTF_XUP};
        mouse(down?downs[b]:ups[b],0,0,b==4?XBUTTON1:b==5?XBUTTON2:0);
    }
    void release(){for(auto k:keys)key(k,false);keys.clear();for(auto b:buttons)button(b,false);buttons.clear();}
    ~RemoteInput(){release();}
    void handle(const Packet& p){
        auto type=get(p.data()),a=get(p.data()+4),b=get(p.data()+8);
        switch(type){
        case Move:{
            auto x=monitor.left+MulDiv(int(a),monitor.right-monitor.left-1,65535);
            auto y=monitor.top+MulDiv(int(b),monitor.bottom-monitor.top-1,65535);
            int vx=GetSystemMetrics(SM_XVIRTUALSCREEN),vy=GetSystemMetrics(SM_YVIRTUALSCREEN);
            int vw=GetSystemMetrics(SM_CXVIRTUALSCREEN),vh=GetSystemMetrics(SM_CYVIRTUALSCREEN);
            if(vw>1&&vh>1)mouse(MOUSEEVENTF_MOVE|MOUSEEVENTF_ABSOLUTE|MOUSEEVENTF_VIRTUALDESK,
                 MulDiv(x-vx,65535,vw-1),MulDiv(y-vy,65535,vh-1));
            break;}
        case Button:button(a,b!=0);if(b)buttons.insert(a);else buttons.erase(a);break;
        case Wheel:mouse(b?MOUSEEVENTF_HWHEEL:MOUSEEVENTF_WHEEL,0,0,a);break;
        case Key:key(WORD(a),b!=0);if(b)keys.insert(WORD(a));else keys.erase(WORD(a));break;
        case Text:{INPUT in[2]{};for(auto& i:in){i.type=INPUT_KEYBOARD;i.ki.wScan=WORD(a);i.ki.dwFlags=KEYEVENTF_UNICODE;}
            in[1].ki.dwFlags|=KEYEVENTF_KEYUP;SendInput(2,in,sizeof(INPUT));break;}
        case Release:release();break;
        }
    }
};
struct HostLog {
    std::mutex lock;std::ofstream file;
    explicit HostLog(const std::filesystem::path& path):file(path,std::ios::binary|std::ios::app){}
    void write(const std::string& line){
        std::lock_guard<std::mutex> guard(lock);
        SYSTEMTIME t{};GetSystemTime(&t);std::ostringstream out;
        out<<std::setfill('0')<<std::setw(4)<<t.wYear<<"-"<<std::setw(2)<<t.wMonth<<"-"<<std::setw(2)<<t.wDay
           <<"T"<<std::setw(2)<<t.wHour<<":"<<std::setw(2)<<t.wMinute<<":"<<std::setw(2)<<t.wSecond<<"."<<std::setw(3)<<t.wMilliseconds<<"Z "<<line;
        std::cout<<out.str()<<std::endl;
        if(file&&file.tellp()<std::streampos(16*1024*1024)){file<<out.str()<<'\n';file.flush();}
    }
};
struct EncoderProgress {
    std::atomic<uint64_t> frames{0},duplicates{0},drops{0};
    Stage reports;
    bool line(const std::string& text){uint64_t value=0;
        if(progressNumber(text,"frame",value)){frames=value;return true;}
        if(progressNumber(text,"dup_frames",value)){duplicates=value;return true;}
        if(progressNumber(text,"drop_frames",value)){drops=value;return true;}
        if(text.compare(0,9,"progress=")==0){reports.mark();return true;}
        // Ignore other machine-readable progress keys, log actual FFmpeg warnings/errors.
        static const char* keys[]={"fps","stream_0_0_q","bitrate","total_size","out_time_us","out_time_ms","out_time","speed"};
        for(auto key:keys)if(text.find(std::string(key)+"=")==0)return true;
        return false;
    }
};
static bool peerClosed(SOCKET client){
    fd_set readable;FD_ZERO(&readable);FD_SET(client,&readable);timeval wait{};
    int result=select(0,&readable,nullptr,nullptr,&wait);
    if(result==SOCKET_ERROR)return true;
    if(result>0){char byte;return recv(client,&byte,1,MSG_PEEK)<=0;}
    return false;
}
struct Encoder {
    Handle process, readPipe, job, errorPipe;
    std::thread stderrThread;
    EncoderProgress progress;
    HostLog* log=nullptr;
    std::atomic<recovery::CaptureFailure> captureFailure{recovery::CaptureFailure::none};
    ~Encoder(){finish();}
    void finish(){stop();if(job.h)TerminateJobObject(job.h,0);if(process.h)WaitForSingleObject(process.h,2000);if(stderrThread.joinable())stderrThread.join();}
    void errorLine(const std::string& line){
        if(line.empty()||progress.line(line))return;
        auto f=recovery::classify(line);
        if(f!=recovery::CaptureFailure::none){
            auto expected=recovery::CaptureFailure::none;
            captureFailure.compare_exchange_strong(expected,f);
        }
        if(log)log->write("FFmpeg: "+line);
    }
    void drainErrors(){
        std::array<char,2048> buffer{};DWORD n=0;std::string line;
        while(ReadFile(errorPipe.h,buffer.data(),DWORD(buffer.size()),&n,nullptr)&&n){
            for(DWORD i=0;i<n;++i){char c=buffer[i];if(c=='\n'||c=='\r'){
                    errorLine(line);line.clear();
                }else if(line.size()<4096)line+=c;}
        }
        errorLine(line);
    }

    bool start(const std::wstring& ffmpeg,const std::wstring& encoder,int fps,int mbps,int gop,unsigned adapter,unsigned output,HostLog& logger){
        log=&logger;
        if(!desktop::inspect().interactive){captureFailure=recovery::CaptureFailure::accessDenied;return false;}
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        Handle writePipe, errorWrite;
        if(!CreatePipe(&readPipe.h,&writePipe.h,&sa,0)) return false;
        if(!SetHandleInformation(readPipe.h,HANDLE_FLAG_INHERIT,0))return false;
        if(!CreatePipe(&errorPipe.h,&errorWrite.h,&sa,0)||!SetHandleInformation(errorPipe.h,HANDLE_FLAG_INHERIT,0))return false;
        // All commands are local arguments, never client-controlled. No shell.
        std::wstring filter=L"ddagrab=output_idx="+std::to_wstring(output)+L":framerate="+std::to_wstring(fps)+L":draw_mouse=1";
        std::wstring options;
        bool hevc=encoder.find(L"hevc_")==0;
        if(encoder==L"h264_nvenc"||encoder==L"hevc_nvenc")options=L" -preset p1 -tune ull -rc cbr -zerolatency 1";
        else if((encoder==L"h264_qsv"||encoder==L"hevc_qsv")){filter+=L",hwdownload,format=bgra,format=nv12";options=L" -preset veryfast -async_depth 1";}
        else if((encoder==L"h264_amf"||encoder==L"hevc_amf")){filter+=L",hwdownload,format=bgra,format=nv12";options=L" -usage ultralowlatency";}
        else if(encoder==L"libx264"){filter+=L",hwdownload,format=bgra,format=yuv420p";options=L" -preset ultrafast -tune zerolatency";}
        else return false;
        auto rate=std::to_wstring(mbps)+L"M";
        std::wstring command=L"\""+ffmpeg+L"\" -hide_banner -loglevel warning -nostdin -nostats -stats_period 1 -progress pipe:2 -init_hw_device d3d11va=wxcap:"+std::to_wstring(adapter)+L" -filter_hw_device wxcap -filter_complex "+filter+
            L" -an -c:v "+encoder+options+L" -b:v "+rate+L" -maxrate "+rate+L" -bufsize "+std::to_wstring(mbps*1000/fps*2)+L"k -g "+std::to_wstring(gop)+
            L" -bf 0 -bsf:v "+std::wstring(hevc?L"hevc_metadata":L"h264_metadata")+L"=aud=insert -flush_packets 1 -f "+(hevc?L"hevc":L"h264")+L" pipe:1";
        STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES;
        wchar_t targetDesktop[]=L"WinSta0\\Default";
        si.lpDesktop=targetDesktop;
        si.hStdOutput=writePipe.h;si.hStdError=errorWrite.h;si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
        PROCESS_INFORMATION pi{};
        job.h=CreateJobObjectW(nullptr,nullptr);
        if(!job.h)return false;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION ji{};ji.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!SetInformationJobObject(job.h,JobObjectExtendedLimitInformation,&ji,sizeof(ji)))return false;
        if(!CreateProcessW(ffmpeg.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED,nullptr,nullptr,&si,&pi))return false;
        process.h=pi.hProcess;Handle thread;thread.h=pi.hThread;
        if(!AssignProcessToJobObject(job.h,process.h)){TerminateProcess(process.h,1);return false;}
        ResumeThread(thread.h);
        CloseHandle(errorWrite.h);errorWrite.h=nullptr;
        stderrThread=std::thread(&Encoder::drainErrors,this);
        return true;
    }
    bool ready(SOCKET client){ // actual capture/encode output, not just advertised encoder support
        for(int i=0;i<200;++i){DWORD available=0;
            if(peerClosed(client))return false;
            if(!PeekNamedPipe(readPipe.h,nullptr,0,nullptr,&available,nullptr))return false;
            if(available)return true;
            if(WaitForSingleObject(process.h,50)!=WAIT_TIMEOUT)return false;
        }return false;
    }
    void stop(){if(process.h)TerminateProcess(process.h,0);}
};
static std::wstring utf16(const std::string& s){return std::wstring_convert<std::codecvt_utf8_utf16<wchar_t>>{}.from_bytes(s);}
static std::string utf8(const std::wstring& s){return std::wstring_convert<std::codecvt_utf8_utf16<wchar_t>>{}.to_bytes(s);}
static std::wstring protectToken(const std::string& token){
    DATA_BLOB in{DWORD(token.size()),reinterpret_cast<BYTE*>(const_cast<char*>(token.data()))},out{};
    if(!CryptProtectData(&in,L"Wx Remote Desktop pairing",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))throw std::runtime_error("Cannot protect pairing token");
    std::wostringstream h;for(DWORD i=0;i<out.cbData;++i)h<<std::hex<<std::setw(2)<<std::setfill(L'0')<<unsigned(out.pbData[i]);LocalFree(out.pbData);return h.str();
}
static std::string unprotectToken(const std::wstring& h){
    if(h.empty()||h.size()%2||h.find_first_not_of(L"0123456789abcdefABCDEF")!=std::wstring::npos)throw std::runtime_error("Invalid protected token");
    Bytes bytes;for(size_t i=0;i<h.size();i+=2)bytes.push_back(uint8_t(std::stoi(h.substr(i,2),nullptr,16)));
    DATA_BLOB in{DWORD(bytes.size()),bytes.data()},out{};
    if(!CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))throw std::runtime_error("Cannot decrypt pairing token");
    std::string token(reinterpret_cast<char*>(out.pbData),out.cbData);LocalFree(out.pbData);
    if(token.size()!=64||token.find_first_not_of("0123456789abcdef")!=std::string::npos)throw std::runtime_error("Invalid token");return token;
}
static bool allowedEncoder(const std::wstring& e){return e==L"auto"||e==L"h264_nvenc"||e==L"h264_qsv"||e==L"h264_amf"||e==L"libx264"||e==L"hevc_nvenc"||e==L"hevc_qsv"||e==L"hevc_amf";}
static std::wstring defaultAddress(){
    char name[256]{};if(gethostname(name,sizeof(name))!=0)return L"";
    addrinfo hints{},*addresses=nullptr;hints.ai_family=AF_INET;
    if(getaddrinfo(name,nullptr,&hints,&addresses))return L"";
    std::wstring ip;for(auto* a=addresses;a;a=a->ai_next){auto* s=reinterpret_cast<sockaddr_in*>(a->ai_addr);auto n=ntohl(s->sin_addr.s_addr);
        if((n>>24)==10||(n>>16)==0xc0a8||(n>>20)==0xac1||(n>>22)==0x191){wchar_t buf[64]{};InetNtopW(AF_INET,&s->sin_addr,buf,64);ip=buf;break;}}
    freeaddrinfo(addresses);return ip;
}
static int requestedRate(const config::Values& v){
    return v.at(L"fps")==L"auto" ? 0 : config::integer(v,L"fps",15,120);
}
struct DialogData{config::Values* v;std::string* token;const std::vector<displays::Display>* monitors;};
static INT_PTR CALLBACK settingsDialog(HWND h,UINT msg,WPARAM wp,LPARAM lp){
    auto* d=reinterpret_cast<DialogData*>(GetWindowLongPtrW(h,DWLP_USER));
    if(msg==WM_INITDIALOG){d=reinterpret_cast<DialogData*>(lp);SetWindowLongPtrW(h,DWLP_USER,reinterpret_cast<LONG_PTR>(d));
        for(auto f:std::initializer_list<std::pair<int,const wchar_t*>>{{IDC_IP,L"bindAddress"},{IDC_PORT,L"port"},{IDC_FFMPEG,L"ffmpegPath"},{IDC_FPS,L"fps"},{IDC_RATE,L"bitrateMbps"},{IDC_ENCODER,L"encoder"}})SetDlgItemTextW(h,f.first,d->v->at(f.second).c_str());
        SetDlgItemTextW(h,IDC_TOKEN,utf16(*d->token).c_str());
        auto selected=displays::select(*d->monitors,d->v->at(L"monitor"));
        for(size_t i=0;i<d->monitors->size();++i){
            auto& m=d->monitors->at(i);auto label=displays::label(m);
            if(!displays::supported(m))label+=L" (unsupported geometry)";
            SendDlgItemMessageW(h,IDC_MONITOR,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
            if(selected==&m)SendDlgItemMessageW(h,IDC_MONITOR,CB_SETCURSEL,i,0);
        }
        return TRUE;}
    if(msg==WM_COMMAND&&LOWORD(wp)==IDCANCEL){EndDialog(h,IDCANCEL);return TRUE;}
    if(msg==WM_COMMAND&&LOWORD(wp)==IDOK){
        auto copy=*d->v;wchar_t buf[4096]{};
        for(auto f:std::initializer_list<std::pair<int,const wchar_t*>>{{IDC_IP,L"bindAddress"},{IDC_PORT,L"port"},{IDC_FFMPEG,L"ffmpegPath"},{IDC_FPS,L"fps"},{IDC_RATE,L"bitrateMbps"},{IDC_ENCODER,L"encoder"}}){GetDlgItemTextW(h,f.first,buf,4096);copy[f.second]=buf;}
        try {config::integer(copy,L"port",1,65535);requestedRate(copy);config::integer(copy,L"bitrateMbps",5,150);
            auto index=SendDlgItemMessageW(h,IDC_MONITOR,CB_GETCURSEL,0,0);
            if(index==CB_ERR||size_t(index)>=d->monitors->size())throw std::runtime_error("Select monitor");
            auto& monitor=d->monitors->at(size_t(index));
            if(!displays::supported(monitor))throw std::runtime_error("Unsupported monitor resolution or rotation");
            displays::rate(monitor,requestedRate(copy));copy[L"monitor"]=monitor.device;
            IN_ADDR a{};if(InetPtonW(AF_INET,copy[L"bindAddress"].c_str(),&a)!=1||a.s_addr==INADDR_ANY||!allowedEncoder(copy[L"encoder"])||GetFileAttributesW(copy[L"ffmpegPath"].c_str())==INVALID_FILE_ATTRIBUTES)throw std::runtime_error("Invalid address, encoder or FFmpeg path");
            *d->v=copy;EndDialog(h,IDOK);
        }catch(...){MessageBoxW(h,L"Check monitor, local IPv4, port, FFmpeg path, encoder, FPS (auto or 15-120) and rate.",L"Invalid settings",MB_OK|MB_ICONWARNING);}return TRUE;}
    return FALSE;
}
// The supervisor never enumerates DXGI or opens the capture listener. A worker
// exit releases all of its Windows resources before the next worker starts.
static std::atomic<bool> supervisorStopping{false};
static BOOL WINAPI supervisorControl(DWORD event){
    if(event==CTRL_C_EVENT||event==CTRL_BREAK_EVENT){supervisorStopping=true;return TRUE;}
    return FALSE;
}
static int supervise(int argc,wchar_t** argv){
    wchar_t module[32768]{};
    auto len=GetModuleFileNameW(nullptr,module,DWORD(std::size(module)));
    if(!len||len>=std::size(module)||!SetConsoleCtrlHandler(supervisorControl,TRUE))return 1;
    recovery::RestartBudget budget;
    bool resume=false;
    while(!supervisorStopping){
        Handle job;job.h=CreateJobObjectW(nullptr,nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!job.h||!SetInformationJobObject(job.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits))){
            std::cerr<<"Cannot create host worker job: "<<GetLastError()<<"\n";return 1;
        }
        std::wstring command=recovery::quoteArgument(module)+(resume?L" --wx-worker-resume":L" --wx-worker");
        if(!resume)for(int i=1;i<argc;++i)command+=L" "+recovery::quoteArgument(argv[i]);
        STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
        if(!CreateProcessW(module,command.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED,nullptr,nullptr,&si,&pi)){
            std::cerr<<"Cannot start host worker: "<<GetLastError()<<"\n";return 1;
        }
        Handle worker,thread;worker.h=pi.hProcess;thread.h=pi.hThread;
        if(!AssignProcessToJobObject(job.h,worker.h)||ResumeThread(thread.h)==DWORD(-1)){
            auto error=GetLastError();TerminateProcess(worker.h,1);WaitForSingleObject(worker.h,INFINITE);
            std::cerr<<"Cannot supervise host worker: "<<error<<"\n";return 1;
        }
        DWORD code=1;
        for(;;){
            if(supervisorStopping)return 0; // job closes, killing worker and FFmpeg
            DWORD wait=WaitForSingleObject(worker.h,100);
            if(wait==WAIT_OBJECT_0){if(!GetExitCodeProcess(worker.h,&code))return 1;break;}
            if(wait!=WAIT_TIMEOUT)return 1;
        }
        if(code!=recovery::restartExitCode)return int(code);
        if(!budget.allow(monotonicMs())){
            std::cerr<<"Host recovery limit reached (3 restarts/minute). Restart manually after checking diagnostics.\n";
            return recovery::restartExitCode;
        }
        std::cout<<"Host worker exited after repeated DXGI access denial; restarting with saved settings.\n"<<std::flush;
        resume=true;
        // Avoid a busy restart loop; the client can reconnect to a fresh listener.
        for(int i=0;i<5&&!supervisorStopping;++i)Sleep(100);
    }
    return 0;
}
int wmain(int argc,wchar_t** argv) {
    bool worker=argc>1&&(std::wstring(argv[1])==L"--wx-worker"||std::wstring(argv[1])==L"--wx-worker-resume");
    bool resumeWorker=worker&&std::wstring(argv[1])==L"--wx-worker-resume",listArgument=false;
    for(int i=worker?2:1;i<argc;++i){
        std::wstring arg=argv[i];
        if(arg==L"--list-monitors")listArgument=true;
        else if(arg==L"--monitor"&&i+1<argc)++i;
    }
    if(!worker&&!listArgument)return supervise(argc,argv);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto monitors=displays::enumerate();
    bool listOnly=false;std::wstring monitorOverride;std::vector<std::wstring> positional;
    for(int i=worker?2:1;i<argc;++i){
        std::wstring arg=argv[i];
        if(arg==L"--list-monitors")listOnly=true;
        else if(arg==L"--monitor"&&i+1<argc)monitorOverride=argv[++i];
        else if(arg==L"--monitor"){std::cerr<<"Missing monitor number\n";return 2;}
        else positional.push_back(arg);
    }
    if(listOnly){
        for(auto& m:monitors)std::wcout<<displays::label(m)<<L" | adapter "<<m.adapter<<L" output "<<m.output<<L" | "<<m.device<<std::endl;
        return monitors.empty()?2:0;
    }
    if(monitors.empty()){std::cerr<<"No active DXGI monitors.\n";return 2;}
    WSADATA ws{};if(WSAStartup(MAKEWORD(2,2),&ws))return 1;
    wchar_t local[4096]{};if(!GetEnvironmentVariableW(L"LOCALAPPDATA",local,4096))return 1;
    auto dir=std::filesystem::path(local)/L"WxRemoteDesktop";auto path=dir/L"WxRemoteDesktopHost.json";
    config::Values v{{L"bindAddress",defaultAddress()},{L"port",L"48990"},{L"ffmpegPath",L"C:\\ffmpeg\\bin\\ffmpeg.exe"},{L"fps",L"auto"},{L"monitor",L"primary"},{L"bitrateMbps",L"63"},{L"encoder",L"auto"},{L"protectedToken",L""}};
    std::string token;int requested=0,mbps=63,listenPort=48990;
    try{
        std::filesystem::create_directories(dir);
        if(std::filesystem::exists(path)){std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("Cannot read config");
            std::string raw((std::istreambuf_iterator<char>(in)),{});if(raw.size()>65536)throw std::runtime_error("Config too large");
            auto saved=config::parse(utf16(raw));for(auto& kv:saved)v[kv.first]=kv.second;}
        if(v[L"protectedToken"].empty()){Digest secret{};if(!random(secret))return 1;token=hex(secret);v[L"protectedToken"]=protectToken(token);}
        else token=unprotectToken(v[L"protectedToken"]);
        if(!monitorOverride.empty())v[L"monitor"]=monitorOverride;
        if(!positional.empty()){
            if(positional.size()<2||positional.size()>6)throw std::runtime_error("Usage: host [--monitor N] <IPv4> <ffmpeg> [auto|fps] [Mbps] [encoder]");
            v[L"bindAddress"]=positional[0];v[L"ffmpegPath"]=positional[1];
            if(positional.size()>2)v[L"fps"]=positional[2];if(positional.size()>3)v[L"bitrateMbps"]=positional[3];if(positional.size()>4)v[L"encoder"]=positional[4];
            if(positional.size()>5&&positional[5]!=L"0")throw std::runtime_error("Use --monitor N instead of output index");
        } else if(monitorOverride.empty()&&!resumeWorker) {
            DialogData d{&v,&token,&monitors};
            if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_SETTINGS),nullptr,settingsDialog,reinterpret_cast<LPARAM>(&d))!=IDOK)return 0;
        }
        auto selected=displays::select(monitors,v[L"monitor"]);
        if(!selected||!displays::supported(*selected))throw std::runtime_error("Select an active landscape monitor, even dimensions up to 4096x2160");
        v[L"monitor"]=selected->device;
        requested=requestedRate(v);displays::rate(*selected,requested);
        mbps=config::integer(v,L"bitrateMbps",5,150);listenPort=config::integer(v,L"port",1,65535);
        if(!allowedEncoder(v[L"encoder"])||GetFileAttributesW(v[L"ffmpegPath"].c_str())==INVALID_FILE_ATTRIBUTES)throw std::runtime_error("Invalid encoder or FFmpeg path");
        IN_ADDR ip{};if(InetPtonW(AF_INET,v[L"bindAddress"].c_str(),&ip)!=1||ip.s_addr==INADDR_ANY)throw std::runtime_error("Explicit local interface IPv4 required");
        auto tmp=path;tmp+=L".tmp";{std::ofstream out(tmp,std::ios::binary|std::ios::trunc);out<<utf8(config::serialize(v));out.close();if(!out)throw std::runtime_error("Cannot save config");}
        if(!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Cannot replace config");
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";MessageBoxA(nullptr,e.what(),"Wx Remote Desktop",MB_OK|MB_ICONERROR);return 2;}
    auto encoder=v[L"encoder"];std::wstring lastEncoder;
    SYSTEMTIME stamp{};GetSystemTime(&stamp);std::wostringstream logName;
    logName<<L"WxRemoteDesktopHost_"<<std::setfill(L'0')<<std::setw(4)<<stamp.wYear<<std::setw(2)<<stamp.wMonth<<std::setw(2)<<stamp.wDay<<L"_"<<std::setw(2)<<stamp.wHour<<std::setw(2)<<stamp.wMinute<<std::setw(2)<<stamp.wSecond<<L"_"<<std::setw(3)<<stamp.wMilliseconds<<L".log";
    auto logDir=dir/L"logs";std::error_code logEc;std::filesystem::create_directories(logDir,logEc);
    HostLog log(logDir/logName.str());std::wcout<<L"Diagnostics: "<<(logDir/logName.str()).wstring()<<std::endl;
    log.write("Host 0.1.6 worker PID="+std::to_string(GetCurrentProcessId())+(resumeWorker?" restarted; target fps=":" started; target fps=")+(requested?std::to_string(requested):"auto")+" Mbps="+std::to_string(mbps)+" port="+std::to_string(listenPort));

    auto initial=displays::select(monitors,v[L"monitor"]);
    log.write("Selected "+utf8(displays::label(*initial)));
    Socket server;server.s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if(server.s==INVALID_SOCKET)return 1;
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(uint16_t(listenPort));
    if(InetPtonW(AF_INET,v[L"bindAddress"].c_str(),&addr.sin_addr)!=1||addr.sin_addr.s_addr==INADDR_ANY){std::cerr<<"Explicit local interface IPv4 address required.\n";return 2;}
    BOOL exclusive=TRUE;setsockopt(server.s,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<char*>(&exclusive),sizeof(exclusive));
    int bound=bind(server.s,reinterpret_cast<sockaddr*>(&addr),sizeof(addr));
    for(int i=0;resumeWorker&&bound&&WSAGetLastError()==WSAEADDRINUSE&&i<20;++i){
        Sleep(250);bound=bind(server.s,reinterpret_cast<sockaddr*>(&addr),sizeof(addr));
    }
    if(bound||listen(server.s,SOMAXCONN)){std::cerr<<"Bind/listen error "<<WSAGetLastError()<<"\n";return 1;}
    std::cout<<"Wx Remote Desktop 0.1.6 | "<<utf8(displays::label(*initial))<<" | effective "<<displays::rate(*initial,requested)<<" fps | port "<<listenPort
        <<"\nPersistent pairing token (enter on Android): "<<token<<"\nTrusted LAN or VPN only; stream and input are NOT encrypted by this protocol.\n"<<std::flush;
    uint64_t session=0;
    auto lastDesktop=desktop::inspect();
    log.write("Listener ready; "+desktop::describe(lastDesktop));
    for(;;){
        auto state=desktop::inspect();
        if(!(state==lastDesktop)){log.write("Desktop state changed; "+desktop::describe(state));lastDesktop=state;}
        fd_set pending;FD_ZERO(&pending);FD_SET(server.s,&pending);timeval poll{1,0};
        int ready=select(0,&pending,nullptr,nullptr,&poll);
        if(ready==0)continue;
        if(ready==SOCKET_ERROR){log.write("Listener select error "+std::to_string(WSAGetLastError()));break;}
        Socket client;client.s=accept(server.s,nullptr,nullptr);
        if(client.s==INVALID_SOCKET)break;
        DWORD timeout=5000;BOOL on=TRUE;
        setsockopt(client.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&timeout),sizeof(timeout));
        setsockopt(client.s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<char*>(&timeout),sizeof(timeout));
        setsockopt(client.s,IPPROTO_TCP,TCP_NODELAY,reinterpret_cast<char*>(&on),sizeof(on));
        if(auto reason=authenticate(client.s,token)){log.write(std::string("Handshake ended: ")+reason);continue;}
        uint8_t caps[4]{};if(!readAll(client.s,caps,4))continue;auto capabilities=get(caps);
        if(!(capabilities&avcCapability)||(capabilities&~(avcCapability|hevcCapability)))continue;
        log.write("Authenticated client accepted; session "+std::to_string(++session));
        // Only a successfully authenticated, protocol-compatible client may
        // wake the display. The scope includes all probe and streaming exits.
        power::SessionRequest powerRequest(
            [](uint32_t flags){return static_cast<uint32_t>(SetThreadExecutionState(static_cast<EXECUTION_STATE>(flags)));},
            [&log](const char* message){log.write(message);});
        if(powerRequest.request()){
            // Give the GPU/display topology time to settle before querying DXGI.
            for(int waited=0;waited<power::initialWakeDelayMs&&!peerClosed(client.s);waited+=100)Sleep(100);
        }
        if(peerClosed(client.s))continue;
        std::vector<std::wstring> choices;
        if(encoder!=L"auto" && (encoder.find(L"hevc_")!=0||(capabilities&hevcCapability)))choices.push_back(encoder);
        if(capabilities&hevcCapability && encoder==L"auto")choices.insert(choices.end(),{L"hevc_qsv",L"hevc_nvenc",L"hevc_amf"});
        if(encoder==L"auto"||encoder.find(L"hevc_")==0)choices.insert(choices.end(),{L"h264_qsv",L"h264_nvenc",L"h264_amf",L"libx264"});
        if(encoder==L"auto"&&!lastEncoder.empty()&&lastEncoder!=L"libx264"){
            auto hit=std::find(choices.begin(),choices.end(),lastEncoder);
            if(hit!=choices.end())std::rotate(choices.begin(),hit,hit+1);
        }
        std::unique_ptr<Encoder> selected;std::wstring actual;
        displays::Display display;int fps=0;
        recovery::StartupDenials denials;
        for(int attempt=0;attempt<recovery::startupAttempts&&!peerClosed(client.s);++attempt){
            // Check the actual input desktop; never capture a secure desktop.
            auto began=monotonicMs();
            auto ds=desktop::inspect();
            while(!ds.interactive&&monotonicMs()-began<recovery::desktopWaitMs&&!peerClosed(client.s)){
                Sleep(200);ds=desktop::inspect();
            }
            log.write("Capture startup attempt "+std::to_string(attempt+1)+"; "+desktop::describe(ds));
            if(!ds.interactive||peerClosed(client.s))break;
            auto current=displays::enumerate();auto found=displays::select(current,v[L"monitor"]);
            if(!found||!displays::supported(*found)){
                denials.record(recovery::CaptureFailure::none,false);
                log.write("Selected monitor unavailable or unsupported");
            }else{
                display=*found;
                try{fps=displays::rate(display,requested);}catch(const std::exception& e){log.write(e.what());break;}
                log.write("Capture "+utf8(displays::label(display))+" adapter="+std::to_string(display.adapter)+
                    " output="+std::to_string(display.output)+" effective="+std::to_string(fps));
                bool captureProblem=false;
                for(auto& choice:choices){
                    if(peerClosed(client.s))break;
                    log.write("Trying "+utf8(choice));
                    auto candidate=std::make_unique<Encoder>();
                    bool launched=candidate->start(v[L"ffmpegPath"],choice,fps,mbps,fps,display.adapter,display.output,log);
                    if(launched&&candidate->ready(client.s)){
                        auto check=displays::enumerate();auto unchanged=displays::select(check,display.device);
                        if(desktop::inspect().interactive&&unchanged&&displays::same(display,*unchanged)){
                            actual=choice;selected=std::move(candidate);break;
                        }
                        log.write("Desktop/display changed during encoder startup");
                        captureProblem=true;
                    }
                    candidate->finish();
                    auto failure=candidate->captureFailure.load();
                    denials.record(launched?failure:recovery::CaptureFailure::none,desktop::inspect().interactive);
                    if(failure!=recovery::CaptureFailure::none){
                        log.write(std::string("Capture failed: ")+recovery::description(failure));
                        captureProblem=true;
                    }
                    if(captureProblem)break; // changing codec cannot repair a lost desktop
                    log.write("Encoder probe failed: "+utf8(choice));
                }
                if(selected)break;
                if(!captureProblem){log.write("No usable encoder or client disconnected");break;}
            }
            if(attempt+1<recovery::startupAttempts&&!peerClosed(client.s)){
                log.write("Recreating capture after transient failure");
                powerRequest.request(); // Reassert wake before the retry delay.
                for(int waited=0;waited<recovery::retryDelayMs&&!peerClosed(client.s);waited+=100)Sleep(100);
            }
        }
        if(!selected){
            if(denials.restart()&&desktop::inspect().interactive){
                log.write("Persistent interactive DXGI access denial; recycling host worker");
                linger abortive{1,0};
                setsockopt(client.s,SOL_SOCKET,SO_LINGER,reinterpret_cast<char*>(&abortive),sizeof(abortive));
                return recovery::restartExitCode; // unwind power, client, listener, log before supervisor restarts
            }
            log.write("Capture unavailable; closing this client, listener remains ready for reconnect");continue;
        }
        lastEncoder=actual;auto& enc=*selected;bool hevc=actual.find(L"hevc_")==0;log.write("Selected "+utf8(actual));
        RECT rect=display.rect;int width=rect.right-rect.left,height=rect.bottom-rect.top;
        auto hdr=packet(hevc?hevcMagic:magic,width,height,fps);
        if(!sendAll(client.s,hdr.data(),hdr.size())){enc.stop();continue;}
        timeout=0;setsockopt(client.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&timeout),sizeof(timeout));
        std::atomic<bool> live{true};
        Stage pipeBytes,encoded,sent,sentBytes,inputs;
        std::atomic<int64_t> sendStarted{0},maxSendMs{0};
        std::atomic<uint64_t> slowSends{0};
        std::atomic<int> sendError{0};
        auto startTime=monotonicMs();
        std::thread monitor([&]{
            uint64_t lastEncoded=0,lastSent=0,lastBytes=0,lastFfmpeg=0;int64_t lastTime=startTime;
            while(live){
                for(int tick=0;tick<10&&live;++tick)Sleep(100);
                if(!live)break;
                auto ds=desktop::inspect();
                if(!ds.interactive){
                    log.write("Desktop unavailable; stopping session for safe reconnect; "+desktop::describe(ds));
                    live=false;shutdown(client.s,SD_BOTH);enc.stop();break;
                }
                auto active=displays::enumerate();auto same=displays::select(active,display.device);
                if(!same||!displays::same(display,*same)){
                    log.write("Selected display changed; stopping session for safe reconnect");
                    live=false;shutdown(client.s,SD_BOTH);enc.stop();break;
                }
                auto now=monotonicMs();auto elapsed=std::max<int64_t>(1,now-lastTime);
                auto failure=enc.captureFailure.load();
                const char* recoveryReason=nullptr;
                if(failure!=recovery::CaptureFailure::none)recoveryReason=recovery::description(failure);
                else if(recovery::stall(now-startTime,pipeBytes.age(now)))recoveryReason="encoder pipe stalled";
                else if(recovery::stall(now-startTime,encoded.age(now)))recoveryReason="access-unit parser stalled";
                else if(recovery::stall(now-startTime,sent.age(now)))recoveryReason="video send stalled";
                if(recoveryReason){
                    log.write(std::string("Recovery watchdog: ")+recoveryReason+"; ending session for fresh reconnect");
                    live=false;shutdown(client.s,SD_BOTH);enc.stop();break;
                }
                auto en=encoded.count.load(),tx=sent.count.load(),b=sentBytes.count.load(),ff=enc.progress.frames.load();
                auto rate=[&](uint64_t v,uint64_t old){return double(v>=old?v-old:v)*1000.0/double(elapsed);};
                std::ostringstream msg;msg<<std::fixed<<std::setprecision(1)
                    <<"session="<<session<<" encoder="<<utf8(actual)<<" ffmpeg output fps="<<rate(ff,lastFfmpeg)
                    <<" parsed AU fps="<<rate(en,lastEncoded)<<" sent fps="<<rate(tx,lastSent)<<" Mbps="<<rate(b,lastBytes)*8/1000000.0
                    <<" totals ffmpeg/parsed/sent="<<ff<<"/"<<en<<"/"<<tx
                    <<" dup="<<enc.progress.duplicates.load()<<" drop="<<enc.progress.drops.load()
                    <<" age ms progress/pipe/AU/send/input="<<enc.progress.reports.age(now)<<"/"<<pipeBytes.age(now)<<"/"<<encoded.age(now)<<"/"<<sent.age(now)<<"/"<<inputs.age(now)
                    <<" input packets="<<inputs.count.load()<<" slow sends="<<slowSends.load()<<" max send ms="<<maxSendMs.load()
                    <<" send pending ms="<<(sendStarted.load()?std::max<int64_t>(0,now-sendStarted.load()):0)<<" send error="<<sendError.load();
                if(now-startTime>=2000){
                    auto old=[](int64_t age){return age<0||age>=2000;};
                    if(sendStarted.load()&&now-sendStarted.load()>=2000)msg<<" STALL: TCP send";
                    else if(old(pipeBytes.age(now)))msg<<" STALL: no encoder pipe output";
                    else if(old(encoded.age(now)))msg<<" STALL: access-unit parser";
                    else if(old(sent.age(now)))msg<<" STALL: no complete sends";
                }
                log.write(msg.str());lastTime=now;lastEncoded=en;lastSent=tx;lastBytes=b;lastFfmpeg=ff;
            }
        });
        std::thread input([&]{
            RemoteInput receiver(rect);Packet msg{};
            while(live&&readAll(client.s,msg.data(),msg.size())&&validInput(msg)){
                if(!live)break;inputs.mark();receiver.handle(msg);
            }
            live=false;shutdown(client.s,SD_BOTH);enc.stop();
        });
        AccessUnits parser(hevc);std::array<uint8_t,65536> bytes{};DWORD n=0;
        while(live&&ReadFile(enc.readPipe.h,bytes.data(),DWORD(bytes.size()),&n,nullptr)&&n){
            pipeBytes.mark(n);
            if(!parser.feed(bytes.data(),n,[&](const uint8_t* p,size_t len){
                uint8_t lenBytes[4];put(lenBytes,uint32_t(len));
                encoded.mark();auto began=monotonicMs();sendStarted=began;
                bool ok=len && sendAll(client.s,lenBytes,4) && sendAll(client.s,p,len);
                if(!ok)sendError=WSAGetLastError();
                auto duration=monotonicMs()-began;sendStarted=0;
                if(duration>maxSendMs.load())maxSendMs=duration;
                if(duration>=100)++slowSends;
                if(ok){sent.mark();sentBytes.mark(len+4);}
                return ok;
            }))break;
        }
        live=false;shutdown(client.s,SD_BOTH);enc.stop();input.join();monitor.join();enc.finish();
        auto failure=enc.captureFailure.load();
        if(failure!=recovery::CaptureFailure::none)log.write(std::string("Session capture ended: ")+recovery::description(failure));
        log.write("Disconnected. Input released. Session "+std::to_string(session));
    }
    return 0;
}
