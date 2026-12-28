#pragma once
#include "../common/client_flow.hpp"
#include "../common/diagnostics.hpp"
#include "../common/live_frame_gate.hpp"
#include <QJniObject>
#include <android/native_window.h>
#include <android/surface_texture.h>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <string>

// Live adaptation of Wx Player V0.1.35's dedicated native EGL renderer.
// No seek targets, file cache or extractor; input is ordered network AUs.
class NativeLiveRenderer {
public:
    struct Signal {
        std::mutex mutex;
        std::condition_variable cv;
        bool quit=false,ready=false,initialised=false;
        uint64_t frames=0,viewVersion=0;
        wxrd::VideoQuad quad{-1,-1,1,1,0,0,1,1};
        std::string error;
    };
private:
    std::shared_ptr<Signal> signal_;
    std::shared_ptr<wxrd::LiveFrameGate> gate_;
    std::thread thread_;
    QJniObject inputOwner_;
    ASurfaceTexture* input_=nullptr;
    ANativeWindow* output_=nullptr;
    ANativeWindow* codecWindow_=nullptr;
    int64_t registryId_=0;
    wxrd::Stage &textures_,&presented_,&paints_;
    void render();
public:
    std::atomic<uint64_t> swaps{0},callbacks{0},viewportSwaps{0};
    std::atomic<int64_t> maxSwapMs{0};
    NativeLiveRenderer(wxrd::Stage& t,wxrd::Stage& p,wxrd::Stage& a):textures_(t),presented_(p),paints_(a){}
    ~NativeLiveRenderer(){stop();}
    bool start(const QJniObject& output,int w,int h,const wxrd::VideoQuad& quad);
    void stop();
    ANativeWindow* codecWindow() const{return codecWindow_;}
    std::shared_ptr<wxrd::LiveFrameGate> gate() const{return gate_;}
    void offer(const wxrd::VideoQuad& quad);
    std::string errorText() const;
};
