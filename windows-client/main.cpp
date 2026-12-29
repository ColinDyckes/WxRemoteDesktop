// Windows-native proof of concept. Use only on trusted LAN/private encrypted VPN.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <bcrypt.h>
#include <mfapi.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <array>
#include <cwctype>
#include <cmath>
#include <chrono>
#include <utility>
#include <stdexcept>
#include "../common/protocol.hpp"
#include "au_queue.hpp"
#include "settings.hpp"
#include "../video/windows/avc_decoder.hpp"
#include "../video/windows/presenter.hpp"

namespace {
using namespace wxrd;
using Digest=std::array<uint8_t,32>;
using video::Frame;
bool all(SOCKET s,void* buf,size_t n,bool write=false) {
    auto* p=static_cast<char*>(buf);
    while(n) {int chunk=int(std::min<size_t>(65536,n));int k=write?send(s,p,chunk,0):recv(s,p,chunk,0);
        if(k<=0)return false;p+=k;n-=size_t(k);}
    return true;
}
bool hmac(const std::string& token,const Digest& nonce,Digest& out) {
    BCRYPT_ALG_HANDLE a=nullptr;BCRYPT_HASH_HANDLE h=nullptr;DWORD len=0,got=0;
    if(BCryptOpenAlgorithmProvider(&a,BCRYPT_SHA256_ALGORITHM,nullptr,BCRYPT_ALG_HANDLE_HMAC_FLAG)<0)return false;
    bool ok=BCryptGetProperty(a,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&len),sizeof(len),&got,0)>=0;
    Bytes storage(ok?len:0);
    if(ok)ok=BCryptCreateHash(a,&h,storage.data(),len,reinterpret_cast<PUCHAR>(const_cast<char*>(token.data())),ULONG(token.size()),0)>=0;
    if(ok)ok=BCryptHashData(h,const_cast<PUCHAR>(nonce.data()),ULONG(nonce.size()),0)>=0;
    if(ok)ok=BCryptFinishHash(h,out.data(),ULONG(out.size()),0)>=0;
    if(h)BCryptDestroyHash(h);
    BCryptCloseAlgorithmProvider(a,0);return ok;
}
class Session {
    std::thread receiver_,sender_,decoder_;
    std::mutex auMutex_;
    std::condition_variable auWake_;
    AuQueue aus_;
    std::atomic<uint64_t> received_{0},decoded_{0},sent_{0},accepted_{0},queued_{0},dropped_{0};
    std::atomic<bool> everReady_{false};
    std::mutex sockMutex_,queueMutex_,viewMutex_;
    std::condition_variable wake_;
    SOCKET sock_=INVALID_SOCKET;
    std::deque<Packet> queue_;
    std::atomic<bool> stop_{false},active_{false},ready_{false};
    std::shared_ptr<const Frame> latest_;
    std::wstring status_;
    void state(std::wstring s) {std::lock_guard<std::mutex> lock(viewMutex_);status_=std::move(s);}
    void shut() {
        {std::scoped_lock lock(queueMutex_,auMutex_);stop_=true;ready_=false;}
        wake_.notify_all();auWake_.notify_all();
        std::lock_guard<std::mutex> lock(sockMutex_);if(sock_!=INVALID_SOCKET)shutdown(sock_,SD_BOTH);
    }
    void transmit(SOCKET s) {
        for(;;) {
            Packet p;
            {std::unique_lock<std::mutex> lock(queueMutex_);wake_.wait(lock,[&]{return stop_||!queue_.empty();});
             if(stop_)return;p=queue_.front();queue_.pop_front();}
            if(!all(s,p.data(),p.size(),true)){shut();return;}
            ++sent_;
        }
    }
    void decode(unsigned w,unsigned h,unsigned fps) {
        bool co=false,mf=false;
        try {
            if(FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)))throw std::runtime_error("Decoder COM initialization failed");
            co=true;
            if(FAILED(MFStartup(MF_VERSION)))throw std::runtime_error("Decoder Media Foundation unavailable");
            mf=true;
            std::unique_ptr<video::AvcDecoder> decoder;
            while(!stop_) {
                AuQueue::Item item;
                {std::unique_lock<std::mutex> lock(auMutex_);auWake_.wait(lock,[&]{return stop_||!aus_.empty();});
                 if(stop_)break;item=aus_.pop();queued_=aus_.size();}
                if(item.reset||!decoder)decoder=std::make_unique<video::AvcDecoder>(w,h,fps);
                decoder->push(item.bytes,[this](Frame&& frame){
                    auto next=std::make_shared<const Frame>(std::move(frame));
                    std::lock_guard<std::mutex> lock(viewMutex_);latest_=std::move(next);++decoded_;
                });
            }
        }catch(const std::exception& e){std::string a=e.what();state(L"Decoder error: "+std::wstring(a.begin(),a.end()));shut();}
        if(mf)MFShutdown();if(co)CoUninitialize();
    }
    void run(std::wstring ip,unsigned short port,std::string token) {
        SOCKET s=INVALID_SOCKET;std::wstring result=L"Disconnected";
        try {
            sockaddr_in address{};address.sin_family=AF_INET;address.sin_port=htons(port);
            if(InetPtonW(AF_INET,ip.c_str(),&address.sin_addr)!=1)throw std::runtime_error("Enter a numeric IPv4 address");
            s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
            if(s==INVALID_SOCKET)throw std::runtime_error("Cannot open socket");
            {std::lock_guard<std::mutex> lock(sockMutex_);sock_=s;}
            if(stop_)throw std::runtime_error("Cancelled");
            u_long nonblocking=1;
            if(ioctlsocket(s,FIONBIO,&nonblocking))throw std::runtime_error("Socket setup failed");
            int r=connect(s,reinterpret_cast<sockaddr*>(&address),sizeof(address));
            if(r==SOCKET_ERROR&&WSAGetLastError()!=WSAEWOULDBLOCK)throw std::runtime_error("Connection failed");
            if(r!=0) {
                bool connected=false;
                for(int i=0;i<50&&!stop_;++i) {
                    fd_set w,e;FD_ZERO(&w);FD_ZERO(&e);FD_SET(s,&w);FD_SET(s,&e);timeval t{0,100000};
                    int n=select(0,nullptr,&w,&e,&t);
                    if(n==SOCKET_ERROR)break;
                    if(n>0){int err=0,len=sizeof(err);connected=getsockopt(s,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&err),&len)==0&&!err&&FD_ISSET(s,&w);break;}
                }
                if(!connected)throw std::runtime_error("Connection failed or timed out");
            }
            nonblocking=0;if(ioctlsocket(s,FIONBIO,&nonblocking))throw std::runtime_error("Socket setup failed");
            DWORD receiveTimeout=15000,sendTimeout=2000;BOOL yes=TRUE;
            setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&receiveTimeout),sizeof(receiveTimeout));
            setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&sendTimeout),sizeof(sendTimeout));
            setsockopt(s,IPPROTO_TCP,TCP_NODELAY,reinterpret_cast<const char*>(&yes),sizeof(yes));
            if(stop_)throw std::runtime_error("Cancelled");
            state(L"Pairing / starting host encoder...");
            Digest nonce{},digest{};uint8_t cap[4]{},head[16]{};
            put(cap,avcCapability);
            bool ok=all(s,nonce.data(),nonce.size())&&hmac(token,nonce,digest);
            SecureZeroMemory(token.data(),token.size());token.clear();
            if(!ok||!all(s,digest.data(),digest.size(),true)||!all(s,cap,sizeof(cap),true)||!all(s,head,sizeof(head)))
                throw std::runtime_error("Pairing rejected or host encoder unavailable");
            unsigned w=get(head+4),h=get(head+8),fps=get(head+12);
            if(get(head)!=magic||!w||!h||w>4096||h>2160||w%2||h%2||fps<1||fps>120)
                throw std::runtime_error("Invalid or unsupported stream header (AVC only)");
            {
                sender_=std::thread([this,s]{transmit(s);});
                state(L"AVC "+std::to_wstring(w)+L"x"+std::to_wstring(h)+L" / host target "+std::to_wstring(fps)+L" fps");
                ready_=true;everReady_=true;
                decoder_=std::thread([this,w,h,fps]{decode(w,h,fps);});
                while(!stop_) {
                    uint8_t size[4];if(!all(s,size,sizeof(size)))throw std::runtime_error("Connection closed or video timed out");
                    auto n=get(size);if(n==0||n>maxFrame)throw std::runtime_error("Invalid AU size");
                    Bytes au(n);if(!all(s,au.data(),au.size()))throw std::runtime_error("Incomplete access unit");
                    ++received_;
                    {std::lock_guard<std::mutex> lock(auMutex_);aus_.push(std::move(au));queued_=aus_.size();dropped_=aus_.dropped();}
                    auWake_.notify_one();
                }
            }
        } catch(const std::exception& e) {
            if(!stop_){std::string a=e.what();result=L"Disconnected: "+std::wstring(a.begin(),a.end());}
        }
        if(!token.empty())SecureZeroMemory(token.data(),token.size());
        shut();
        if(sender_.joinable())sender_.join();
        if(decoder_.joinable())decoder_.join();
        {std::lock_guard<std::mutex> lock(sockMutex_);if(s!=INVALID_SOCKET)closesocket(s);sock_=INVALID_SOCKET;}
        {std::lock_guard<std::mutex> lock(viewMutex_);if(status_.rfind(L"Decoder error:",0)!=0)status_=std::move(result);}
        active_=false;
    }
