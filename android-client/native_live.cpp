#include "native_live.hpp"
#include <QJniEnvironment>
#include <android/native_window_jni.h>
#include <android/surface_texture_jni.h>
#include <jni.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <unordered_map>
#include <chrono>
using namespace std::chrono_literals;
namespace {
// Stable registry IDs, adapted from Wx Player: late Java callbacks are safe.
std::mutex registryMutex;
std::unordered_map<int64_t,std::weak_ptr<NativeLiveRenderer::Signal>> registry;
std::atomic<int64_t> nextId{1};
// Shader compilation and EGL ownership adapted from Wx Player NativeScrub.cpp.
const char* vert="attribute vec2 p; attribute vec2 uv; varying vec2 t; uniform mat4 m; void main(){gl_Position=vec4(p,0.,1.);t=(m*vec4(uv,0.,1.)).xy;}";
const char* frag="#extension GL_OES_EGL_image_external : require\nprecision mediump float; varying vec2 t; uniform samplerExternalOES s; void main(){gl_FragColor=texture2D(s,t);}";
GLuint program(){
    auto compile=[](GLenum type,const char* source){
        GLuint s=glCreateShader(type);glShaderSource(s,1,&source,nullptr);glCompileShader(s);
        GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
        if(!ok){glDeleteShader(s);return GLuint(0);}return s;
    };
    GLuint a=compile(GL_VERTEX_SHADER,vert),b=compile(GL_FRAGMENT_SHADER,frag);
    if(!a||!b){if(a)glDeleteShader(a);if(b)glDeleteShader(b);return 0;}
    GLuint p=glCreateProgram();glAttachShader(p,a);glAttachShader(p,b);
    glBindAttribLocation(p,0,"p");glBindAttribLocation(p,1,"uv");glLinkProgram(p);
    glDeleteShader(a);glDeleteShader(b);GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if(!ok){glDeleteProgram(p);return 0;}return p;
}
void draw(GLuint p,GLuint tex,const float* matrix,const wxrd::VideoQuad& q){
    const float quad[]={q.left,q.bottom,q.u0,q.v0,q.right,q.bottom,q.u1,q.v0,
                        q.left,q.top,q.u0,q.v1,q.right,q.top,q.u1,q.v1};
    glUseProgram(p);glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_EXTERNAL_OES,tex);
    glUniform1i(glGetUniformLocation(p,"s"),0);
    glUniformMatrix4fv(glGetUniformLocation(p,"m"),1,GL_FALSE,matrix);
    glBindBuffer(GL_ARRAY_BUFFER,0);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,4*sizeof(float),quad);
    glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,4*sizeof(float),quad+2);
    glEnableVertexAttribArray(0);glEnableVertexAttribArray(1);glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    glDisableVertexAttribArray(0);glDisableVertexAttribArray(1);
}
}
extern "C" JNIEXPORT void JNICALL Java_com_colindyckes_wxwidgets_WxLiveInput_nativeFrame(JNIEnv*,jclass,jlong id){
    std::shared_ptr<NativeLiveRenderer::Signal> s;
    {std::lock_guard<std::mutex> l(registryMutex);auto it=registry.find(id);if(it!=registry.end())s=it->second.lock();}
    if(s){std::lock_guard<std::mutex> l(s->mutex);if(!s->quit){++s->frames;s->cv.notify_all();}}
}
bool NativeLiveRenderer::start(const QJniObject& output,int w,int h,const wxrd::VideoQuad& q){
    stop();if(!output.isValid())return false;
    signal_=std::make_shared<Signal>();signal_->quad=q;
    gate_=std::make_shared<wxrd::LiveFrameGate>();
    swaps=callbacks=viewportSwaps=0;maxSwapMs=0;
    registryId_=nextId.fetch_add(1);
    {std::lock_guard<std::mutex> l(registryMutex);registry[registryId_]=signal_;}
    inputOwner_=QJniObject("com/colindyckes/wxwidgets/WxLiveInput","(JII)V",jlong(registryId_),jint(w),jint(h));
    auto tex=inputOwner_.callObjectMethod("texture","()Landroid/graphics/SurfaceTexture;");
    QJniEnvironment env;
    if(tex.isValid())input_=ASurfaceTexture_fromSurfaceTexture(env.jniEnv(),tex.object<jobject>());
    output_=ANativeWindow_fromSurface(env.jniEnv(),output.object<jobject>());
    if(!input_||!output_){std::lock_guard<std::mutex> l(signal_->mutex);signal_->error="Native input/output surface unavailable";return false;}
    thread_=std::thread([this]{render();});
    std::unique_lock<std::mutex> l(signal_->mutex);
    if(!signal_->cv.wait_for(l,3s,[&]{return signal_->initialised;})){
        signal_->error="Native EGL setup timed out";return false;
    }
    return signal_->ready;
}
void NativeLiveRenderer::offer(const wxrd::VideoQuad& q){
    if(!signal_)return;
    std::lock_guard<std::mutex> l(signal_->mutex);
    signal_->quad=q;++signal_->viewVersion;signal_->cv.notify_all();
}
std::string NativeLiveRenderer::errorText() const{
    if(!signal_)return {};
    std::lock_guard<std::mutex> l(signal_->mutex);return signal_->error;
}
void NativeLiveRenderer::stop(){
    if(signal_){std::lock_guard<std::mutex> l(signal_->mutex);signal_->quit=true;signal_->cv.notify_all();}
    if(registryId_){std::lock_guard<std::mutex> l(registryMutex);registry.erase(registryId_);registryId_=0;}
    if(thread_.joinable())thread_.join();
    if(codecWindow_){ANativeWindow_release(codecWindow_);codecWindow_=nullptr;}
    if(input_){ASurfaceTexture_release(input_);input_=nullptr;}
    if(output_){ANativeWindow_release(output_);output_=nullptr;}
    if(inputOwner_.isValid())inputOwner_.callMethod<void>("close");
    inputOwner_=QJniObject();signal_.reset();gate_.reset();
}
void NativeLiveRenderer::render(){
    auto s=signal_;auto gate=gate_;
    EGLDisplay d=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLConfig cfg=nullptr;EGLContext c=EGL_NO_CONTEXT;EGLSurface surf=EGL_NO_SURFACE;
    EGLint count=0;
    const EGLint attrs[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    const EGLint ctx[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    GLuint external=0,pe=0;bool attached=false,current=false;
    auto fail=[&](const char* why){std::lock_guard<std::mutex> l(s->mutex);s->error=why;s->quit=true;s->initialised=true;s->cv.notify_all();};
    if(d!=EGL_NO_DISPLAY&&eglInitialize(d,nullptr,nullptr)&&eglChooseConfig(d,attrs,&cfg,1,&count)&&count){
        EGLint visual=0;eglGetConfigAttrib(d,cfg,EGL_NATIVE_VISUAL_ID,&visual);
        ANativeWindow_setBuffersGeometry(output_,0,0,visual);
        c=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ctx);surf=eglCreateWindowSurface(d,cfg,output_,nullptr);
    }
    if(c!=EGL_NO_CONTEXT&&surf!=EGL_NO_SURFACE&&(current=eglMakeCurrent(d,surf,surf,c))){
        eglSwapInterval(d,0);glGenTextures(1,&external);
        attached=ASurfaceTexture_attachToGLContext(input_,external)==0;
        if(attached){
            glBindTexture(GL_TEXTURE_EXTERNAL_OES,external);
            glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            pe=program();codecWindow_=ASurfaceTexture_acquireANativeWindow(input_);
        }
    }
    {
        std::lock_guard<std::mutex> l(s->mutex);
        s->ready=attached&&pe&&codecWindow_;s->initialised=true;
        if(!s->ready)s->error="Native EGL/SurfaceTexture setup failed";
        s->cv.notify_all();
    }
    if(s->ready){
        uint64_t seenFrames=0,seenView=0;
        int64_t lastStamp=-1;float matrix[16]{};
        bool haveFrame=false;
        while(true){
            wxrd::VideoQuad quad;bool incoming=false,viewChanged=false;
            {
                std::unique_lock<std::mutex> l(s->mutex);
                s->cv.wait_for(l,20ms,[&]{return s->quit||s->frames!=seenFrames||s->viewVersion!=seenView;});
                if(s->quit)break;
                incoming=s->frames!=seenFrames;viewChanged=s->viewVersion!=seenView;
                seenFrames=s->frames;seenView=s->viewVersion;quad=s->quad;
            }
            if(!incoming&&!viewChanged){
                if(gate->busy()&&gate->age(wxrd::monotonicMs())>2000){fail("Native frame callback timed out");break;}
                continue;
            }
            bool newFrame=false;
            if(incoming){
                callbacks=seenFrames;
                if(ASurfaceTexture_updateTexImage(input_)!=0){fail("Native texture acquisition failed");break;}
                const auto stamp=ASurfaceTexture_getTimestamp(input_);
                if(stamp>0&&stamp!=lastStamp){
                    lastStamp=stamp;ASurfaceTexture_getTransformMatrix(input_,matrix);
                    haveFrame=true;newFrame=true;textures_.mark();
                }
            }
            if(haveFrame&&(newFrame||viewChanged)){
                EGLint sw=0,sh=0;eglQuerySurface(d,surf,EGL_WIDTH,&sw);eglQuerySurface(d,surf,EGL_HEIGHT,&sh);
                if(sw<=0||sh<=0){fail("Native output dimensions invalid");break;}
                glBindFramebuffer(GL_FRAMEBUFFER,0);glViewport(0,0,sw,sh);
                glClearColor(0.025f,0.035f,0.05f,1);glClear(GL_COLOR_BUFFER_BIT);draw(pe,external,matrix,quad);paints_.mark();
                // Complete the selected frame before taking another codec buffer.
                auto start=wxrd::monotonicMs();
                if(!eglSwapBuffers(d,surf)){fail("Native EGL swap/output surface lost");break;}
                auto elapsed=wxrd::monotonicMs()-start;
                if(elapsed>maxSwapMs.load())maxSwapMs=elapsed;
                ++swaps;
                if(newFrame)presented_.mark();else ++viewportSwaps;
            }
            // Callback acquired and any draw/swap completed; next release may proceed.
            if(incoming)gate->complete();
        }
    }
    gate->close();
    if(current){
        if(pe)glDeleteProgram(pe);
        if(attached)ASurfaceTexture_detachFromGLContext(input_);
        else if(external)glDeleteTextures(1,&external);
        eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    }
    if(surf!=EGL_NO_SURFACE)eglDestroySurface(d,surf);
    if(c!=EGL_NO_CONTEXT)eglDestroyContext(d,c);
    // Shared process EGL display belongs to Qt too: do not eglTerminate.
}
