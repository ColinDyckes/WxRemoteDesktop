#pragma once
#include "decoded_frame.hpp"
#include <memory>
#include <string>
#include <windows.h>

namespace wxrd::video {
// Only called by the HWND-owning thread. The decoder publishes immutable frames.
class Presenter {
    struct Impl;
    std::unique_ptr<Impl> p_;
public:
    enum class Result { Presented, Deferred, Failed };
    explicit Presenter(HWND canvas,bool forceWarp=false);
    ~Presenter();
    Presenter(const Presenter&)=delete;
    Presenter& operator=(const Presenter&)=delete;
    // A deferred present retains the current front buffer; retry with latest frame.
    Result render(const std::shared_ptr<const DecodedFrame>& frame,double zoom=1,double panX=0,double panY=0);
    unsigned bufferCount() const;
    ID3D11Device* decoderDevice() const;
    ID3D11Device* renderingDevice() const;
    std::wstring adapterName() const;
    const wchar_t* backend() const;
    std::wstring error() const;
};
}