public:
    ~Session(){close();}
    void requestStop(){shut();}
    bool active()const{return active_;}
    bool ready()const{return ready_;}
    bool everReady()const{return everReady_;}
    std::wstring counters()const {
        return L"AU "+std::to_wstring(received_.load())+L" / decoded "+std::to_wstring(decoded_.load())+
            L" / queue "+std::to_wstring(queued_.load())+L" / dropped "+std::to_wstring(dropped_.load())+
            L" / input "+std::to_wstring(accepted_.load())+L"/"+std::to_wstring(sent_.load());
    }
    void start(std::wstring ip,unsigned short port,std::string token) {
        close();stop_=false;active_=true;everReady_=false;received_=decoded_=sent_=accepted_=queued_=dropped_=0;
        {std::lock_guard<std::mutex> lock(auMutex_);aus_=AuQueue{};}state(L"Connecting...");
        try{receiver_=std::thread([this,ip=std::move(ip),port,token=std::move(token)]() mutable {run(std::move(ip),port,std::move(token));});}
        catch(...){active_=false;throw;}
    }
    void close() {
        shut();if(receiver_.joinable())receiver_.join();
        {std::lock_guard<std::mutex> lock(queueMutex_);queue_.clear();}
        {std::lock_guard<std::mutex> lock(viewMutex_);latest_.reset();}
    }
    void sendPacket(Packet p) {
        if(!ready_||!validInput(p))return;
        ++accepted_;
        bool overflow=false;
        {std::lock_guard<std::mutex> lock(queueMutex_);
         if(!queue_.empty()&&get(p.data())==Move&&get(queue_.back().data())==Move)queue_.back()=p;
         else if(queue_.size()>=512)overflow=true;
         else queue_.push_back(p);}
        if(overflow)shut();else wake_.notify_one();
    }
    std::shared_ptr<const Frame> frame(){std::lock_guard<std::mutex> lock(viewMutex_);return latest_;}
    std::wstring status(){std::lock_guard<std::mutex> lock(viewMutex_);return status_;}
};

