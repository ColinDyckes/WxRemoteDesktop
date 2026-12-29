#pragma once
// Platform-independent decoded-frame representation and NV12 conversion.
// Host and Android retain their existing pipelines in this revision.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace wxrd::video {
struct Frame {
    unsigned width=0,height=0;
    std::vector<std::uint32_t> bgra;
};
// BT.709 limited range, suitable for the usual desktop AVC capture path.
// This baseline does not yet inspect the stream's matrix/range metadata.
inline Frame nv12ToBgra(const std::uint8_t* data,std::size_t bytes,
                        unsigned pitch,unsigned rows,unsigned width,unsigned height) {
    if(!data || !width || !height || width>4096 || height>2160 ||
       width%2 || height%2 || pitch<width || rows<height ||
       pitch>8192 || rows>4096 || pitch%2 || rows%2 ||
       bytes<std::size_t(pitch)*rows*3/2)
        throw std::runtime_error("Invalid NV12 frame layout");
    Frame f{width,height,std::vector<std::uint32_t>(std::size_t(width)*height)};
    const auto* uv=data+std::size_t(pitch)*rows;
    auto clip=[](int n){return std::uint32_t(std::clamp(n,0,255));};
    for(unsigned y=0;y<height;++y) {
        auto* out=f.bgra.data()+std::size_t(y)*width;
        auto* yp=data+std::size_t(y)*pitch;
        auto* cp=uv+std::size_t(y/2)*pitch;
        for(unsigned x=0;x<width;x+=2) {
            int u=int(cp[x])-128,v=int(cp[x+1])-128;
            int r=459*v,g=-55*u-136*v,b=541*u;
            for(unsigned k=0;k<2;++k) {
                int l=298*std::max(0,int(yp[x+k])-16);
                out[x+k]=0xff000000u | (clip((l+r+128)>>8)<<16) |
                    (clip((l+g+128)>>8)<<8) | clip((l+b+128)>>8);
            }
        }
    }
    return f;
}
}
