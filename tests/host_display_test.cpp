#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "../host/displays.hpp"
#include "../host/config.hpp"
#include <iostream>
int main(){
    using namespace displays;
    Display a,b;
    a.device=L"\\\\.\\DISPLAY1";a.primary=true;a.hz=30;a.rect={0,0,1920,1080};a.rotation=DXGI_MODE_ROTATION_IDENTITY;
    b.device=L"\\\\.\\DISPLAY2";b.hz=60;b.rect={-3840,-100,0,2060};b.rotation=DXGI_MODE_ROTATION_IDENTITY;b.adapter=1;b.output=0;
    std::vector<Display> v{a,b};
    if(select(v,L"primary")!=&v[0]||select(v,L"2")!=&v[1]||select(v,L"3")||rate(a,60)!=30||rate(b,0)!=60||rate(b,30)!=30||!supported(b))return 1;
    b.hz=59.94;if(rate(b,60)!=59||same(v[1],b))return 2;
    b.rotation=DXGI_MODE_ROTATION_ROTATE90;if(supported(b))return 3;
    config::Values c{{L"fps",L"auto"},{L"monitor",v[1].device},{L"port",L"48990"}};
    if(config::parse(config::serialize(c))!=c)return 4;
    c[L"fps"]=L"60";if(config::parse(config::serialize(c))!=c)return 5;
    std::cout<<"Monitor selection and refresh/config tests passed\n";
}
