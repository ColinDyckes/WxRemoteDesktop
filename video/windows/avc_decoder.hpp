#pragma once
#include "decoded_frame.hpp"
#include <functional>
#include <memory>
#include <vector>

namespace wxrd::video {
class AvcDecoder {
    struct Impl;
    std::unique_ptr<Impl> p_;
public:
    AvcDecoder(unsigned width,unsigned height,unsigned fps,ID3D11Device* device=nullptr);
    ~AvcDecoder();
    AvcDecoder(const AvcDecoder&)=delete;
    AvcDecoder& operator=(const AvcDecoder&)=delete;
    void resync();
    void push(const std::vector<std::uint8_t>& au,
              const std::function<void(DecodedFrame&&)>& emit);
};
}
