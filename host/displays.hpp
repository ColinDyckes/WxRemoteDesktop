#pragma once
#include <windows.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <algorithm>
#include <vector>
#include <string>
#include <cmath>
#include <stdexcept>
namespace displays {
using Microsoft::WRL::ComPtr;
struct Display {
    std::wstring device, name;
    RECT rect{};
    unsigned adapter=0, output=0;
    double hz=0;
    bool primary=false;
    DXGI_MODE_ROTATION rotation=DXGI_MODE_ROTATION_UNSPECIFIED;
};
inline std::wstring number(const Display& d) {
    auto pos=d.device.find(L"DISPLAY");
    return pos==std::wstring::npos?d.device:d.device.substr(pos+7);
}
inline std::wstring label(const Display& d) {
    return L"Display "+number(d)+L" - "+d.name+L" - "+std::to_wstring(d.rect.right-d.rect.left)+L"x"+
        std::to_wstring(d.rect.bottom-d.rect.top)+L" @ "+std::to_wstring(int(std::lround(d.hz)))+L" Hz"+(d.primary?L" (primary)":L"");
}
inline std::vector<DISPLAYCONFIG_PATH_INFO> activePaths() {
    for(int attempt=0;attempt<3;++attempt){
        UINT32 paths=0,modes=0;
        if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&paths,&modes)!=ERROR_SUCCESS)break;
        std::vector<DISPLAYCONFIG_PATH_INFO> p(paths);
        std::vector<DISPLAYCONFIG_MODE_INFO> m(modes);
        LONG status=QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&paths,p.data(),&modes,m.data(),nullptr);
        if(status==ERROR_SUCCESS){p.resize(paths);return p;}
        if(status!=ERROR_INSUFFICIENT_BUFFER)break;
    }
    return {};
}
inline std::vector<Display> enumerate() {
    ComPtr<IDXGIFactory1> factory;
    if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf()))))return {};
    auto paths=activePaths();
    std::vector<Display> result;
    for(UINT a=0;;++a){
        ComPtr<IDXGIAdapter1> adapter;
        if(FAILED(factory->EnumAdapters1(a,adapter.GetAddressOf())))break;
        for(UINT o=0;;++o){
            ComPtr<IDXGIOutput> output;
            if(FAILED(adapter->EnumOutputs(o,output.GetAddressOf())))break;
            DXGI_OUTPUT_DESC desc{};
            if(FAILED(output->GetDesc(&desc))||!desc.AttachedToDesktop||!desc.Monitor)continue;
            MONITORINFOEXW info{};info.cbSize=sizeof(info);
            if(!GetMonitorInfoW(desc.Monitor,reinterpret_cast<MONITORINFO*>(&info)))continue;
            Display d;d.device=desc.DeviceName;d.name=d.device;d.rect=desc.DesktopCoordinates;
            d.primary=(info.dwFlags&MONITORINFOF_PRIMARY)!=0;d.adapter=a;d.output=o;d.rotation=desc.Rotation;
            DEVMODEW mode{};mode.dmSize=sizeof(mode);
            if(EnumDisplaySettingsExW(d.device.c_str(),ENUM_CURRENT_SETTINGS,&mode,0)&&mode.dmDisplayFrequency>1)d.hz=mode.dmDisplayFrequency;
            // Use active target refresh, not a different monitor's default or maximum rate.
            double targetHz=0;
            for(auto& p:paths){
                DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};src.header.type=DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;src.header.size=sizeof(src);
                src.header.adapterId=p.sourceInfo.adapterId;src.header.id=p.sourceInfo.id;
                if(DisplayConfigGetDeviceInfo(&src.header)!=ERROR_SUCCESS||d.device!=src.viewGdiDeviceName)continue;
                auto r=p.targetInfo.refreshRate;
                if(r.Numerator&&r.Denominator){double hz=double(r.Numerator)/r.Denominator;targetHz=targetHz>0?std::min(targetHz,hz):hz;}
                DISPLAYCONFIG_TARGET_DEVICE_NAME dst{};dst.header.type=DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;dst.header.size=sizeof(dst);
                dst.header.adapterId=p.targetInfo.adapterId;dst.header.id=p.targetInfo.id;
                if(DisplayConfigGetDeviceInfo(&dst.header)==ERROR_SUCCESS&&dst.monitorFriendlyDeviceName[0])d.name=dst.monitorFriendlyDeviceName;
            }
            if(targetHz>0)d.hz=targetHz;
            result.push_back(std::move(d));
        }
    }
    std::sort(result.begin(),result.end(),[](const Display& a,const Display& b){return a.device<b.device;});
    return result;
}
inline const Display* select(const std::vector<Display>& list,const std::wstring& id) {
    for(auto& d:list)if(id==L"primary"?d.primary:(id==d.device||id==number(d)))return &d;
    return nullptr;
}
inline int rate(const Display& d,int requested) {
    // Existing wire header and encoder accept integer rates only.
    if(!std::isfinite(d.hz)||d.hz<15)throw std::runtime_error("Cannot establish a supported monitor refresh rate");
    return std::min(requested?requested:120,int(std::min(120.0,std::floor(d.hz))));
}
inline bool supported(const Display& d) {
    auto w=d.rect.right-d.rect.left,h=d.rect.bottom-d.rect.top;
    return w>=2&&h>=2&&w<=4096&&h<=2160&&!(w%2)&&!(h%2)&&d.rotation==DXGI_MODE_ROTATION_IDENTITY;
}
inline bool same(const Display& a,const Display& b){
    return a.device==b.device&&a.name==b.name&&a.adapter==b.adapter&&a.output==b.output&&a.rotation==b.rotation&&
           EqualRect(&a.rect,&b.rect)&&std::abs(a.hz-b.hz)<0.01;
}
}
