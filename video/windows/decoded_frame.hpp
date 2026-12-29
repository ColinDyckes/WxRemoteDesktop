#pragma once
#include "../frame.hpp"
#include <utility>
#include <d3d11.h>
#include <mfidl.h>
#include <wrl/client.h>
namespace wxrd::video {
// The sample owns the decoder surface allocation. Keep it alive until the
// presenter has submitted the GPU copy (or the frame has been superseded).
struct DecodedFrame : Frame {
    Microsoft::WRL::ComPtr<IMFSample> sample;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> surface;
    UINT subresource=0;
    DecodedFrame()=default;
    explicit DecodedFrame(Frame&& cpu):Frame(std::move(cpu)){}
    bool gpu()const{return surface.Get()!=nullptr;}
};
}
