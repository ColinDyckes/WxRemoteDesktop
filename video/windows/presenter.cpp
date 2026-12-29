#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "presenter.hpp"
#include "../../common/protocol.hpp"
#include <d3d11.h>
#include <d3d10.h>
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
Texture2D chroma : register(t1);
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
float4 nv12(Output i) : SV_TARGET {
    float2 uv=uvOffset+i.uv*uvScale;
    float y=max(0,image.Sample(linearSampler,uv).r-16.0/255.0)*1.164383;
    float2 c=chroma.Sample(linearSampler,uv).rg-128.0/255.0;
    return float4(saturate(float3(y+1.792741*c.y,y-.213249*c.x-.532909*c.y,y+2.112402*c.x)),1);
}
)";
struct Presenter::Impl {
    HWND window;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain2> chain;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps,nv12ps;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Buffer> viewConstants;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> textureView,chromaView;
    bool videoCapable=false,gpuTexture=false;
    std::wstring adapterLabel;
    HANDLE latency=nullptr;
    bool warp=false,permit=false,occluded=false;
    unsigned width=0,height=0,tw=0,th=0;
    std::shared_ptr<const DecodedFrame> uploaded;
    std::wstring error;
    Impl(HWND h,bool forceWarp):window(h) {
        if(!forceWarp) {
            HRESULT hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT|D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
                nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context);
            if(FAILED(hr)){device.Reset();context.Reset();hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context);}
            warp=FAILED(hr);
        }else warp=true;
        if(warp) {
            device.Reset();context.Reset();
            check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context),"Create D3D11 WARP device");
        }
        // Media Foundation and the UI share the same immediate context.
        auto compatible=[](ID3D11Device* d,ID3D11DeviceContext* c){
            ComPtr<ID3D10Multithread> multi;ComPtr<ID3D11VideoDevice> video;
            if(FAILED(c->QueryInterface(IID_PPV_ARGS(multi.GetAddressOf())))||
               FAILED(d->QueryInterface(IID_PPV_ARGS(video.GetAddressOf()))))return false;
            const GUID h264={0x1b81be68,0xa0c7,0x11d3,{0xb9,0x84,0x00,0xc0,0x4f,0x2e,0x73,0xc5}};
            BOOL supported=FALSE;
            for(UINT i=0;i<video->GetVideoDecoderProfileCount();++i){
                GUID profile{};if(SUCCEEDED(video->GetVideoDecoderProfile(i,&profile))&&profile==h264&&
                    SUCCEEDED(video->CheckVideoDecoderFormat(&profile,DXGI_FORMAT_NV12,&supported))&&supported){
                    multi->SetMultithreadProtected(TRUE);return true;
                }
            }
            return false;
        };
        if(!warp)videoCapable=compatible(device.Get(),context.Get());
        // Try other physical adapters if the default adapter lacks AVC DXVA.
        if(!forceWarp&&!videoCapable){
            ComPtr<IDXGIFactory1> f;
            if(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(f.GetAddressOf())))){
                for(UINT i=0;;++i){
                    ComPtr<IDXGIAdapter1> a;HRESULT hr=f->EnumAdapters1(i,&a);
                    if(FAILED(hr))break;
                    DXGI_ADAPTER_DESC1 ad{};if(FAILED(a->GetDesc1(&ad))||(ad.Flags&DXGI_ADAPTER_FLAG_SOFTWARE))continue;
                    ComPtr<ID3D11Device> d;ComPtr<ID3D11DeviceContext> c;
                    if(SUCCEEDED(D3D11CreateDevice(a.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,
                       D3D11_CREATE_DEVICE_BGRA_SUPPORT|D3D11_CREATE_DEVICE_VIDEO_SUPPORT,nullptr,0,D3D11_SDK_VERSION,
                       &d,nullptr,&c))&&compatible(d.Get(),c.Get())){
                        device=std::move(d);context=std::move(c);warp=false;videoCapable=true;break;
                    }
                }
            }
        }
        ComPtr<IDXGIDevice> dxgi;check(device.As(&dxgi),"Get DXGI device");
        ComPtr<IDXGIAdapter> adapter;check(dxgi->GetAdapter(&adapter),"Get DXGI adapter");
        DXGI_ADAPTER_DESC adapterDesc{};if(SUCCEEDED(adapter->GetDesc(&adapterDesc)))adapterLabel=adapterDesc.Description;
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
        auto vc=makeShader("vertex","vs_4_0"),pc=makeShader("pixel","ps_4_0"),nc=makeShader("nv12","ps_4_0");
        check(device->CreateVertexShader(vc->GetBufferPointer(),vc->GetBufferSize(),nullptr,&vs),"Create vertex shader");
        check(device->CreatePixelShader(pc->GetBufferPointer(),pc->GetBufferSize(),nullptr,&ps),"Create pixel shader");
        check(device->CreatePixelShader(nc->GetBufferPointer(),nc->GetBufferSize(),nullptr,&nv12ps),"Create NV12 colour shader");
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
    void upload(const std::shared_ptr<const DecodedFrame>& f) {
        if(!f||f==uploaded)return;
        if(f->gpu()){
            D3D11_TEXTURE2D_DESC d{};f->surface->GetDesc(&d);
            if(d.Format!=DXGI_FORMAT_NV12||d.Width<f->width||d.Height<f->height||d.MipLevels!=1||f->subresource>=d.ArraySize)
                throw std::runtime_error("Invalid GPU NV12 frame");
            ComPtr<ID3D11Device> owner;f->surface->GetDevice(&owner);
            if(owner.Get()!=device.Get())throw std::runtime_error("Decoder and presenter devices differ");
            if(!gpuTexture||!texture||!textureView||!chromaView||tw!=d.Width||th!=d.Height){
                textureView.Reset();chromaView.Reset();texture.Reset();
                D3D11_TEXTURE2D_DESC copy{};copy.Width=d.Width;copy.Height=d.Height;copy.MipLevels=1;copy.ArraySize=1;
                copy.Format=DXGI_FORMAT_NV12;copy.SampleDesc.Count=1;copy.Usage=D3D11_USAGE_DEFAULT;
                copy.BindFlags=D3D11_BIND_SHADER_RESOURCE;
                check(device->CreateTexture2D(&copy,nullptr,&texture),"Create GPU NV12 texture");
                D3D11_SHADER_RESOURCE_VIEW_DESC view{};view.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;view.Texture2D.MipLevels=1;
                view.Format=DXGI_FORMAT_R8_UNORM;check(device->CreateShaderResourceView(texture.Get(),&view,&textureView),"Create luma view");
                view.Format=DXGI_FORMAT_R8G8_UNORM;check(device->CreateShaderResourceView(texture.Get(),&view,&chromaView),"Create chroma view");
                tw=d.Width;th=d.Height;gpuTexture=true;
            }
            // Decoder textures normally have DECODER binding rather than SRV.
            // Copy only the selected slice on GPU; no CPU mapping/readback.
            context->CopySubresourceRegion(texture.Get(),0,0,0,0,f->surface.Get(),f->subresource,nullptr);
            check(device->GetDeviceRemovedReason(),"Copy GPU decoder surface");
            uploaded=f;return;
        }
        if(!f->width||!f->height||f->width>4096||f->height>2160||
           f->bgra.size()!=size_t(f->width)*f->height)throw std::runtime_error("Invalid BGRA frame");
        if(gpuTexture||!texture||!textureView||tw!=f->width||th!=f->height) {
            ID3D11ShaderResourceView* nil=nullptr;context->PSSetShaderResources(0,1,&nil);
            textureView.Reset();chromaView.Reset();texture.Reset();
            D3D11_TEXTURE2D_DESC d{};d.Width=f->width;d.Height=f->height;d.MipLevels=1;d.ArraySize=1;
            d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.SampleDesc.Count=1;d.Usage=D3D11_USAGE_DYNAMIC;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
            check(device->CreateTexture2D(&d,nullptr,&texture),"Create frame texture");
            check(device->CreateShaderResourceView(texture.Get(),nullptr,&textureView),"Create frame texture view");
            tw=f->width;th=f->height;gpuTexture=false;
        }
        D3D11_MAPPED_SUBRESOURCE dst{};
        // WRITE_DISCARD gives the driver freedom to rename storage rather than overwrite a sampled frame.
        check(context->Map(texture.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&dst),"Map frame texture");
        auto* source=reinterpret_cast<const uint8_t*>(f->bgra.data());auto* dest=static_cast<uint8_t*>(dst.pData);
        const size_t row=size_t(tw)*4;
        for(unsigned y=0;y<th;++y)std::memcpy(dest+size_t(y)*dst.RowPitch,source+size_t(y)*row,row);
        context->Unmap(texture.Get(),0);uploaded=f;
    }
    Result render(const std::shared_ptr<const DecodedFrame>& f,double zoom,double panX,double panY) {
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
            if(gpuTexture){const float sx=float(f->width)/tw,sy=float(f->height)/th;uv[0]*=sx;uv[1]*=sy;uv[2]*=sx;uv[3]*=sy;}
            context->UpdateSubresource(viewConstants.Get(),0,nullptr,uv,0,0);
            auto* cb=viewConstants.Get();context->PSSetConstantBuffers(0,1,&cb);
            D3D11_VIEWPORT vp{};vp.TopLeftX=float(left);vp.TopLeftY=float(top);vp.Width=float(right-left);vp.Height=float(bottom-top);vp.MaxDepth=1;
            context->RSSetViewports(1,&vp);context->IASetInputLayout(nullptr);
            context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            context->VSSetShader(vs.Get(),nullptr,0);context->PSSetShader(gpuTexture?nv12ps.Get():ps.Get(),nullptr,0);
            ID3D11ShaderResourceView* views[]={textureView.Get(),chromaView.Get()};auto* sp=sampler.Get();
            context->PSSetShaderResources(0,2,views);context->PSSetSamplers(0,1,&sp);
            context->Draw(3,0);
            ID3D11ShaderResourceView* nil[2]={};context->PSSetShaderResources(0,2,nil);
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
Presenter::Result Presenter::render(const std::shared_ptr<const DecodedFrame>& frame,double zoom,double panX,double panY) {
    try{return p_->render(frame,zoom,panX,panY);}
    catch(const std::exception& e){std::string a=e.what();p_->error.assign(a.begin(),a.end());return Result::Failed;}
}
ID3D11Device* Presenter::renderingDevice()const{return p_->device.Get();}
ID3D11Device* Presenter::decoderDevice()const{return p_->videoCapable?p_->device.Get():nullptr;}
std::wstring Presenter::adapterName()const{return p_->adapterLabel;}
unsigned Presenter::bufferCount()const {DXGI_SWAP_CHAIN_DESC1 d{};return SUCCEEDED(p_->chain->GetDesc1(&d))?d.BufferCount:0;}
const wchar_t* Presenter::backend()const{return p_->warp?L"D3D11 WARP / 3 buffers":L"D3D11 GPU / 3 buffers";}
std::wstring Presenter::error()const{return p_->error;}
}
