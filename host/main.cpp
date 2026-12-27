// Wx Remote Desktop 0.1.0 -- interactive Windows host, trusted LAN or VPN only.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include "../common/protocol.hpp"
#include <atomic>
#include <thread>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <set>
#include <string>
#include <cstring>
#include <memory>

#pragma comment(lib,"ws2_32.lib")
#pragma comment(lib,"bcrypt.lib")
using namespace wxrd;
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
bool authenticate(SOCKET s,const std::string& token) {
    Digest nonce{},expected{},actual{};
    if(!random(nonce)||!hmac(token,nonce,expected)||!sendAll(s,nonce.data(),nonce.size())||!readAll(s,actual.data(),actual.size()))return false;
    unsigned diff=0;for(size_t i=0;i<actual.size();++i)diff|=actual[i]^expected[i];
    return diff==0;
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
struct Encoder {
    Handle process, readPipe, job;
    bool start(const std::wstring& ffmpeg,const std::wstring& encoder,int fps,int mbps,int gop,int output){
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        Handle writePipe;
        if(!CreatePipe(&readPipe.h,&writePipe.h,&sa,0)) return false;
        if(!SetHandleInformation(readPipe.h,HANDLE_FLAG_INHERIT,0))return false;
        // All commands are local arguments, never client-controlled. No shell.
        std::wstring filter=L"ddagrab=output_idx="+std::to_wstring(output)+L":framerate="+std::to_wstring(fps)+L":draw_mouse=1";
        std::wstring options;
        if(encoder==L"h264_nvenc")options=L" -preset p1 -tune ull -rc cbr -zerolatency 1";
        else if(encoder==L"h264_qsv"){filter+=L",hwdownload,format=bgra,format=nv12";options=L" -preset veryfast -async_depth 1";}
        else if(encoder==L"h264_amf"){filter+=L",hwdownload,format=bgra,format=nv12";options=L" -usage ultralowlatency";}
        else if(encoder==L"libx264"){filter+=L",hwdownload,format=bgra,format=yuv420p";options=L" -preset ultrafast -tune zerolatency";}
        else return false;
        auto rate=std::to_wstring(mbps)+L"M";
        std::wstring command=L"\""+ffmpeg+L"\" -hide_banner -loglevel warning -nostdin -filter_complex "+filter+
            L" -an -c:v "+encoder+options+L" -b:v "+rate+L" -maxrate "+rate+L" -bufsize "+std::to_wstring(mbps*1000/fps*2)+L"k -g "+std::to_wstring(gop)+
            L" -bf 0 -bsf:v h264_metadata=aud=insert -flush_packets 1 -f h264 pipe:1";
        STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES;
        si.hStdOutput=writePipe.h;si.hStdError=GetStdHandle(STD_ERROR_HANDLE);si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
        PROCESS_INFORMATION pi{};
        job.h=CreateJobObjectW(nullptr,nullptr);
        if(!job.h)return false;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION ji{};ji.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if(!SetInformationJobObject(job.h,JobObjectExtendedLimitInformation,&ji,sizeof(ji)))return false;
        if(!CreateProcessW(ffmpeg.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED,nullptr,nullptr,&si,&pi))return false;
        process.h=pi.hProcess;Handle thread;thread.h=pi.hThread;
        if(!AssignProcessToJobObject(job.h,process.h)){TerminateProcess(process.h,1);return false;}
        ResumeThread(thread.h);
        return true;
    }
    void stop(){if(process.h)TerminateProcess(process.h,0);}
};
int wmain(int argc,wchar_t** argv) {
    if(argc<3 || argc>7){
        std::wcerr<<L"Usage: WxRemoteDesktopHost.exe <bind-IPv4> <full-path-to-ffmpeg.exe> [fps=60] [Mbps=80] [h264_nvenc|h264_qsv|h264_amf|libx264] [DXGI output=0]\n"
            L"Use a trusted private LAN/VPN address. Never forward this port to the Internet. Exit with Ctrl+C.\n";return 2;}
    int fps=60,mbps=80,output=0;
    try{if(argc>3)fps=std::stoi(argv[3]);if(argc>4)mbps=std::stoi(argv[4]);if(argc>6)output=std::stoi(argv[6]);}
    catch(...){return 2;}
    if(fps<15||fps>120||mbps<5||mbps>150||output!=0){std::cerr<<"Invalid options; POC supports DXGI output 0 only.\n";return 2;}
    std::wstring encoder=argc>5?argv[5]:L"h264_nvenc";
    if(encoder!=L"h264_nvenc"&&encoder!=L"h264_qsv"&&encoder!=L"h264_amf"&&encoder!=L"libx264")return 2;
    if(GetFileAttributesW(argv[2])==INVALID_FILE_ATTRIBUTES){std::cerr<<"FFmpeg executable not found.\n";return 2;}
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if(GetSystemMetrics(SM_CMONITORS)!=1){std::cerr<<"POC requires exactly one active monitor to guarantee correct input alignment.\n";return 2;}
    MONITORINFO info{};info.cbSize=sizeof(info);
    if(!GetMonitorInfoW(MonitorFromPoint(POINT{0,0},MONITOR_DEFAULTTOPRIMARY),&info))return 1;
    RECT rect=info.rcMonitor;
    int width=rect.right-rect.left,height=rect.bottom-rect.top;
    if(width<2||height<2||width>4096||height>2160||width%2||height%2){std::cerr<<"Use an even-sized display up to 4096x2160.\n";return 2;}
    WSADATA ws{};if(WSAStartup(MAKEWORD(2,2),&ws))return 1;
    Socket server;server.s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if(server.s==INVALID_SOCKET)return 1;
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(uint16_t(port));
    if(InetPtonW(AF_INET,argv[1],&addr.sin_addr)!=1||addr.sin_addr.s_addr==INADDR_ANY){std::cerr<<"Explicit local interface IPv4 address required.\n";return 2;}
    BOOL exclusive=TRUE;setsockopt(server.s,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<char*>(&exclusive),sizeof(exclusive));
    if(bind(server.s,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))||listen(server.s,1)){std::cerr<<"Bind/listen error "<<WSAGetLastError()<<"\n";return 1;}
    Digest secret{};if(!random(secret))return 1;
    auto token=hex(secret);
    std::cout<<"Wx Remote Desktop 0.1.0 | "<<width<<"x"<<height<<" @ "<<fps<<" Hz | port "<<port
        <<"\nOne-time run pairing token (enter on Android): "<<token<<"\nTrusted LAN or VPN only; stream and input are NOT encrypted by this protocol.\n"<<std::flush;
    for(;;){
        Socket client;client.s=accept(server.s,nullptr,nullptr);
        if(client.s==INVALID_SOCKET)break;
        DWORD timeout=5000;BOOL on=TRUE;
        setsockopt(client.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&timeout),sizeof(timeout));
        setsockopt(client.s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<char*>(&timeout),sizeof(timeout));
        setsockopt(client.s,IPPROTO_TCP,TCP_NODELAY,reinterpret_cast<char*>(&on),sizeof(on));
        if(!authenticate(client.s,token)){std::cerr<<"Rejected authentication\n";continue;}
        // Explicit confirmation on the host before screen or input access.
        std::cout<<"Authenticated client requests control. Type YES to allow: "<<std::flush;
        std::string answer;if(!std::getline(std::cin,answer)||answer!="YES"){std::cerr<<"Denied\n";continue;}
        Encoder enc;
        if(!enc.start(argv[2],encoder,fps,mbps,fps,output)){std::cerr<<"Encoder launch failed "<<GetLastError()<<"\n";continue;}
        auto hdr=packet(magic,width,height,fps);
        if(!sendAll(client.s,hdr.data(),hdr.size())){enc.stop();continue;}
        timeout=0;setsockopt(client.s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&timeout),sizeof(timeout));
        std::atomic<bool> live{true};
        std::thread input([&]{
            RemoteInput receiver(rect);Packet msg{};
            while(live&&readAll(client.s,msg.data(),msg.size())&&validInput(msg)){
                if(!live)break;receiver.handle(msg);
            }
            live=false;shutdown(client.s,SD_BOTH);enc.stop();
        });
        AccessUnits parser;std::array<uint8_t,65536> bytes{};DWORD n=0;
        while(live&&ReadFile(enc.readPipe.h,bytes.data(),DWORD(bytes.size()),&n,nullptr)&&n){
            if(!parser.feed(bytes.data(),n,[&](const uint8_t* p,size_t len){
                uint8_t lenBytes[4];put(lenBytes,uint32_t(len));
                return len && sendAll(client.s,lenBytes,4) && sendAll(client.s,p,len);
            }))break;
        }
        live=false;shutdown(client.s,SD_BOTH);enc.stop();input.join();
        std::cout<<"Disconnected. Input released.\n"<<std::flush;
    }
    return 0;
}