Session session;
HWND ipEdit,portEdit,tokenEdit,connectButton,disconnectButton,statusLabel,statsLabel,canvas,panButton,zoomLabel;
double zoom=1,panX=0,panY=0;
bool panMode=false,panning=false,autoReconnect=false,wasReady=false,observedReady=false;
unsigned retries=0; ULONGLONG retryAt=0; POINT panLast{};
std::wstring lastEndpoint;
uint64_t presents=0,deferrals=0; ULONGLONG lastStatus=0,lastFrameAt=0,firstFrameAt=0;
std::shared_ptr<const Frame> displayed;
std::unique_ptr<video::Presenter> presenter;
bool gdiFallback=false,presentPending=false;
std::wstring rendererStatus=L"GDI buffered / waiting for video";
class BufferedPaint {
    HDC memory_=nullptr;
    HBITMAP bitmap_=nullptr;
    HGDIOBJ original_=nullptr;
    int width_=0,height_=0;
public:
    ~BufferedPaint(){reset();}
    void reset(){
        if(memory_&&original_)SelectObject(memory_,original_);
        if(bitmap_)DeleteObject(bitmap_);
        if(memory_)DeleteDC(memory_);
        memory_=nullptr;bitmap_=nullptr;original_=nullptr;width_=height_=0;
    }
    bool draw(HDC dc,const RECT& r,const std::shared_ptr<const Frame>& frame){
        const int width=r.right,height=r.bottom;
        if(width<=0||height<=0)return true;
        if(!memory_||width!=width_||height!=height_){
            reset();memory_=CreateCompatibleDC(dc);
            if(!memory_)return false;
            bitmap_=CreateCompatibleBitmap(dc,width,height);
            if(!bitmap_){reset();return false;}
            original_=SelectObject(memory_,bitmap_);
            if(!original_||original_==HGDI_ERROR){original_=nullptr;reset();return false;}
            width_=width;height_=height;
        }
        if(!FillRect(memory_,&r,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH))))return false;
        if(frame){
            auto v=Viewport::fit(width,height,frame->width,frame->height,zoom,panX,panY);
            BITMAPINFO bmi{};bmi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth=LONG(frame->width);bmi.bmiHeader.biHeight=-LONG(frame->height);
            bmi.bmiHeader.biPlanes=1;bmi.bmiHeader.biBitCount=32;bmi.bmiHeader.biCompression=BI_RGB;
            SetStretchBltMode(memory_,COLORONCOLOR);
            int result=StretchDIBits(memory_,int(v.x),int(v.y),int(v.w),int(v.h),0,0,int(frame->width),int(frame->height),
                frame->bgra.data(),&bmi,DIB_RGB_COLORS,SRCCOPY);
            if(result==GDI_ERROR||result==0)return false;
        }
        // Only finished off-screen composition is copied to the visible canvas.
        return BitBlt(dc,0,0,width,height,memory_,0,0,SRCCOPY)!=FALSE;
    }
};
BufferedPaint bufferedPaint;
void useFallback(const std::wstring& reason){
    presenter.reset();gdiFallback=true;rendererStatus=L"GDI buffered fallback: "+reason;
    OutputDebugStringW((rendererStatus+L"\n").c_str());
}
unsigned buttons=0;
constexpr int Connect=101,Disconnect=102,Reconnect=103,Fit=104,ZoomOut=105,ZoomIn=106,Pan=107,Forget=108;
std::wstring readText(HWND h) {
    auto n=GetWindowTextLengthW(h);std::wstring s(size_t(n)+1,L'\0');
    GetWindowTextW(h,s.data(),n+1);s.resize(size_t(n));return s;
}
void releaseInput() {session.sendPacket(packet(Release));buttons=0;panning=false;if(GetCapture()==canvas)ReleaseCapture();}
bool moveRemote(HWND h,int x,int y,bool clamp=false) {
    if(!displayed||!session.ready()||!session.frame())return false;
    RECT r{};GetClientRect(h,&r);
    if(r.right<=0||r.bottom<=0)return false;
    auto view=Viewport::fit(r.right,r.bottom,displayed->width,displayed->height,zoom,panX,panY);
    if(!clamp&&!view.contains(x,y))return false;
    auto pt=view.point(x,y);session.sendPacket(packet(Move,pt[0],pt[1]));return true;
}
void adjustView(double oldX,double oldY,double newX,double newY,double scale) {
    RECT r{};GetClientRect(canvas,&r);
    if(!displayed||r.right<=0||r.bottom<=0)return;
    auto v=Viewport::gesture(r.right,r.bottom,displayed->width,displayed->height,zoom,panX,panY,oldX,oldY,newX,newY,scale);
    zoom=v[0];panX=v[1];panY=v[2];InvalidateRect(canvas,nullptr,FALSE);
}
void zoomCentre(double factor){RECT r{};GetClientRect(canvas,&r);adjustView(r.right/2.0,r.bottom/2.0,r.right/2.0,r.bottom/2.0,factor);}
LRESULT CALLBACK canvasProc(HWND h,UINT m,WPARAM w,LPARAM l) {
    switch(m) {
    case WM_ERASEBKGND:return 1;
    case WM_SIZE:if(canvas&&displayed)zoomCentre(1);InvalidateRect(h,nullptr,FALSE);return 0;
    case WM_DESTROY:presenter.reset();bufferedPaint.reset();return 0;
    case WM_PAINT:{
        PAINTSTRUCT ps{};HDC dc=BeginPaint(h,&ps);RECT r{};GetClientRect(h,&r);
        if(displayed&&!presenter&&!gdiFallback){
            try{presenter=std::make_unique<video::Presenter>(h);rendererStatus=presenter->backend();bufferedPaint.reset();}
            catch(const std::exception& e){std::string a=e.what();useFallback(std::wstring(a.begin(),a.end()));}
        }
        if(presenter){
            auto result=presenter->render(displayed,zoom,panX,panY);
            presentPending=result==video::Presenter::Result::Deferred;
            if(presentPending)++deferrals;else if(result==video::Presenter::Result::Presented)++presents;
            if(result==video::Presenter::Result::Failed)useFallback(presenter->error());
        }
        if(!presenter)presentPending=!bufferedPaint.draw(dc,r,displayed);
        EndPaint(h,&ps);return 0;}
    case WM_MOUSEMOVE:
        if(panning){POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};adjustView(panLast.x,panLast.y,p.x,p.y,1);panLast=p;}
        else if(!panMode)moveRemote(h,GET_X_LPARAM(l),GET_Y_LPARAM(l),buttons!=0);return 0;
    case WM_LBUTTONDOWN:case WM_RBUTTONDOWN:case WM_MBUTTONDOWN:{
        if(m==WM_MBUTTONDOWN||panMode){
            if(!panning){releaseInput();SetFocus(h);SetCapture(h);panning=true;panLast={GET_X_LPARAM(l),GET_Y_LPARAM(l)};}return 0;
        }
        if(!moveRemote(h,GET_X_LPARAM(l),GET_Y_LPARAM(l)))return 0;
        SetFocus(h);SetCapture(h);
        unsigned b=m==WM_LBUTTONDOWN?1:m==WM_RBUTTONDOWN?2:3;
        buttons|=1u<<b;session.sendPacket(packet(Button,b,1));return 0;}
    case WM_LBUTTONUP:case WM_RBUTTONUP:case WM_MBUTTONUP:{
        if(panning){panning=false;if(GetCapture()==h)ReleaseCapture();return 0;}
        unsigned b=m==WM_LBUTTONUP?1:m==WM_RBUTTONUP?2:3;
        if(buttons&(1u<<b)){moveRemote(h,GET_X_LPARAM(l),GET_Y_LPARAM(l),true);session.sendPacket(packet(Button,b,0));buttons&=~(1u<<b);}
        if(!buttons&&GetCapture()==h)ReleaseCapture();return 0;}
    case WM_MOUSEWHEEL:case WM_MOUSEHWHEEL:{
        POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ScreenToClient(h,&p);
        if(m==WM_MOUSEWHEEL&&((GET_KEYSTATE_WPARAM(w)&MK_CONTROL)||panMode)){adjustView(p.x,p.y,p.x,p.y,std::pow(1.2,GET_WHEEL_DELTA_WPARAM(w)/120.0));return 0;}
        if(moveRemote(h,p.x,p.y))session.sendPacket(packet(Wheel,uint32_t(int32_t(std::clamp<int>(GET_WHEEL_DELTA_WPARAM(w),-1200,1200))),m==WM_MOUSEHWHEEL?1:0));return 0;}
    case WM_KEYDOWN:case WM_SYSKEYDOWN:case WM_KEYUP:case WM_SYSKEYUP:
        if(w>=8&&w<=254&&session.frame())session.sendPacket(packet(Key,uint32_t(w),m==WM_KEYDOWN||m==WM_SYSKEYDOWN));return 0;
    case WM_CHAR:case WM_SYSCHAR:return 0;
    case WM_KILLFOCUS:releaseInput();return 0;
    case WM_CAPTURECHANGED:if(buttons||panning)releaseInput();return 0;
    }
    return DefWindowProcW(h,m,w,l);
}
HWND control(HWND parent,const wchar_t* cls,const wchar_t* label,DWORD style,int x,int y,int w,int h,int id=0) {
    auto c=CreateWindowExW(std::wstring(cls)==L"EDIT"?WS_EX_CLIENTEDGE:0,cls,label,WS_CHILD|WS_VISIBLE|style,x,y,w,h,parent,reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
    SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);return c;
}
bool doConnect(HWND h,bool automatic=false) {
    try {
        auto p=readText(portEdit);size_t end=0;int port=std::stoi(p,&end);
        auto secret=readText(tokenEdit);
        if(end!=p.size()||port<1||port>65535||secret.size()!=64||
            !std::all_of(secret.begin(),secret.end(),[](wchar_t c){return (c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f')||(c>=L'A'&&c<=L'F');}))
            throw std::runtime_error("Enter a valid port and the 64-hex pairing token.");
        std::string token;for(auto c:secret)token.push_back(char(towlower(c)));
        SecureZeroMemory(secret.data(),secret.size()*sizeof(wchar_t));
        auto ip=readText(ipEdit);
        sockaddr_in address{};if(InetPtonW(AF_INET,ip.c_str(),&address.sin_addr)!=1)
            throw std::runtime_error("Enter a numeric IPv4 address.");
        auto endpoint=ip+L":"+p;
        if(!lastEndpoint.empty()&&endpoint!=lastEndpoint){displayed.reset();zoom=1;panX=panY=0;InvalidateRect(canvas,nullptr,FALSE);}
        lastEndpoint=endpoint;
        if(!automatic){
            auto savedToken=readText(tokenEdit);
            if(!client::saveSettings({ip,p,savedToken}))MessageBoxW(h,L"Unable to save connection settings.",L"Settings",MB_OK|MB_ICONWARNING);
            SecureZeroMemory(savedToken.data(),savedToken.size()*sizeof(wchar_t));
        }
        releaseInput();session.start(ip,static_cast<unsigned short>(port),std::move(token));
        presents=deferrals=0;lastFrameAt=GetTickCount64();firstFrameAt=0;wasReady=false;observedReady=false;retryAt=0;autoReconnect=true;
        if(!automatic)SetFocus(canvas);return true;
    }catch(const std::exception& e){std::string a=e.what();std::wstring message(a.begin(),a.end());if(!automatic)MessageBoxW(h,message.c_str(),L"Connect",MB_OK|MB_ICONERROR);return false;}
}
LRESULT CALLBACK windowProc(HWND h,UINT m,WPARAM w,LPARAM l) {
    switch(m) {
    case WM_CREATE:{
        auto saved=client::loadSettings();
        control(h,L"STATIC",L"Host IPv4",0,10,11,60,20);
        ipEdit=control(h,L"EDIT",saved.ip.c_str(),ES_AUTOHSCROLL|WS_TABSTOP,76,8,150,24);
        control(h,L"STATIC",L"Port",0,236,11,30,20);
        portEdit=control(h,L"EDIT",saved.port.c_str(),ES_NUMBER|WS_TABSTOP,272,8,65,24);
        control(h,L"STATIC",L"Token",0,347,11,40,20);
        tokenEdit=control(h,L"EDIT",saved.token.c_str(),ES_PASSWORD|ES_AUTOHSCROLL|WS_TABSTOP,393,8,210,24);
        SendMessageW(tokenEdit,EM_SETLIMITTEXT,64,0);
        connectButton=control(h,L"BUTTON",L"Connect",BS_PUSHBUTTON|WS_TABSTOP,613,8,90,24,Connect);
        disconnectButton=control(h,L"BUTTON",L"Disconnect",BS_PUSHBUTTON|WS_TABSTOP,713,8,100,24,Disconnect);
        if(!saved.token.empty())SecureZeroMemory(saved.token.data(),saved.token.size()*sizeof(wchar_t));
        control(h,L"BUTTON",L"Reconnect",BS_PUSHBUTTON|WS_TABSTOP,10,38,96,24,Reconnect);
        control(h,L"BUTTON",L"Fit",BS_PUSHBUTTON|WS_TABSTOP,116,38,55,24,Fit);
        control(h,L"BUTTON",L"-",BS_PUSHBUTTON|WS_TABSTOP,181,38,38,24,ZoomOut);
        control(h,L"BUTTON",L"+",BS_PUSHBUTTON|WS_TABSTOP,229,38,38,24,ZoomIn);
        zoomLabel=control(h,L"STATIC",L"100%",0,277,42,65,20);
        panButton=control(h,L"BUTTON",L"Pan",BS_AUTOCHECKBOX|BS_PUSHLIKE|WS_TABSTOP,350,38,65,24,Pan);
        control(h,L"BUTTON",L"Forget token",BS_PUSHBUTTON|WS_TABSTOP,425,38,100,24,Forget);
        statusLabel=control(h,L"STATIC",L"Trusted LAN / encrypted private VPN only. Enter the host IP and token.",SS_LEFT,10,68,800,22);
        statsLabel=control(h,L"STATIC",L"",SS_LEFT,10,90,800,22);
        canvas=control(h,L"WxRDVideo",L"",WS_TABSTOP|WS_CLIPSIBLINGS,0,116,800,500);
        SetTimer(h,1,16,nullptr);return 0;}
    case WM_GETMINMAXINFO:{
        auto* mm=reinterpret_cast<MINMAXINFO*>(l);mm->ptMinTrackSize.x=850;mm->ptMinTrackSize.y=280;return 0;}
    case WM_SIZE:
        if(canvas){MoveWindow(canvas,0,116,LOWORD(l),std::max(0,int(HIWORD(l))-116),TRUE);MoveWindow(statusLabel,10,68,std::max(0,int(LOWORD(l))-20),22,TRUE);MoveWindow(statsLabel,10,90,std::max(0,int(LOWORD(l))-20),22,TRUE);}return 0;
    case WM_COMMAND:
        if(HIWORD(w)==EN_CHANGE&&(reinterpret_cast<HWND>(l)==ipEdit||reinterpret_cast<HWND>(l)==portEdit||reinterpret_cast<HWND>(l)==tokenEdit)){
            autoReconnect=false;retryAt=0;return 0;
        }
        if(LOWORD(w)==Connect&&!session.active()){autoReconnect=false;retryAt=0;retries=0;doConnect(h);}
        if(LOWORD(w)==Reconnect){autoReconnect=false;retryAt=0;retries=0;doConnect(h);}
        if(LOWORD(w)==Fit){zoom=1;panX=panY=0;InvalidateRect(canvas,nullptr,FALSE);SetFocus(canvas);}
        if(LOWORD(w)==ZoomOut){zoomCentre(1/1.2);SetFocus(canvas);}
        if(LOWORD(w)==ZoomIn){zoomCentre(1.2);SetFocus(canvas);}
        if(LOWORD(w)==Pan){releaseInput();panMode=SendMessageW(panButton,BM_GETCHECK,0,0)==BST_CHECKED;SetFocus(canvas);}
        if(LOWORD(w)==Forget){autoReconnect=false;retryAt=0;SetWindowTextW(tokenEdit,L"");if(!client::saveSettings({readText(ipEdit),readText(portEdit),L""}))MessageBoxW(h,L"Unable to clear saved token.",L"Settings",MB_OK|MB_ICONWARNING);}
        if(LOWORD(w)==Disconnect){autoReconnect=false;retryAt=0;releaseInput();session.close();displayed.reset();InvalidateRect(canvas,nullptr,FALSE);}
        return 0;
    case WM_TIMER:{
        if(session.ready()&&!observedReady){observedReady=true;lastFrameAt=GetTickCount64();}
        if(session.ready()&&session.frame()){wasReady=true;if(!firstFrameAt)firstFrameAt=GetTickCount64();if(GetTickCount64()-firstFrameAt>=10000)retries=0;}
        if(autoReconnect&&!session.active()){
            if(wasReady||session.everReady()){wasReady=false;retryAt=retryAt?retryAt:GetTickCount64()+1500;}
            if(retryAt&&GetTickCount64()>=retryAt){
                if(retries++<3){if(!doConnect(h,true))autoReconnect=false;else retryAt=0;}
                else{autoReconnect=false;retryAt=0;}
            }else if(!retryAt&&retries>0&&retries<3)retryAt=GetTickCount64()+3000;
            else if(!retryAt&&retries>=3)autoReconnect=false;
        }
        auto f=session.frame();if(f&&f!=displayed){displayed=std::move(f);lastFrameAt=GetTickCount64();InvalidateRect(canvas,nullptr,FALSE);}
        else if(presentPending)InvalidateRect(canvas,nullptr,FALSE);
        if(autoReconnect&&session.ready()&&GetTickCount64()-lastFrameAt>8000){
            releaseInput();session.requestStop();
        }
        if(GetTickCount64()-lastStatus<250)return 0;
        lastStatus=GetTickCount64();
        auto s=session.status();if(!s.empty()){if(session.ready()&&GetTickCount64()-lastFrameAt>2000)s+=L" | VIDEO STALE"; if(retryAt)s+=L" | Reconnecting";s+=L" | "+rendererStatus;if(s!=readText(statusLabel))SetWindowTextW(statusLabel,s.c_str());}
        auto stats=session.counters()+L" / present "+std::to_wstring(presents)+L" / deferred "+std::to_wstring(deferrals);
        if(stats!=readText(statsLabel))SetWindowTextW(statsLabel,stats.c_str());
        auto z=std::to_wstring(int(zoom*100+0.5))+L"%";if(z!=readText(zoomLabel))SetWindowTextW(zoomLabel,z.c_str());
        EnableWindow(connectButton,!session.active());EnableWindow(disconnectButton,session.active()||retryAt!=0);return 0;}
    case WM_ACTIVATE:if(LOWORD(w)==WA_INACTIVE)releaseInput();return 0;
    case WM_DESTROY:KillTimer(h,1);releaseInput();session.close();PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(h,m,w,l);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WSADATA ws{};if(WSAStartup(MAKEWORD(2,2),&ws)){MessageBoxW(nullptr,L"Winsock unavailable",L"Wx Remote Desktop",MB_OK);return 1;}
    WNDCLASSW vc{};vc.hInstance=instance;vc.lpfnWndProc=canvasProc;vc.lpszClassName=L"WxRDVideo";vc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    WNDCLASSW wc{};wc.hInstance=instance;wc.lpfnWndProc=windowProc;wc.lpszClassName=L"WxRDClient";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_BTNFACE+1);
    if(!RegisterClassW(&vc)||!RegisterClassW(&wc)){WSACleanup();return 2;}
    HWND h=CreateWindowW(wc.lpszClassName,L"Wx Remote Desktop — Windows Client 0.1.2",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1100,750,nullptr,nullptr,instance,nullptr);
    if(!h){WSACleanup();return 3;}
    ShowWindow(h,show);MSG msg{};int result=0;
    while((result=GetMessageW(&msg,nullptr,0,0))>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    WSACleanup();return result<0?4:int(msg.wParam);
}
