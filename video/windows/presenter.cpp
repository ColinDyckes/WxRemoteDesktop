#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "presenter.hpp"
#include "../../common/protocol.hpp"
#include <d3d11.h>
#include <dxgi1_3.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstring>
#include <cstdio>
#include <stdexcept>

namespace wxrd::video {
using Microsoft::WRL::ComPtr;
static constexpr unsigned buffers=3;
static constexpr UINT flags=DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
static std::string failure(HRESULT hr,const char* stage) {
    char s[180];std::snprintf(s,sizeof(s),"%s (0x%08lX)",stage,static_cast<unsigned long>(hr));return s;
}
static void check(HRESULT hr,const char* stage) {if(FAILED(hr))throw std::runtime_error(failure(hr,stage));}
static constexpr char shader[]=R"(
Texture2D image : register(t0);
SamplerState linearSampler : register(s0);
cbuffer View : register(b0) { float2 uvOffset; float2 uvScale; };
struct Output { float4 position : SV_POSITION; float2 uv : TEXCOORD0; };
Output vertex(uint id : SV_VertexID) {
    Output o;
    o.uv=float2((id << 1) & 2, id & 2);
    o.position=float4(o.uv*float2(2,-2)+float2(-1,1),0,1);
    return o;
}
float4 pixel(Output i) : SV_TARGET { return float4(image.Sample(linearSampler,uvOffset+i.uv*uvScale).rgb,1); }
)";
struct Presenter::Impl {
    HWND window;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain2> chain;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Buffer> viewConstants;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> textureView;
    HANDLE latency=nullptr;
    bool warp=false,permit=false,occluded=false;
    unsigned width=0,height=0,tw=0,th=0;
    std::shared_ptr<const Frame> uploaded;
    std::wstring error;
    Impl(HWND h,bool forceWarp):window(h) {
        if(!forceWarp) {
            HRESULT hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context);
            warp=FAILED(hr);
        }else warp=true;
        if(warp) {
            device.Reset();context.Reset();
            check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context),"Create D3D11 WARP device");
        }
        ComPtr<IDXGIDevice> dxgi;check(device.As(&dxgi),"Get DXGI device");
        ComPtr<IDXGIAdapter> adapter;check(dxgi->GetAdapter(&adapter),"Get DXGI adapter");
        ComPtr<IDXGIFactory2> factory;check(adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf())),"Get DXGI factory");
        RECT r{};GetClientRect(window,&r);
        width=unsigned(std::max(1L,r.right));height=unsigned(std::max(1L,r.bottom));
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width=width;desc.Height=height;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count=1;desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount=buffers;desc.Scaling=DXGI_SCALING_STRETCH;
        desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;desc.AlphaMode=DXGI_ALPHA_MODE_IGNORE;
        desc.Flags=flags;
        ComPtr<IDXGISwapChain1> base;
        check(factory->CreateSwapChainForHwnd(device.Get(),window,&desc,nullptr,nullptr,&base),"Create triple-buffered swap chain");
        check(base.As(&chain),"Get swap chain latency interface");
        check(chain->SetMaximumFrameLatency(2),"Set bounded frame latency");
        auto makeShader=[](const char* entry,const char* profile) {
            ComPtr<ID3DBlob> code,errors;
            check(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,entry,profile,
                D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors),"Compile presentation shader");
            return code;
        };
        auto vc=makeShader("vertex","vs_4_0"),pc=makeShader("pixel","ps_4_0");
        check(device->CreateVertexShader(vc->GetBufferPointer(),vc->GetBufferSize(),nullptr,&vs),"Create vertex shader");
        check(device->CreatePixelShader(pc->GetBufferPointer(),pc->GetBufferSize(),nullptr,&ps),"Create pixel shader");
        D3D11_SAMPLER_DESC sd{};sd.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc=D3D11_COMPARISON_NEVER;sd.MaxAnisotropy=1;sd.MaxLOD=D3D11_FLOAT32_MAX;
        check(device->CreateSamplerState(&sd,&sampler),"Create video sampler");
        D3D11_BUFFER_DESC cd{};cd.ByteWidth=16;cd.Usage=D3D11_USAGE_DEFAULT;cd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        check(device->CreateBuffer(&cd,nullptr,&viewConstants),"Create viewport constants");
        makeTarget();
        // Acquire only after all throwing initialization, so destructor closes handle.
        latency=chain->GetFrameLatencyWaitableObject();
        if(!latency)throw std::runtime_error("Swap chain has no frame latency handle");
    }
    ~Impl() {
        if(context){context->ClearState();context->Flush();}
        if(latency)CloseHandle(latency);
    }
    void makeTarget() {
        ComPtr<ID3D11Texture2D> back;
        check(chain->GetBuffer(0,IID_PPV_ARGS(back.GetAddressOf())),"Get back buffer");
        check(device->CreateRenderTargetView(back.Get(),nullptr,&target),"Create back-buffer target");
    }
    void resize(unsigned w,unsigned h) {
        if(width==w&&height==h)return;
        context->OMSetRenderTargets(0,nullptr,nullptr);target.Reset();
        check(chain->ResizeBuffers(buffers,w,h,DXGI_FORMAT_B8G8R8A8_UNORM,flags),"Resize triple buffers");
        width=w;height=h;makeTarget();
    }
    void upload(const std::shared_ptr<const Frame>& f) {
        if(!f||f==uploaded)return;
        if(!f->width||!f->height||f->width>4096||f->height>2160||
           f->bgra.size()!=size_t(f->width)*f->height)throw std::runtime_error("Invalid BGRA frame");
        if(tw!=f->width||th!=f->height) {
            ID3D11ShaderResourceView* nil=nullptr;context->PSSetShaderResources(0,1,&nil);
            textureView.Reset();texture.Reset();
            D3D11_TEXTURE2D_DESC d{};d.Width=f->width;d.Height=f->height;d.MipLevels=1;d.ArraySize=1;
            d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.SampleDesc.Count=1;d.Usage=D3D11_USAGE_DYNAMIC;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
            check(device->CreateTexture2D(&d,nullptr,&texture),"Create frame texture");
            check(device->CreateShaderResourceView(texture.Get(),nullptr,&textureView),"Create frame texture view");
            tw=f->width;th=f->height;
        }
        D3D11_MAPPED_SUBRESOURCE dst{};
        // WRITE_DISCARD gives the driver freedom to rename storage rather than overwrite a sampled frame.
        check(context->Map(texture.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&dst),"Map frame texture");
        auto* source=reinterpret_cast<const uint8_t*>(f->bgra.data());auto* dest=static_cast<uint8_t*>(dst.pData);
        const size_t row=size_t(tw)*4;
        for(unsigned y=0;y<th;++y)std::memcpy(dest+size_t(y)*dst.RowPitch,source+size_t(y)*row,row);
        context->Unmap(texture.Get(),0);uploaded=f;
    }
    Result render(const std::shared_ptr<const Frame>& f,double zoom,double panX,double panY) {
        RECT r{};GetClientRect(window,&r);
        if(r.right<=0||r.bottom<=0||IsIconic(GetAncestor(window,GA_ROOT)))return Result::Deferred;
        if(occluded) {
            HRESULT hr=chain->Present(0,DXGI_PRESENT_TEST);
            if(hr==DXGI_STATUS_OCCLUDED)return Result::Deferred;
            check(hr,"Test swap chain visibility");occluded=false;
        }
        if(!permit) {
            DWORD wait=WaitForSingleObject(latency,0);
            if(wait==WAIT_TIMEOUT)return Result::Deferred;
            if(wait!=WAIT_OBJECT_0)throw std::runtime_error("Frame latency wait failed");
            permit=true;
        }
        resize(unsigned(r.right),unsigned(r.bottom));
        upload(f);
        // Clear only the off-screen back buffer; never erase the visible canvas.
        constexpr float black[4]={0,0,0,1};
        ID3D11RenderTargetView* rt=target.Get();
        context->OMSetRenderTargets(1,&rt,nullptr);context->ClearRenderTargetView(rt,black);
        if(f) {
            auto v=Viewport::fit(width,height,f->width,f->height,zoom,panX,panY);
            // Clip the large zoomed rectangle before setting the D3D viewport.
            double left=std::clamp(v.x,0.0,double(width)),top=std::clamp(v.y,0.0,double(height));
            double right=std::clamp(v.x+v.w,left,double(width)),bottom=std::clamp(v.y+v.h,top,double(height));
            float uv[4]={float((left-v.x)/v.w),float((top-v.y)/v.h),float((right-left)/v.w),float((bottom-top)/v.h)};
            context->UpdateSubresource(viewConstants.Get(),0,nullptr,uv,0,0);
            auto* cb=viewConstants.Get();context->PSSetConstantBuffers(0,1,&cb);
            D3D11_VIEWPORT vp{};vp.TopLeftX=float(left);vp.TopLeftY=float(top);vp.Width=float(right-left);vp.Height=float(bottom-top);vp.MaxDepth=1;
            context->RSSetViewports(1,&vp);context->IASetInputLayout(nullptr);
            context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            context->VSSetShader(vs.Get(),nullptr,0);context->PSSetShader(ps.Get(),nullptr,0);
            auto* srv=textureView.Get();auto* sp=sampler.Get();
            context->PSSetShaderResources(0,1,&srv);context->PSSetSamplers(0,1,&sp);
            context->Draw(3,0);
            ID3D11ShaderResourceView* nil=nullptr;context->PSSetShaderResources(0,1,&nil);
        }else uploaded.reset();
        HRESULT hr=chain->Present(1,DXGI_PRESENT_DO_NOT_WAIT);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return Result::Deferred;
        if(hr==DXGI_STATUS_OCCLUDED){occluded=true;return Result::Deferred;}
        check(hr,"Present triple buffer");permit=false;
        return Result::Presented;
    }
};
Presenter::Presenter(HWND window,bool forceWarp):p_(std::make_unique<Impl>(window,forceWarp)){}
Presenter::~Presenter()=default;
Presenter::Result Presenter::render(const std::shared_ptr<const Frame>& frame,double zoom,double panX,double panY) {
    try{return p_->render(frame,zoom,panX,panY);}
    catch(const std::exception& e){std::string a=e.what();p_->error.assign(a.begin(),a.end());return Result::Failed;}
}
unsigned Presenter::bufferCount()const {DXGI_SWAP_CHAIN_DESC1 d{};return SUCCEEDED(p_->chain->GetDesc1(&d))?d.BufferCount:0;}
const wchar_t* Presenter::backend()const{return p_->warp?L"D3D11 WARP / 3 buffers":L"D3D11 GPU / 3 buffers";}
std::wstring Presenter::error()const{return p_->error;}
}
