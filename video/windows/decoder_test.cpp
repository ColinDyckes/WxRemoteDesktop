#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mfapi.h>
#include <fstream>
#include <iostream>
#include <iterator>
#include "avc_decoder.hpp"
#include "presenter.hpp"
#include "../../windows-client/settings.hpp"
#include <chrono>
#include "../../common/protocol.hpp"
// Windows CI uses WARP to exercise the actual DXGI swap chain independent of GPU model.
static LRESULT CALLBACK testWindowProc(HWND h,UINT m,WPARAM w,LPARAM l){
    if(m==WM_ERASEBKGND)return 1;
    if(m==WM_PAINT){PAINTSTRUCT ps{};BeginPaint(h,&ps);EndPaint(h,&ps);return 0;}
    return DefWindowProcW(h,m,w,l);
}
static void pumpMessages(){
    MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}
}
static void testPresenter(){
    using wxrd::video::Presenter;
    using Frame=wxrd::video::DecodedFrame;
    WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=testWindowProc;wc.lpszClassName=L"WxRDPresentTest";
    if(!RegisterClassW(&wc))throw std::runtime_error("Register presentation test window");
    HWND h=CreateWindowW(wc.lpszClassName,L"WxRD WARP test",WS_OVERLAPPEDWINDOW,40,40,400,300,nullptr,nullptr,wc.hInstance,nullptr);
    if(!h)throw std::runtime_error("Create presentation test window");
    try{
        ShowWindow(h,SW_SHOWNOACTIVATE);pumpMessages();
        Presenter p(h,true);
        if(p.bufferCount()!=3)throw std::runtime_error("Expected a three-buffer DXGI swap chain");
        unsigned completed=0;
        auto render=[&](std::shared_ptr<const Frame> frame,double zoom=1,double x=0,double y=0){
            for(int i=0;i<160;++i){
                pumpMessages();
                auto result=p.render(frame,zoom,x,y);
                if(result==Presenter::Result::Failed){auto error=p.error();throw std::runtime_error(std::string(error.begin(),error.end()));}
                if(result==Presenter::Result::Presented){++completed;return;}
                Sleep(5);
            }
            // CI may be running in an occluded desktop session. Do not claim scanout.
            throw std::runtime_error("WARP present did not complete in 800ms");
        };
        auto f=std::make_shared<Frame>();f->width=64;f->height=32;f->bgra.assign(64*32,0xff0055ff);
        auto f2=std::make_shared<Frame>(*f);f2->bgra.assign(64*32,0xff55ff00);
        render(f);render(f2,2,100,-50);render(f,8,-200,100);
        SetWindowPos(h,nullptr,0,0,500,340,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
        pumpMessages();render(f2);render(nullptr);
        // Exercise actual GPU-plane shader and texture copy when WARP exposes NV12.
        auto gpu=std::make_shared<Frame>();gpu->width=64;gpu->height=32;
        D3D11_TEXTURE2D_DESC d{};d.Width=64;d.Height=32;d.MipLevels=1;d.ArraySize=1;
        d.Format=DXGI_FORMAT_NV12;d.SampleDesc.Count=1;d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        std::vector<uint8_t> nv12(64*32*3/2,128);
        D3D11_SUBRESOURCE_DATA init{};init.pSysMem=nv12.data();init.SysMemPitch=64;
        UINT support=0;
        auto* device=p.renderingDevice();
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> y,uv;
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};view.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;view.Texture2D.MipLevels=1;
        view.Format=DXGI_FORMAT_R8_UNORM;
        bool supported=SUCCEEDED(device->CheckFormatSupport(DXGI_FORMAT_NV12,&support))&&(support&D3D11_FORMAT_SUPPORT_TEXTURE2D)&&
            SUCCEEDED(device->CreateTexture2D(&d,&init,&gpu->surface))&&SUCCEEDED(device->CreateShaderResourceView(gpu->surface.Get(),&view,&y));
        view.Format=DXGI_FORMAT_R8G8_UNORM;
        supported=supported&&SUCCEEDED(device->CreateShaderResourceView(gpu->surface.Get(),&view,&uv));
        if(supported){
            render(gpu,2,100,-50);render(f); // switch back to CPU BGRA
            std::cout<<"GPU NV12 copy, shader and BGRA transition passed\n";
        }else std::cout<<"GPU NV12 surface test skipped: runner WARP lacks NV12 texture support\n";
        if((completed!=5&&completed!=7)||p.bufferCount()!=3)throw std::runtime_error("Tripled swap chain resize/presentation failed");
        std::cout<<"D3D11 WARP: 3 buffers, 5 presents including zoom, pan, resize and blank passed\n";
    }catch(...){DestroyWindow(h);throw;}
    DestroyWindow(h);
}
static void testSettings(){
    using namespace wxrd::client;
    const std::wstring path=L"Software\\WxRemoteDesktop\\Test-"+std::to_wstring(GetCurrentProcessId());
    struct Cleanup {const std::wstring& p;~Cleanup(){RegDeleteKeyW(HKEY_CURRENT_USER,p.c_str());}} cleanup{path};
    Settings s{L"192.0.2.10",L"48990",std::wstring(64,L'a')};
    if(!saveSettings(s,path.c_str()))throw std::runtime_error("Save test settings");
    auto actual=loadSettings(path.c_str());
    if(actual.ip!=s.ip||actual.port!=s.port||actual.token!=s.token)throw std::runtime_error("Settings round trip");
    s.token.clear();if(!saveSettings(s,path.c_str())||!loadSettings(path.c_str()).token.empty())
        throw std::runtime_error("Forget token failed");
    auto dir=std::filesystem::temp_directory_path()/("wxrd-profiles-"+std::to_string(GetCurrentProcessId()));
    struct FileCleanup {std::filesystem::path p;~FileCleanup(){std::error_code ec;std::filesystem::remove_all(p,ec);}} files{dir};
    auto file=dir/"targets.json";
    Profiles profiles;profiles.lastTarget=L"Workstation";
    profiles.targets[L"Workstation"]={L"192.0.2.10",L"48990",std::wstring(64,L'a')};
    profiles.targets[L"Mini PC"]={L"192.0.2.11",L"48991",std::wstring(64,L'b')};
    if(!saveProfiles(profiles,file))throw std::runtime_error("Save profiles");
    auto loaded=loadProfiles(file);
    if(loaded.lastTarget!=profiles.lastTarget||loaded.targets.size()!=2||
        loaded.targets.at(L"Workstation").token!=std::wstring(64,L'a')||
        loaded.targets.at(L"Mini PC").token!=std::wstring(64,L'b')||
        loaded.targets.at(L"Mini PC").port!=L"48991")throw std::runtime_error("Profiles round trip");
    std::ifstream input(file,std::ios::binary);std::string raw((std::istreambuf_iterator<char>(input)),{});input.close();
    if(raw.find(std::string(64,'a'))!=std::string::npos||raw.find(std::string(64,'b'))!=std::string::npos)throw std::runtime_error("Plaintext token leaked");
    loaded.targets.at(L"Mini PC").token.clear();loaded.lastTarget=L"Mini PC";
    if(!saveProfiles(loaded,file))throw std::runtime_error("Update profile");
    auto again=loadProfiles(file);
    if(!again.targets.at(L"Mini PC").token.empty()||again.lastTarget!=L"Mini PC"||
        again.targets.at(L"Workstation").token!=std::wstring(64,L'a'))throw std::runtime_error("Forget one target");
    std::cout<<"Named target file, encryption, update and forget passed\n";
    std::cout<<"DPAPI settings round trip and forget passed\n";
}
int main(int argc,char** argv) {
    using namespace wxrd;
    try {
        const uint8_t nv12[]={16,235,16,235,128,128};
        auto f=video::nv12ToBgra(nv12,sizeof(nv12),2,2,2,2);
        if(f.bgra!=std::vector<uint32_t>{0xff000000,0xffffffff,0xff000000,0xffffffff})return 1;
        bool rejected=false;
        try{video::nv12ToBgra(nv12,2,2,2,2,2);}catch(const std::runtime_error&){rejected=true;}
        if(!rejected)return 2;
        const uint8_t padded[]={16,235,0,0,16,235,0,0,128,128,0,0};
        if(video::nv12ToBgra(padded,sizeof(padded),4,2,2,2).bgra!=f.bgra)return 3;
        std::cout<<"NV12 conversion and bounds passed\n";
        testSettings();
        testPresenter();
        if(argc<2)return 0;
        if(FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)))return 4;
        if(FAILED(MFStartup(MF_VERSION))){CoUninitialize();return 5;}
        int result=0;
        try{
            std::ifstream in(argv[1],std::ios::binary);if(!in)throw std::runtime_error("Cannot open AVC fixture");
            Bytes stream((std::istreambuf_iterator<char>(in)),{});
            video::AvcDecoder d(320,240,30);AccessUnits units;unsigned count=0;bool resynced=false;
            auto emit=[&](const uint8_t* p,size_t n){
                Bytes au(p,p+n);
                bool idr=false;for(auto x:nals(au))idr|=x.type==5;
                if(idr&&count>=10&&!resynced){d.resync();resynced=true;}
                d.push(au,[&](video::DecodedFrame&& image){
                    if(image.width!=320||image.height!=240||image.bgra.size()!=320*240)throw std::runtime_error("Bad decoded dimensions");
                    ++count;
                });return true;
            };
            if(!units.feed(stream.data(),stream.size(),emit)||count<10)throw std::runtime_error("Too few decoded AVC frames");
            std::cout<<"Media Foundation AVC fixture: "<<count<<" decoded frames\n";
        }catch(const std::exception& e){std::cerr<<e.what()<<"\n";result=6;}
        MFShutdown();CoUninitialize();return result;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 7;}
}
