#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <wrl/client.h>
#include <cstring>
#include <cstdio>
#include "avc_decoder.hpp"

namespace wxrd::video {
using Microsoft::WRL::ComPtr;
static void check(HRESULT hr,const char* stage) {
    if(FAILED(hr)) {
        char s[160]; std::snprintf(s,sizeof(s),"%s (HRESULT 0x%08lX)",stage,static_cast<unsigned long>(hr));
        throw std::runtime_error(s);
    }
}
struct AvcDecoder::Impl {
    ComPtr<IMFTransform> mft;
    ComPtr<IMFDXGIDeviceManager> manager;
    unsigned width,height,rate,pitch=0,rows=0;
    LONGLONG index=0;
    // The built-in synchronous decoder avoids extra dependencies.
    Impl(unsigned w,unsigned h,unsigned f,ID3D11Device* device):width(w),height(h),rate(f) {
        const CLSID decoder={0x62CE7E72,0x4C71,0x4D20,{0xB1,0x5D,0x45,0x28,0x31,0xA8,0x7D,0x9D}};
        check(CoCreateInstance(decoder,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(mft.GetAddressOf())),"Create AVC decoder");
        ComPtr<IMFAttributes> attributes;
        if(SUCCEEDED(mft->GetAttributes(&attributes)))attributes->SetUINT32(MF_LOW_LATENCY,TRUE);
        if(device){
            UINT32 aware=0,token=0;
            if(!attributes||FAILED(attributes->GetUINT32(MF_SA_D3D11_AWARE,&aware))||!aware)
                throw std::runtime_error("AVC decoder is not D3D11 aware");
            check(MFCreateDXGIDeviceManager(&token,&manager),"Create DXGI device manager");
            check(manager->ResetDevice(device,token),"Bind decoder D3D11 device");
            check(mft->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER,reinterpret_cast<ULONG_PTR>(manager.Get())),
                "Enable D3D11 DXVA");
        }
        ComPtr<IMFMediaType> in;
        check(MFCreateMediaType(&in),"Create input type");
        check(in->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video),"Input major type");
        check(in->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_H264),"Input AVC subtype");
        check(MFSetAttributeSize(in.Get(),MF_MT_FRAME_SIZE,w,h),"Input frame size");
        check(MFSetAttributeRatio(in.Get(),MF_MT_FRAME_RATE,f,1),"Input frame rate");
        check(in->SetUINT32(MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive),"Input scan mode");
        check(mft->SetInputType(0,in.Get(),0),"Set AVC input");
        outputType();
        check(mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING,0),"Begin streaming");
        check(mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM,0),"Start stream");
    }
    ~Impl() {if(mft) {mft->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH,0);mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING,0);if(manager)mft->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER,0);}}
    void outputType() {
        for(DWORD i=0;;++i) {
            ComPtr<IMFMediaType> t;
            HRESULT hr=mft->GetOutputAvailableType(0,i,&t);
            if(hr==MF_E_NO_MORE_TYPES) throw std::runtime_error("Decoder did not offer NV12");
            check(hr,"Query decoder output");
            GUID format{};
            if(FAILED(t->GetGUID(MF_MT_SUBTYPE,&format)) || format!=MFVideoFormat_NV12) continue;
            check(mft->SetOutputType(0,t.Get(),0),"Set NV12 output");
            UINT32 w=0,h=0,s=0;
            check(MFGetAttributeSize(t.Get(),MF_MT_FRAME_SIZE,&w,&h),"Decoded size");
            if(w<width || h<height || w>8192 || h>4096) throw std::runtime_error("Unexpected decoder size");
            rows=h;pitch=SUCCEEDED(t->GetUINT32(MF_MT_DEFAULT_STRIDE,&s))?s:w;
            if(pitch<w||pitch>8192) throw std::runtime_error("Unexpected decoder stride");
            return;
        }
    }
    static ComPtr<IMFSample> sample(DWORD length,DWORD alignment=0) {
        ComPtr<IMFSample> s;ComPtr<IMFMediaBuffer> b;
        check(MFCreateSample(&s),"Create sample");
        check(alignment?MFCreateAlignedMemoryBuffer(length,alignment-1,&b):MFCreateMemoryBuffer(length,&b),"Create sample buffer");
        check(s->AddBuffer(b.Get()),"Add sample buffer");return s;
    }
    DecodedFrame convert(IMFSample* s) {
        if(manager){
            ComPtr<IMFMediaBuffer> buffer;ComPtr<IMFDXGIBuffer> dxgi;
            if(SUCCEEDED(s->GetBufferByIndex(0,&buffer))&&SUCCEEDED(buffer.As(&dxgi))){
                DecodedFrame f;f.width=width;f.height=height;
                check(dxgi->GetResource(IID_PPV_ARGS(f.surface.GetAddressOf())),"Get GPU decoder surface");
                check(dxgi->GetSubresourceIndex(&f.subresource),"Get decoder surface index");
                D3D11_TEXTURE2D_DESC d{};f.surface->GetDesc(&d);
                if(d.Format!=DXGI_FORMAT_NV12||d.Width<width||d.Height<height||f.subresource>=d.ArraySize*d.MipLevels)
                    throw std::runtime_error("Unexpected DXVA NV12 texture layout");
                f.sample=s;return f;
            }
            // A DXVA session returning system memory is not a GPU-native path.
            // Fall back explicitly rather than reporting hardware decoding.
            throw std::runtime_error("Decoder did not supply a DXGI surface");
        }
        ComPtr<IMFMediaBuffer> b;
        check(s->ConvertToContiguousBuffer(&b),"Get decoded buffer");
        ComPtr<IMF2DBuffer> b2;
        if(SUCCEEDED(b.As(&b2))) {
            DWORD length=0;check(b2->GetContiguousLength(&length),"Get contiguous NV12 length");
            std::vector<std::uint8_t> data(length);
            check(b2->ContiguousCopyTo(data.data(),length),"Copy NV12");
            ComPtr<IMFMediaType> type;
            UINT32 w=0,h=0;
            check(mft->GetOutputCurrentType(0,&type),"Get current output type");
            check(MFGetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,&w,&h),"Get contiguous size");
            return DecodedFrame(nv12ToBgra(data.data(),data.size(),w,h,width,height));
        }
        BYTE* p=nullptr;DWORD maximum=0,length=0;
        check(b->Lock(&p,&maximum,&length),"Lock NV12");
        try {
            auto result=nv12ToBgra(p,length,pitch,rows,width,height);
            b->Unlock();return DecodedFrame(std::move(result));
        } catch(...) {b->Unlock();throw;}
    }
    void drain(const std::function<void(DecodedFrame&&)>& emit) {
        for(;;) {
            MFT_OUTPUT_STREAM_INFO info{};
            check(mft->GetOutputStreamInfo(0,&info),"Get output buffers");
            ComPtr<IMFSample> own;
            if(!(info.dwFlags&MFT_OUTPUT_STREAM_PROVIDES_SAMPLES)&&!(manager&&(info.dwFlags&MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)))
                own=sample(std::max<DWORD>(info.cbSize,DWORD(std::size_t(pitch)*rows*3/2)),info.cbAlignment);
            MFT_OUTPUT_DATA_BUFFER out{};out.dwStreamID=0;out.pSample=own.Get();DWORD status=0;
            HRESULT hr=mft->ProcessOutput(0,1,&out,&status);
            if(out.pEvents) out.pEvents->Release();
            ComPtr<IMFSample> provided;
            if(out.pSample && out.pSample!=own.Get()) provided.Attach(out.pSample);
            if(hr==MF_E_TRANSFORM_NEED_MORE_INPUT)return;
            if(hr==MF_E_TRANSFORM_STREAM_CHANGE){outputType();continue;}
            check(hr,"Decode output");
            if(out.pSample && !(out.dwStatus&MFT_OUTPUT_DATA_BUFFER_NO_SAMPLE)) emit(convert(out.pSample));
        }
    }
    void resync(){check(mft->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH,0),"Flush decoder references");check(mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM,0),"Restart decoder stream");}
    void push(const std::vector<std::uint8_t>& au,const std::function<void(DecodedFrame&&)>& emit) {
        auto s=sample(DWORD(au.size()));
        ComPtr<IMFMediaBuffer> b;check(s->GetBufferByIndex(0,&b),"Get AVC buffer");
        BYTE* p=nullptr;check(b->Lock(&p,nullptr,nullptr),"Lock AVC input");
        std::memcpy(p,au.data(),au.size());b->Unlock();
        check(b->SetCurrentLength(DWORD(au.size())),"Set AVC length");
        check(s->SetSampleTime(index*10000000/rate),"Set sample time");
        check(s->SetSampleDuration(10000000/rate),"Set sample duration");
        HRESULT hr=mft->ProcessInput(0,s.Get(),0);
        if(hr==MF_E_NOTACCEPTING){drain(emit);hr=mft->ProcessInput(0,s.Get(),0);}
        check(hr,"Submit AVC input");++index;drain(emit);
    }
};
AvcDecoder::AvcDecoder(unsigned w,unsigned h,unsigned f,ID3D11Device* device):p_(std::make_unique<Impl>(w,h,f,device)){}
AvcDecoder::~AvcDecoder()=default;
void AvcDecoder::resync(){p_->resync();}
void AvcDecoder::push(const std::vector<std::uint8_t>& au,const std::function<void(DecodedFrame&&)>& emit){p_->push(au,emit);}
}
