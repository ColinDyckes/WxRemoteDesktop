#pragma once
#include "../frame.hpp"
#include <functional>
#include <memory>
#include <vector>

namespace wxrd::video {
class AvcDecoder {
    struct Impl;
    std::unique_ptr<Impl> p_;
public:
    AvcDecoder(unsigned width,unsigned height,unsigned fps);
    ~AvcDecoder();
    AvcDecoder(const AvcDecoder&)=delete;
    AvcDecoder& operator=(const AvcDecoder&)=delete;
    void push(const std::vector<std::uint8_t>& au,
              const std::function<void(Frame&&)>& emit);
};
}
