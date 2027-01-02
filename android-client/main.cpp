#include "wxwidgets/wxappearance.h"
#include "wxwidgets/wxappwindow.h"
#include "wxwidgets/wxform.h"
#include "decoder.hpp"
#include "native_live.hpp"
#include "stream_receiver.hpp"
#include <QThread>
#include <QRect>
#include "../common/client_flow.hpp"
#include <QOpenGLWidget>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLContext>
#include <QSurfaceFormat>
#include <QJniObject>
#include <QJniEnvironment>
#include <QMatrix4x4>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QMouseEvent>
#include <QTabletEvent>
#include <QTouchEvent>
#include <QWheelEvent>
#include <QTimer>
#include <QTcpSocket>
#include <QMessageAuthenticationCode>
#include <QRegularExpression>
#include <QSettings>
#include "target_picker.hpp"
#include "target_profiles.hpp"
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QEventPoint>
#include <QDir>
#include <QStandardPaths>
#include <QCheckBox>
#include <QSpinBox>
#include <QPushButton>
#include <QLineEdit>
#include <QHostAddress>
#include <QLineF>
#include <QCryptographicHash>
#include <QLabel>
#include <QApplication>
#include <QGuiApplication>
#include <QStyleHints>
#include <QVector2D>
#include <QDebug>
#include <android/native_window_jni.h>
#include <functional>
#include <cmath>
#include <memory>
using namespace wxrd;
#ifndef GL_TEXTURE_EXTERNAL_OES
#define GL_TEXTURE_EXTERNAL_OES 0x8D65
#endif

static int winKey(QKeyEvent* e){
    auto k=e->key();
    if(k>=Qt::Key_A&&k<=Qt::Key_Z)return 0x41+k-Qt::Key_A;
    if(k>=Qt::Key_0&&k<=Qt::Key_9)return 0x30+k-Qt::Key_0;
    if(k>=Qt::Key_F1&&k<=Qt::Key_F24)return 0x70+k-Qt::Key_F1;
    switch(k){
    case Qt::Key_Backspace:return 8;case Qt::Key_Tab:case Qt::Key_Backtab:return 9;
    case Qt::Key_Return:case Qt::Key_Enter:return 13;
    case Qt::Key_Shift:return 0x10;case Qt::Key_Control:return 0x11;case Qt::Key_Alt:case Qt::Key_AltGr:return 0x12;
    case Qt::Key_CapsLock:return 0x14;case Qt::Key_Escape:return 0x1b;case Qt::Key_Space:return 0x20;
    case Qt::Key_PageUp:return 0x21;case Qt::Key_PageDown:return 0x22;case Qt::Key_End:return 0x23;
    case Qt::Key_Home:return 0x24;case Qt::Key_Left:return 0x25;case Qt::Key_Up:return 0x26;
    case Qt::Key_Right:return 0x27;case Qt::Key_Down:return 0x28;case Qt::Key_Insert:return 0x2d;case Qt::Key_Delete:return 0x2e;
    case Qt::Key_Meta:return 0x5b;case Qt::Key_Menu:return 0x5d;case Qt::Key_NumLock:return 0x90;
    case Qt::Key_Semicolon:case Qt::Key_Colon:return 0xba;
    case Qt::Key_Equal:case Qt::Key_Plus:return 0xbb;
    case Qt::Key_Comma:case Qt::Key_Less:return 0xbc;
    case Qt::Key_Minus:case Qt::Key_Underscore:return 0xbd;
    case Qt::Key_Period:case Qt::Key_Greater:return 0xbe;
    case Qt::Key_Slash:case Qt::Key_Question:return 0xbf;
    case Qt::Key_QuoteLeft:case Qt::Key_AsciiTilde:return 0xc0;
    case Qt::Key_BracketLeft:case Qt::Key_BraceLeft:return 0xdb;
    case Qt::Key_Backslash:case Qt::Key_Bar:return 0xdc;
    case Qt::Key_BracketRight:case Qt::Key_BraceRight:return 0xdd;
    case Qt::Key_Apostrophe:case Qt::Key_QuoteDbl:return 0xde;
    default:return 0;
    }
}
static uint32_t buttonId(Qt::MouseButton b){
    switch(b){case Qt::LeftButton:return 1;case Qt::RightButton:return 2;case Qt::MiddleButton:return 3;
    case Qt::BackButton:return 4;case Qt::ForwardButton:return 5;default:return 0;}
}
class VideoView : public QOpenGLWidget, protected QOpenGLFunctions {
    GLuint texture_=0;
    QJniObject surfaceTexture_,surface_;
    ANativeWindow* native_=nullptr;
    std::unique_ptr<QOpenGLShaderProgram> shader_;
    float matrix_[16]{};
    bool nativeMode_=true;
    int nativeGeneration_=0;
    QRect nativeLayout_;
    QSize nativeWindowSize_;
    QString nativeGeometryLog_;
    int64_t nativeLayoutRetry_=0;
    std::unique_ptr<NativeLiveRenderer> liveRenderer_;
    bool haveFrame_=false, active_=false, panMode_=false, touchDown_=false, mousePan_=false, tabletPan_=false;
    uint32_t tabletButton_=0;
    QPointF last_, pinchCenter_;
    double pinchDistance_=0,zoom_=1;
    bool pinchSequence_=false,twoFingerEnabled_=true,localGesture_=false;
    uint64_t lastRequestedOutput_=0;int64_t pollUntil_=0,lastPoll_=0;
    PresentationGate presentationGate_;
    bool viewportDirty_=false,urgentPaint_=false;
    int64_t ptsStepNs_=0;
    uint64_t skippedTextures_=0;
    void requestPresentation(){
        if(!active_)return;
        if(nativeMode_&&liveRenderer_){
            const bool resized=updateNativeLayout();
            if(viewportDirty_||resized||refreshPending_||nativeLayoutRetry_){
                if(resized)nativeLayoutRetry_=monotonicMs()+100;
                else if(nativeLayoutRetry_&&monotonicMs()<nativeLayoutRetry_&&!viewportDirty_&&!refreshPending_)return;
                else nativeLayoutRetry_=0;
                liveRenderer_->offer(VideoQuad::clipped(viewport(),qMax(1,width()),qMax(1,height())));
                viewportDirty_=refreshPending_=urgentPaint_=false;
            }
            return;
        }
        auto now=monotonicMs();
        auto output=decoder.rendered.load(std::memory_order_acquire);
        if(output!=lastRequestedOutput_){lastRequestedOutput_=output;pollUntil_=now+80;}
        if((viewportDirty_||refreshPending_||now<=pollUntil_||now-lastPoll_>=100)
                &&presentationGate_.request(now,localGesture_,urgentPaint_)){
            lastPoll_=now;urgentPaint_=false;update();
        }
    }
    bool refreshPending_=false,refreshPainted_=false;
    QString refreshReason_;
    int pairA_=-1,pairB_=-1;
    void trace(QString label){
        if(eventLog)eventLog(QString("%1 | zoom=%2 pan=%3,%4 output=%5 texture=%6 present=%7")
            .arg(label).arg(zoom_,0,'f',2).arg(pan_.x(),0,'f',1).arg(pan_.y(),0,'f',1)
            .arg(qulonglong(decoder.rendered.load())).arg(qulonglong(textureUpdates.count.load())).arg(qulonglong(presented.count.load())));
    }
    void finishLocalGesture(const QString& reason){
        if(!localGesture_)return;
        localGesture_=false;refreshCanvas(reason);
    }
    qint64 lastTextureTimestamp_=-1;bool awaitingSwap_=false;
    QPointF pan_;
    int srcW_=3840,srcH_=2160;
    QTimer redraw_,hold_;
    QPointF pressPoint_;bool pressPending_=false,pressDragging_=false;
    void startPress(QPointF p){pressPoint_=p;pressPending_=true;pressDragging_=false;hold_.start(500);}
    void updatePress(QPointF p){if(pressPending_&&QLineF(pressPoint_,p).length()>8){hold_.stop();pressPending_=false;pressDragging_=true;move(pressPoint_,true);emitPacket(Button,1,1);}if(pressDragging_)move(p,true);}
    void endPress(QPointF p){hold_.stop();if(pressPending_){move(p,true);emitPacket(Button,1,1);emitPacket(Button,1,0);}else if(pressDragging_){move(p,true);emitPacket(Button,1,0);}pressPending_=pressDragging_=false;}
    void cancelPress(){hold_.stop();if(pressDragging_)emitPacket(Button,1,0);pressPending_=pressDragging_=false;}

    Viewport viewport() const {return Viewport::fit(qMax(1,width()),qMax(1,height()),srcW_,srcH_,zoom_,pan_.x(),pan_.y());}
    void identity(){for(int i=0;i<16;++i)matrix_[i]=(i%5==0?1.0f:0.0f);}
    void emitPacket(Kind k,uint32_t a=0,uint32_t b=0){if(active_&&send)send(packet(k,a,b));}
    bool move(QPointF p,bool clamp=false){auto v=viewport();if(!clamp&&!v.contains(p.x(),p.y()))return false;auto n=v.point(p.x(),p.y());emitPacket(Move,n[0],n[1]);return true;}
    void gestureZoom(double factor,QPointF previous,QPointF current){
        auto result=Viewport::gesture(qMax(1,width()),qMax(1,height()),srcW_,srcH_,zoom_,pan_.x(),pan_.y(),
            previous.x(),previous.y(),current.x(),current.y(),factor);
        zoom_=result[0];pan_=QPointF(result[1],result[2]);viewportDirty_=true;
    }
    void zoomAt(double factor,QPointF anchor){gestureZoom(factor,anchor,anchor);}
    void constrain(){
        auto fit=Viewport::fit(qMax(1,width()),qMax(1,height()),srcW_,srcH_,zoom_);
        double mx=qMax(0.0,(fit.w-width())/2),my=qMax(0.0,(fit.h-height())/2);
        pan_.setX(qBound(-mx,pan_.x(),mx));pan_.setY(qBound(-my,pan_.y(),my));
    }
    void localDrag(QPointF p){if(!localGesture_){localGesture_=true;trace("Pan begin");}pan_+=p-last_;last_=p;constrain();viewportDirty_=true;}
    // Abandon the consumer before joining the producer: a paused SurfaceTexture
    // cannot drain decoder output and may otherwise block codec teardown.
    void abandonSurface(){
        if(surfaceTexture_.isValid())surfaceTexture_.callMethod<void>("release");
        if(surface_.isValid())surface_.callMethod<void>("release");
        if(native_){ANativeWindow_release(native_);native_=nullptr;}
        surface_=QJniObject();surfaceTexture_=QJniObject();
    }
    void stopVideo(bool closeOutput=true){
        redraw_.stop();active_=false;presentationGate_.reset();viewportDirty_=urgentPaint_=false;refreshPending_=refreshPainted_=false;
        decoder.requestStop();
        // Retire Android's output before joining: a paused TextureView may
        // otherwise block EGL swap on its full BufferQueue.
        if(closeOutput)closeNativeOutput();
        if(liveRenderer_){
            // Keep the live consumer active until MediaCodec releases its output.
            decoder.stop();liveRenderer_->stop();liveRenderer_.reset();
        }else {abandonSurface();decoder.stop();}
        haveFrame_=false;awaitingSwap_=false;
    }
    bool updateNativeLayout(){
        if(!nativeMode_||!nativeGeneration_)return false;
        // Qt global and Android screen origins are not interchangeable (insets).
        // One Qt-window-local rectangle, rounded by edges in physical pixels.
        auto* top=window();const auto p=mapTo(top,QPoint(0,0));const auto ratio=devicePixelRatioF();
        int l=qRound(p.x()*ratio),t=qRound(p.y()*ratio);
        QRect r(l,t,qMax(1,qRound((p.x()+width())*ratio)-l),qMax(1,qRound((p.y()+height())*ratio)-t));
        QSize windowSize(qRound(top->width()*ratio),qRound(top->height()*ratio));
        if(r==nativeLayout_&&windowSize==nativeWindowSize_)return false;
        nativeLayout_=r;nativeWindowSize_=windowSize;
        QJniObject activity=QNativeInterface::QAndroidApplication::context();
        activity.callMethod<void>("wxVideoLayout","(IIIIIII)V",jint(nativeGeneration_),jint(r.x()),jint(r.y()),
            jint(r.width()),jint(r.height()),jint(windowSize.width()),jint(windowSize.height()));
        return true;
    }
    void closeNativeOutput(){
        if(!nativeGeneration_)return;
        QJniObject activity=QNativeInterface::QAndroidApplication::context();
        activity.callMethod<void>("wxVideoClose","(I)V",jint(nativeGeneration_));
        nativeGeneration_=0;nativeLayout_=QRect();nativeWindowSize_=QSize();nativeGeometryLog_.clear();nativeLayoutRetry_=0;
    }
    void cleanup(){
        stopVideo();
        if(texture_&&context()&&QOpenGLContext::currentContext()==context())glDeleteTextures(1,&texture_);
        texture_=0;shader_.reset();
    }
    bool createSurface(){
        if(texture_)glDeleteTextures(1,&texture_);
        glGenTextures(1,&texture_);glBindTexture(GL_TEXTURE_EXTERNAL_OES,texture_);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        surfaceTexture_=QJniObject("android/graphics/SurfaceTexture","(I)V",jint(texture_));
        if(!surfaceTexture_.isValid())return false;
        surface_=QJniObject("android/view/Surface","(Landroid/graphics/SurfaceTexture;)V",surfaceTexture_.object<jobject>());
        if(!surface_.isValid())return false;
        QJniEnvironment env;native_=ANativeWindow_fromSurface(env.jniEnv(),surface_.object<jobject>());
        return native_!=nullptr;
    }
public:
    Decoder decoder;
    Stage textureUpdates,presented,paints;
    std::atomic<uint64_t> unchangedTexture{0};
    double zoomFactor() const{return zoom_;}
    void prepareOutput(bool native){
        closeNativeOutput();nativeMode_=native;if(!native)return;
        static int nextGeneration=0;nativeGeneration_=++nextGeneration;nativeLayout_=QRect();updateNativeLayout();
    }
    bool outputReady(){
        if(!nativeMode_)return true;
        updateNativeLayout();
        QJniObject activity=QNativeInterface::QAndroidApplication::context();
        auto surface=activity.callObjectMethod("wxVideoSurface","(I)Landroid/view/Surface;",jint(nativeGeneration_));
        return surface.isValid();
    }
    QString renderError() const{
        return liveRenderer_?QString::fromStdString(liveRenderer_->errorText()):QString{};
    }
    QString presentationStats() const {
        if(nativeMode_)return QString("Native EGL | surface releases %1 | decoded superseded %2 | callbacks %3 | swaps %4 | viewport-only %5 | max swap %6 ms")
            .arg(qulonglong(decoder.surfaceReleases.load())).arg(qulonglong(decoder.decodedDrops.load()))
            .arg(qulonglong(liveRenderer_?liveRenderer_->callbacks.load():0)).arg(qulonglong(liveRenderer_?liveRenderer_->swaps.load():0))
            .arg(qulonglong(liveRenderer_?liveRenderer_->viewportSwaps.load():0)).arg(qlonglong(liveRenderer_?liveRenderer_->maxSwapMs.load():0));
        return QString("Gate requests %1 | coalesced %2 | watchdogs %3 | skipped decoded timestamps (est.) %4")
            .arg(qulonglong(presentationGate_.requests)).arg(qulonglong(presentationGate_.coalesced))
            .arg(qulonglong(presentationGate_.watchdogs)).arg(qulonglong(skippedTextures_));
    }
    std::function<void(const Packet&)> send;
    std::function<void(QString)> surfaceError,eventLog;
    explicit VideoView(QWidget* parent=nullptr):QOpenGLWidget(parent){
        setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);setMouseTracking(true);setFocusPolicy(Qt::StrongFocus);setAttribute(Qt::WA_AcceptTouchEvents);
        setAttribute(Qt::WA_InputMethodEnabled);setInputMethodHints(Qt::ImhNoPredictiveText|Qt::ImhSensitiveData);
        hold_.setSingleShot(true);connect(&hold_,&QTimer::timeout,this,[this]{if(pressPending_){pressPending_=false;move(pressPoint_,true);emitPacket(Button,2,1);emitPacket(Button,2,0);}});
        identity();redraw_.setTimerType(Qt::PreciseTimer);redraw_.setInterval(8);
        connect(&redraw_,&QTimer::timeout,this,[this]{requestPresentation();});
        connect(this,&QOpenGLWidget::frameSwapped,this,[this]{
            presentationGate_.swapped();
            if(awaitingSwap_){presented.mark();awaitingSwap_=false;}
            if(refreshPainted_){refreshPainted_=false;trace("Refresh swapped: "+refreshReason_);}
        });
    }
    ~VideoView() override {if(context())makeCurrent();cleanup();if(context())doneCurrent();}
    bool begin(int w,int h,int fps,bool hevc,bool reset=true,uint64_t generation=0){
        if(!nativeMode_&&(!context()||!isValid()||!shader_||!shader_->isLinked()))return false;
        stopVideo(false);
        srcW_=w;srcH_=h;haveFrame_=false;textureUpdates.reset();presented.reset();paints.reset();unchangedTexture=0;lastTextureTimestamp_=-1;awaitingSwap_=false;lastRequestedOutput_=0;pollUntil_=lastPoll_=0;presentationGate_.reset();viewportDirty_=true;urgentPaint_=false;skippedTextures_=0;ptsStepNs_=int64_t(1000000/fps)*1000;if(reset){zoom_=1;pan_=QPointF();}
        if(nativeMode_){
            QJniObject activity=QNativeInterface::QAndroidApplication::context();
            auto surface=activity.callObjectMethod("wxVideoSurface","(I)Landroid/view/Surface;",jint(nativeGeneration_));
            liveRenderer_=std::make_unique<NativeLiveRenderer>(textureUpdates,presented,paints);
            if(!liveRenderer_->start(surface,w,h,VideoQuad::clipped(viewport(),qMax(1,width()),qMax(1,height())))){
                if(eventLog)eventLog("Native renderer setup: "+renderError());
                stopVideo();return false;
            }
            active_=decoder.start(liveRenderer_->codecWindow(),w,h,fps,hevc,liveRenderer_->gate(),generation);
        }else{
            makeCurrent();bool ready=QOpenGLContext::currentContext()==context()&&createSurface();doneCurrent();
            if(!ready){abandonSurface();return false;}
            surfaceTexture_.callMethod<void>("setDefaultBufferSize","(II)V",w,h);
            active_=decoder.start(native_,w,h,fps,hevc,{},generation);
        }
        if(active_)redraw_.start();
        return active_;
    }
    void end(){release();stopVideo();update();}
    void release(){cancelPress();emitPacket(Release);touchDown_=mousePan_=tabletPan_=false;tabletButton_=0;pinchDistance_=0;pinchSequence_=false;pairA_=pairB_=-1;finishLocalGesture("Gesture released");}
    void panMode(bool b){release();panMode_=b;setFocus();}
    void zoomStep(bool in){zoomAt(in?1.25:0.8,QPointF(width()/2.0,height()/2.0));refreshCanvas("Zoom step");setFocus();}
    void refreshCanvas(const QString& reason="Manual refresh"){
        trace(reason);refreshPending_=true;refreshPainted_=false;refreshReason_=reason;
        // Request one latest-frame paint; the gate waits for any outstanding swap.
        // A short polling window consumes late decoder buffers without replaying them.
        viewportDirty_=true;urgentPaint_=true;pollUntil_=monotonicMs()+120;
        if(active_)requestPresentation();else update();
    }
    void setTwoFinger(bool enabled){
        twoFingerEnabled_=enabled;pinchDistance_=0;pairA_=pairB_=-1;
        finishLocalGesture("Two finger setting changed");trace(enabled?"Two finger enabled":"Two finger disabled");
    }
    void restoreUi(const QString& reason){
        // Do not touch compressed data, decoder lifecycle or zoom/pan.
        nativeLayout_=QRect();nativeWindowSize_=QSize();nativeLayoutRetry_=0;
        refreshCanvas(reason);update();
    }
    QString nativeGeometry(){
        if(!nativeMode_||!nativeGeneration_)return {};
        QJniObject activity=QNativeInterface::QAndroidApplication::context();
        auto text=activity.callObjectMethod("wxVideoGeometry","(I)Ljava/lang/String;",jint(nativeGeneration_)).toString();
        if(text!=nativeGeometryLog_&&!text.isEmpty()){nativeGeometryLog_=text;if(eventLog)eventLog("Video geometry: "+text);}
        return text;
    }
    void resetView(){zoom_=1;pan_=QPointF();refreshCanvas("Fit");}
    void showKeyboard(){setFocus(Qt::OtherFocusReason);QGuiApplication::inputMethod()->show();}
    void sendText(const QString& s){for(QChar c:s)if(c.unicode())emitPacket(Text,c.unicode());}
protected:
    void initializeGL() override {
        initializeOpenGLFunctions();identity();
        connect(context(),&QOpenGLContext::aboutToBeDestroyed,this,[this]{
            if(active_&&surfaceError)surfaceError("Graphics context changed; reconnect");
            makeCurrent();cleanup();doneCurrent();
        },Qt::DirectConnection);
        shader_=std::make_unique<QOpenGLShaderProgram>();
        bool ok=shader_->addShaderFromSourceCode(QOpenGLShader::Vertex,
            "attribute vec2 position; attribute vec2 uv; uniform mat4 texMatrix; varying vec2 tc; void main(){gl_Position=vec4(position,0.,1.); tc=(texMatrix*vec4(uv,0.,1.)).xy;}");
        ok=ok&&shader_->addShaderFromSourceCode(QOpenGLShader::Fragment,
            "#extension GL_OES_EGL_image_external : require\nprecision mediump float; varying vec2 tc; uniform samplerExternalOES frame; void main(){gl_FragColor=texture2D(frame,tc);}");
        if(!ok||!shader_->link()){if(surfaceError)surfaceError("External GPU texture shader unavailable: "+shader_->log());}
    }
    void paintGL() override {
        if(!nativeMode_) {paints.mark();viewportDirty_=false;}
        glViewport(0,0,qRound(width()*devicePixelRatioF()),qRound(height()*devicePixelRatioF()));
        glDisable(GL_SCISSOR_TEST);glDisable(GL_DEPTH_TEST);glDisable(GL_STENCIL_TEST);glDisable(GL_BLEND);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        glClearColor(0.025f,0.035f,0.05f,1);glClear(GL_COLOR_BUFFER_BIT);
        if(nativeMode_||!active_||!shader_||!shader_->isLinked())return;
        auto r=decoder.rendered.load(std::memory_order_acquire);
        if(r){
            // SurfaceTexture latches the latest available frame and may skip
            // older decoded frames. It manages native buffer ownership/fences.
            surfaceTexture_.callMethod<void>("updateTexImage");
            QJniEnvironment env;
            auto stamp=surfaceTexture_.callMethod<jlong>("getTimestamp","()J");
            if(stamp>0&&stamp!=lastTextureTimestamp_){
                auto arr=env->NewFloatArray(16);
                if(arr){surfaceTexture_.callMethod<void>("getTransformMatrix","([F)V",arr);
                    env->GetFloatArrayRegion(arr,0,16,matrix_);env->DeleteLocalRef(arr);}
                if(lastTextureTimestamp_>0&&ptsStepNs_>0&&stamp>lastTextureTimestamp_){
                    const auto steps=(stamp-lastTextureTimestamp_+ptsStepNs_/2)/ptsStepNs_;
                    if(steps>1)skippedTextures_+=uint64_t(steps-1);
                }
                lastTextureTimestamp_=stamp;textureUpdates.mark();awaitingSwap_=true;haveFrame_=true;
            }else ++unchangedTexture;
        }
        if(!haveFrame_)return;
        if(width()<=0||height()<=0)return;
        const auto q=VideoQuad::clipped(viewport(),width(),height());
        const GLfloat pos[]={q.left,q.bottom,q.right,q.bottom,q.left,q.top,q.right,q.top};
        const GLfloat uv[]={q.u0,q.v0,q.u1,q.v0,q.u0,q.v1,q.u1,q.v1};
        glBindBuffer(GL_ARRAY_BUFFER,0);
        shader_->bind();glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_EXTERNAL_OES,texture_);
        shader_->setUniformValue("frame",0);
        GLint uniform=shader_->uniformLocation("texMatrix");glUniformMatrix4fv(uniform,1,GL_FALSE,matrix_);
        shader_->enableAttributeArray("position");shader_->setAttributeArray("position",GL_FLOAT,pos,2);
        shader_->enableAttributeArray("uv");shader_->setAttributeArray("uv",GL_FLOAT,uv,2);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        shader_->disableAttributeArray("position");shader_->disableAttributeArray("uv");shader_->release();
        if(refreshPending_){refreshPending_=false;refreshPainted_=true;trace("Refresh painted: "+refreshReason_);}
    }
    void resizeGL(int,int) override {constrain();viewportDirty_=true;}
    void mousePressEvent(QMouseEvent* e) override {
        if(e->source()!=Qt::MouseEventNotSynthesized){e->accept();return;}
        setFocus();last_=e->position();
        if(panMode_){mousePan_=true;}else if(move(last_)){auto b=buttonId(e->button());if(b)emitPacket(Button,b,1);}
        e->accept();
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if(e->source()!=Qt::MouseEventNotSynthesized){e->accept();return;}
        if(panMode_){if(mousePan_)localDrag(e->position());}
        else move(e->position(),e->buttons()!=Qt::NoButton);
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if(e->source()==Qt::MouseEventNotSynthesized){
            if(!panMode_){move(e->position(),true);auto b=buttonId(e->button());if(b)emitPacket(Button,b,0);}
            mousePan_=false;finishLocalGesture("Mouse pan end");
        }e->accept();
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override {mousePressEvent(e);}
    void wheelEvent(QWheelEvent* e) override {
        if(panMode_||e->modifiers().testFlag(Qt::ControlModifier)){zoomAt(std::pow(1.2,e->angleDelta().y()/120.0),e->position());}
        else if(move(e->position())){
            auto d=e->angleDelta();if(d.y())emitPacket(Wheel,uint32_t(qBound(-1200,d.y(),1200)),0);
            if(d.x())emitPacket(Wheel,uint32_t(qBound(-1200,d.x(),1200)),1);
        }e->accept();
    }
    void tabletEvent(QTabletEvent* e) override {
        auto p=e->position();
        if(e->type()==QEvent::TabletPress){
            setFocus();last_=p;
            if(panMode_)tabletPan_=true;
            else if(move(p)){tabletButton_=buttonId(e->button());if(!tabletButton_)tabletButton_=1;if(tabletButton_==1)startPress(p);else emitPacket(Button,tabletButton_,1);}
        }else if(e->type()==QEvent::TabletMove){
            if(panMode_){if(tabletPan_)localDrag(p);}else if(tabletButton_==1)updatePress(p);else move(p,tabletButton_!=0);
        }else if(e->type()==QEvent::TabletRelease){
            if(tabletButton_){if(tabletButton_==1)endPress(p);else {move(p,true);emitPacket(Button,tabletButton_,0);}tabletButton_=0;}tabletPan_=false;finishLocalGesture("Stylus pan end");
        }
        e->accept();
    }
    bool event(QEvent* e) override {
        if(e->type()==QEvent::TouchBegin||e->type()==QEvent::TouchUpdate||e->type()==QEvent::TouchEnd||e->type()==QEvent::TouchCancel){
            auto* t=static_cast<QTouchEvent*>(e);auto pts=t->points();
            QList<QEventPoint> live;
            for(const auto& point:pts)if(point.state()!=QEventPoint::State::Released)live.append(point);
            if(e->type()==QEvent::TouchCancel){cancelPress();touchDown_=false;pinchSequence_=false;pinchDistance_=0;pairA_=pairB_=-1;finishLocalGesture("Touch cancel");e->accept();return true;}
            if(e->type()==QEvent::TouchBegin){finishLocalGesture("Previous gesture ended");pinchSequence_=false;pinchDistance_=0;pairA_=pairB_=-1;touchDown_=false;setFocus();}
            if(live.size()>=2){
                if(!pinchSequence_){cancelPress();touchDown_=false;pinchSequence_=true;trace(twoFingerEnabled_?"Two finger begin":"Two finger ignored");}
                if(twoFingerEnabled_){
                    localGesture_=true;
                    const int a=std::min(live[0].id(),live[1].id()),b=std::max(live[0].id(),live[1].id());
                    auto c=(live[0].position()+live[1].position())/2;
                    double d=QLineF(live[0].position(),live[1].position()).length();
                    if(a==pairA_&&b==pairB_&&pinchDistance_>1&&d>1)gestureZoom(d/pinchDistance_,pinchCenter_,c);
                    pairA_=a;pairB_=b;pinchDistance_=d;pinchCenter_=c;last_=live[0].position();
                }
            }else if(pinchSequence_){
                // Anchor remaining finger but never convert it into a remote click.
                if(!live.isEmpty()&&twoFingerEnabled_){auto p=live.first().position();if(pinchDistance_>0)last_=p;else if(panMode_)localDrag(p);}
                pinchDistance_=0;pairA_=pairB_=-1;
                if(live.isEmpty()||e->type()==QEvent::TouchEnd){pinchSequence_=false;finishLocalGesture("Two finger end");}
            }else if(e->type()==QEvent::TouchEnd||live.isEmpty()){
                if(touchDown_&&!pts.isEmpty())endPress(pts.first().position());else cancelPress();
                touchDown_=false;pinchDistance_=0;finishLocalGesture("Touch pan end");
            }else{
                auto p=live.first().position();
                if(panMode_){if(e->type()==QEvent::TouchBegin)last_=p;else localDrag(p);}
                else if(e->type()==QEvent::TouchBegin){touchDown_=move(p);if(touchDown_)startPress(p);}
                else if(touchDown_)updatePress(p);
            }
            e->accept();return true;
        }
        // Accept Tab/F-keys etc rather than letting Qt focus-traversal or shortcuts intercept.
        if(active_&&e->type()==QEvent::ShortcutOverride){e->accept();return true;}
        return QOpenGLWidget::event(e);
    }
    bool focusNextPrevChild(bool) override {return !active_&&QOpenGLWidget::focusNextPrevChild(true);}
    void focusOutEvent(QFocusEvent* e) override {trace("Canvas focus out");release();QOpenGLWidget::focusOutEvent(e);}
    void keyPressEvent(QKeyEvent* e) override{
        if(e->key()==Qt::Key_Back){QGuiApplication::inputMethod()->hide();e->accept();return;}
        int k=winKey(e);if(k)emitPacket(Key,uint32_t(k),1);
        else if(!(e->modifiers()&(Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier)))sendText(e->text());
        e->accept();
    }
    void keyReleaseEvent(QKeyEvent* e) override{int k=winKey(e);if(k&&!e->isAutoRepeat())emitPacket(Key,uint32_t(k),0);e->accept();}
    void inputMethodEvent(QInputMethodEvent* e) override {
        // Committed UTF-16 only. IME composing region is local, not sent twice.
        if(e->replacementLength()>0){for(int i=0;i<qMin(e->replacementLength(),64);++i){emitPacket(Key,8,1);emitPacket(Key,8,0);}}
        sendText(e->commitString());e->accept();
    }
    QVariant inputMethodQuery(Qt::InputMethodQuery q) const override{
        switch(q){case Qt::ImEnabled:return true;case Qt::ImCursorRectangle:return QRect(width()/2,height()/2,1,24);
        case Qt::ImSurroundingText:case Qt::ImCurrentSelection:return QString();
        case Qt::ImCursorPosition:case Qt::ImAnchorPosition:return 0;default:return QOpenGLWidget::inputMethodQuery(q);}
    }
};
class RemoteWindow : public WxWidgets::AppWindow {
    VideoView* view_=nullptr;
    QLabel* status_=nullptr;
    QPushButton *connect_=nullptr,*disconnect_=nullptr;
    QThread networkThread_;
    StreamReceiver* network_=nullptr;
    StreamReceiver::Metrics networkStats_;
    uint64_t generation_=0;
    std::atomic<unsigned> pendingInputs_{0};
    Stage guiBeat_;
    QTimer guiHeartbeat_;
    int64_t lastUiRecovery_=-1000;
    std::thread watchdog_;
    std::atomic<bool> watchdogStop_{false};
    enum Phase {Idle,Nonce,Header,Frames} phase_=Idle;
    QString host_;
    QByteArray savedToken_;
    int port_=int(port);
    bool nativeEngine_=true,allowHevc_=true,hevc_=false,background_=false,resume_=false,recovering_=false;
    ReconnectSequence retries_; QTimer recoveryTimer_; RecoveryBudget overloadBudget_;
    bool resetViewOnHeader_=true;
    int64_t headerStart_=0;
    QString target_;
    QJsonObject profiles_;
    bool profilePending_=false,profilesReadable_=true,profileSaveFailed_=false;
    QString settingsPath(){return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/WxRemoteDesktopTargets.json";}
    QString cryptPairing(const char* method,const QString& value){
        auto j=QJniObject::fromString(value);return QJniObject::callStaticObjectMethod(
            "com/colindyckes/wxwidgets/WxActivity",method,"(Ljava/lang/String;)Ljava/lang/String;",j.object<jstring>()).toString();}
    void loadProfile(const QJsonObject& o){
        host_=o.value("hostAddress").toString();port_=qBound(1,o.value("port").toInt(int(port)),65535);
        savedToken_=cryptPairing("wxUnprotectPairing",o.value("protectedToken").toString()).toLatin1();
    }
    void loadSettings(){
        auto path=settingsPath();
        if(!QFile::exists(path))path=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/WxRemoteDesktop.json";
        if(!QFile::exists(path)){host_=QSettings().value("host").toString();target_=host_;writeLog("Target settings: no saved file");return;}
        TargetProfiles loaded;
        if(!loaded.load(path,int(port))){profilesReadable_=false;writeLog("Target settings: unreadable; original preserved");return;}
        profiles_=loaded.entries;target_=loaded.lastTarget;allowHevc_=loaded.allowHevc;nativeEngine_=loaded.nativeEngine;
        if(profiles_.contains(target_))loadProfile(profiles_.value(target_).toObject());
        writeLog(QString("Target settings: loaded %1 profile(s)").arg(profiles_.size()));
    }
    bool saveSettings(){
        if(!profilesReadable_){writeLog("Target settings: save blocked by unreadable source file");return false;}
        if(target_.isEmpty()){writeLog("Target settings: save blocked by missing target name");return false;}
        auto protectedToken=cryptPairing("wxProtectPairing",QString::fromLatin1(savedToken_));
        if(protectedToken.isEmpty()){writeLog("Target settings: Keystore protection failed");return false;}
        TargetProfiles next;next.entries=profiles_;
        next.entries.insert(target_,QJsonObject{{"hostAddress",host_},{"port",port_},{"protectedToken",protectedToken}});
        next.lastTarget=target_;next.allowHevc=allowHevc_;next.nativeEngine=nativeEngine_;
        if(!next.save(settingsPath(),int(port))){writeLog("Target settings: file write or commit failed");return false;}
        profiles_=next.entries;return true;
    }
    void persistTarget(){
        profileSaveFailed_=!saveSettings();
        writeLog(profileSaveFailed_?QString("Target settings: save failed; %1 existing profile(s)").arg(profiles_.size()):
            QString("Target settings: saved successfully; %1 profile(s)").arg(profiles_.size()));
    }
    template<class F> void onNetwork(F&& fn){
        QMetaObject::invokeMethod(network_,std::forward<F>(fn),Qt::QueuedConnection);
    }
    bool current(uint64_t id) const {return phase_!=Idle&&id==generation_;}
    void setupNetwork(){
        StreamReceiver::Hooks hooks;
        hooks.status=[this](uint64_t id,QString text){QMetaObject::invokeMethod(this,[this,id,text]{if(current(id)){writeLog(text);status(recovering_?QString("Reconnect %1/%2 — %3").arg(retries_.attempts).arg(ReconnectSequence::maximum).arg(text):text);}},Qt::QueuedConnection);};
        hooks.header=[this](uint64_t id,int w,int h,int f,bool hevc){QMetaObject::invokeMethod(this,[this,id,w,h,f,hevc]{acceptHeader(id,w,h,f,hevc);},Qt::QueuedConnection);};
        hooks.failed=[this](uint64_t id,StreamReceiver::Failure kind,QString why){QMetaObject::invokeMethod(this,[this,id,kind,why]{
            if(!current(id))return;
            if(kind==StreamReceiver::Failure::Pressure)recoverOverload(why);
            else if(kind==StreamReceiver::Failure::Decoder)decoderFailure(why);
            else if(kind==StreamReceiver::Failure::Transport)transportFailure(why);
            else stopConnection(why);
        },Qt::QueuedConnection);};
        auto* decoder=&view_->decoder;
        hooks.queueDepth=[decoder]{return decoder->queueDepth().first;};
        hooks.push=[decoder](uint64_t id,Bytes data){return decoder->push(std::move(data),id);};
        hooks.decoderError=[decoder]{return decoder->errorText();};
        hooks.hevcAvailable=[](){auto* probe=AMediaCodec_createDecoderByType("video/hevc");if(!probe)return false;AMediaCodec_delete(probe);return true;};
        network_=new StreamReceiver(networkStats_,std::move(hooks));
        network_->moveToThread(&networkThread_);
        connect(&networkThread_,&QThread::finished,network_,&QObject::deleteLater);
        networkThread_.setObjectName("WxNetwork");networkThread_.start();
    }
    void startConnection(){
        if(phase_!=Idle||background_||savedToken_.size()!=64)return;
        view_->prepareOutput(nativeEngine_);resetDiagnosticCounters();
        writeLog(recovering_?"Recovery connection requested":"Connection requested");
        phase_=Nonce;connect_->setEnabled(false);disconnect_->setEnabled(true);status(recovering_?QString("Reconnect %1/%2 — connecting…").arg(retries_.attempts).arg(ReconnectSequence::maximum):QString("Connecting…"));
        auto id=++generation_;auto host=host_;auto port=uint16_t(port_);auto token=savedToken_;auto hevc=allowHevc_;
        onNetwork([n=network_,id,host,port,token,hevc]{n->start(id,host,port,token,hevc);});
    }
    void acceptHeader(uint64_t id,int w,int h,int f,bool hevc){
        if(!current(id))return;
        if(phase_!=Header){phase_=Header;headerStart_=monotonicMs();}
        if(!view_->outputReady()){
            if(monotonicMs()-headerStart_>12000){connectionFailure("Native output surface not available");return;}
            QTimer::singleShot(15,this,[this,id,w,h,f,hevc]{acceptHeader(id,w,h,f,hevc);});return;
        }
        hevc_=hevc;
        if(!view_->begin(w,h,f,hevc,resetViewOnHeader_,id)){connectionFailure("GPU surface not ready");return;}
        resetViewOnHeader_=false;w_=w;h_=h;fps_=f;lastFrames_=0;decodeStart_=monotonicMs();
        writeLog(QString("Stream header: %1x%2 %3 fps %4").arg(w).arg(h).arg(f).arg(hevc?"HEVC":"AVC"));
        phase_=Frames;view_->setFocus();status("Waiting for first video frame...");
        if(profilePending_){profilePending_=false;persistTarget();if(profileSaveFailed_)status("Connected; could not save target settings");}
        onNetwork([n=network_,id]{n->beginFrames(id);});
    }

    QTimer timer_;
    int fps_=0,w_=0,h_=0;
    uint64_t lastFrames_=0;
    Stage backgroundDrops_;
    QFile log_;QString logPath_,lastSummary_;
    QLabel* diagText_=nullptr;QWidget* diagPanel_=nullptr; QWidget* diagActions_=nullptr; QLabel* diagResult_=nullptr; QPushButton *copy_=nullptr,*export_=nullptr; QTimer diagTimer_;
    int64_t sessionStart_=0,decodeStart_=0,previousSample_=0;
    uint64_t prevBytes_=0,prevRx_=0,prevSubmitted_=0,prevDecoded_=0,prevTexture_=0,prevPresented_=0;
    void writeLog(const QString& line){
        if(!log_.isOpen()||log_.size()>8*1024*1024)return;
        auto bytes=(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)+" "+line+"\n").toUtf8();
        log_.write(bytes);log_.flush();
    }
    void startWatchdog(){
        guiBeat_.mark();guiHeartbeat_.setInterval(100);
        connect(&guiHeartbeat_,&QTimer::timeout,this,[this]{
            auto gap=guiBeat_.age(monotonicMs());guiBeat_.mark();
            if(gap>=500&&phase_==Frames){
                writeLog(QString("GUI heartbeat resumed after %1 ms").arg(qlonglong(gap)));
                restoreUiAfterFocus("Heartbeat recovery");
            }
        });guiHeartbeat_.start();
        auto path=logPath_;path.chop(4);path+="_watchdog.log";
        auto* decoder=&view_->decoder;auto* texture=&view_->textureUpdates;auto* present=&view_->presented;
        watchdog_=std::thread([this,path,decoder,texture,present]{
            QFile out(path);if(!out.open(QIODevice::WriteOnly|QIODevice::Append))return;
            while(!watchdogStop_){
                for(int i=0;i<10&&!watchdogStop_;++i)std::this_thread::sleep_for(std::chrono::milliseconds(100));
                if(watchdogStop_)break;
                auto now=monotonicMs();
                auto line=QString("%1 epoch=%2 gui age=%3ms network age=%4ms RX bytes=%5 AU=%6 submitted=%7 decoded=%8 textures=%9 presented=%10 pending input=%11 buffered=%12\n")
                    .arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs))
                    .arg(qulonglong(networkStats_.epoch.load())).arg(qlonglong(guiBeat_.age(now))).arg(qlonglong(networkStats_.workerBeat.age(now)))
                    .arg(qulonglong(networkStats_.bytes.count.load())).arg(qulonglong(networkStats_.frames.count.load()))
                    .arg(qulonglong(decoder->submitted.count.load())).arg(qulonglong(decoder->output.count.load()))
                    .arg(qulonglong(texture->count.load())).arg(qulonglong(present->count.load()))
                    .arg(pendingInputs_.load()).arg(qulonglong(networkStats_.buffered.load()));
                if(out.size()<8*1024*1024){out.write(line.toUtf8());out.flush();}
            }
        });
    }
    void openLog(){
        auto dir=QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));dir.mkpath("logs");dir.cd("logs");
        logPath_=dir.filePath("WxRemoteDesktop_"+QDateTime::currentDateTimeUtc().toString("yyyyMMdd_HHmmss_zzz")+".log");
        log_.setFileName(logPath_);if(log_.open(QIODevice::WriteOnly|QIODevice::Append))writeLog("Client 0.1.13 started");
    }
    void diagnosticAction(bool exportFiles){
        log_.flush();sampleDiagnostics();
        QJniObject activity=QNativeInterface::QAndroidApplication::context();
        QString value;
        if(exportFiles)value=QFileInfo(logPath_).absoluteDir().absolutePath();
        else{
            value=lastSummary_;QFile f(logPath_);
            if(f.open(QIODevice::ReadOnly)){if(f.size()>16*1024){f.seek(f.size()-16*1024);f.readLine();}
                value+="\n\nRecent diagnostic log (UTC):\n"+QString::fromUtf8(f.readAll());}
        }
        auto j=QJniObject::fromString(value);
        bool started=activity.callMethod<jboolean>(exportFiles?"wxExportDiagnostics":"wxCopyDiagnostics","(Ljava/lang/String;)Z",j.object<jstring>());
        if(!started){diagResult_->setText("Diagnostic action could not start");return;}
        copy_->setEnabled(false);export_->setEnabled(false);diagResult_->setText(exportFiles?"Exporting logs…":"Copying…");diagTimer_.start();
    }
    void pollDiagnosticAction(){
        QJniObject activity=QNativeInterface::QAndroidApplication::context();
        auto result=activity.callObjectMethod("wxDiagnosticResult","()Ljava/lang/String;").toString();
        if(result.isEmpty())return;
        diagTimer_.stop();copy_->setEnabled(true);export_->setEnabled(true);diagResult_->setText(result);writeLog(result);
    }
    static QString ageText(int64_t n){return n<0?QString("—"):QString::number(n)+"ms";}
    void resetDiagnosticCounters(){
        backgroundDrops_.reset();
        sessionStart_=monotonicMs();decodeStart_=sessionStart_;previousSample_=sessionStart_;
        prevBytes_=prevRx_=prevSubmitted_=prevDecoded_=prevTexture_=prevPresented_=0;
    }
    void sampleDiagnostics(){
        auto now=monotonicMs();auto& d=view_->decoder;auto queue=d.queueDepth();
        auto bytes=networkStats_.bytes.count.load(),rx=networkStats_.frames.count.load(),submitted=d.submitted.count.load(),decoded=d.output.count.load(),texture=view_->textureUpdates.count.load(),present=view_->presented.count.load();
        auto rate=[&](uint64_t n,uint64_t old){return double(n>=old?n-old:n)*1000.0/double(std::max<int64_t>(1,now-previousSample_));};
        auto state=phase_==Idle?"idle":phase_==Nonce?"pairing":phase_==Header?"waiting for header":background_?"background":
            clientStall(now-decodeStart_,networkStats_.bytes.age(now),networkStats_.frames.age(now),d.submitted.age(now),d.output.age(now),view_->textureUpdates.age(now),view_->presented.age(now));
        lastSummary_=QString("Wx Remote Desktop 0.1.13 | %1 | %2 × %3 | host target %4 fps | %5\nDecoder: %6\nRX %7 fps / %8 Mbps | submit %9 | decode %10 | texture %11 | present %12 fps\nAge: bytes %13 | frame %14 | submit %15 | decode %16 | texture %17 | present %18\nQueue %19 AU / %20 KiB | unparsed RX %21 bytes | rejects %22 | input waits %23\nTotals RX %24 / decode %25 / present %26 | inputs %27 | background drops %28 | unchanged texture %29 | paint calls %30 | zoom %31x")
            .arg(state).arg(w_).arg(h_).arg(fps_).arg(hevc_?"HEVC":"AVC").arg(d.codecName())
            .arg(rate(rx,prevRx_),0,'f',1).arg(rate(bytes,prevBytes_)*8/1000000.0,0,'f',2)
            .arg(rate(submitted,prevSubmitted_),0,'f',1).arg(rate(decoded,prevDecoded_),0,'f',1)
            .arg(rate(texture,prevTexture_),0,'f',1).arg(rate(present,prevPresented_),0,'f',1)
            .arg(ageText(networkStats_.bytes.age(now))).arg(ageText(networkStats_.frames.age(now))).arg(ageText(d.submitted.age(now)))
            .arg(ageText(d.output.age(now))).arg(ageText(view_->textureUpdates.age(now))).arg(ageText(view_->presented.age(now)))
            .arg(qulonglong(queue.first)).arg(qulonglong(queue.second/1024)).arg(qulonglong(networkStats_.buffered.load()))
            .arg(qulonglong(d.queueRejects.load())).arg(qulonglong(d.inputWaits.load())).arg(qulonglong(rx)).arg(qulonglong(decoded))
            .arg(qulonglong(present)).arg(qulonglong(networkStats_.inputs.count.load())).arg(qulonglong(backgroundDrops_.count.load()))
            .arg(qulonglong(view_->unchangedTexture.load())).arg(qulonglong(view_->paints.count.load())).arg(view_->zoomFactor(),0,'f',2);
        lastSummary_+="\n"+view_->presentationStats();
        auto geometry=view_->nativeGeometry();if(!geometry.isEmpty())lastSummary_+="\n"+geometry;
        lastSummary_+=QString("\nGUI heartbeat age %1 | network heartbeat age %2 | input pending %3")
            .arg(ageText(guiBeat_.age(now))).arg(ageText(networkStats_.workerBeat.age(now))).arg(pendingInputs_.load());
        previousSample_=now;prevBytes_=bytes;prevRx_=rx;prevSubmitted_=submitted;prevDecoded_=decoded;prevTexture_=texture;prevPresented_=present;
        if(phase_!=Idle){auto line=lastSummary_;writeLog(line.replace("\n"," | "));}
        // Keep multiline display and clipboard output independent of the flattened log entry.
        if(diagPanel_->isVisible())diagText_->setText(lastSummary_);
    }

    void restoreUiAfterFocus(QString reason){
        if(phase_!=Frames||background_||QGuiApplication::applicationState()!=Qt::ApplicationActive||layers->currentWidget()!=home)return;
        auto now=monotonicMs();if(now-lastUiRecovery_<250)return;lastUiRecovery_=now;
        const auto id=generation_;writeLog("UI recovery: "+reason);
        view_->release(); // clear stale touch, drag and key/button states on host
        auto repaintUi=[this,id,reason]{
            if(!current(id)||phase_!=Frames||background_||QGuiApplication::applicationState()!=Qt::ApplicationActive||layers->currentWidget()!=home)return;
            view_->restoreUi(reason);
            home->update();status_->update();
            if(auto* bar=home->findChild<QWidget*>("commandBar")){
                bar->update();for(auto* button:bar->findChildren<QPushButton*>())button->update();
            }
            if(!QApplication::focusWidget()||QApplication::focusWidget()->window()!=this)
                view_->setFocus(Qt::OtherFocusReason);
            update();
        };
        QTimer::singleShot(0,this,repaintUi);QTimer::singleShot(200,this,repaintUi);
    }
    void status(QString s){status_->setText(s);}
    void finish(QString why){
        if(phase_!=Idle)sampleDiagnostics();writeLog("Disconnect: "+why);
        auto id=generation_;phase_=Idle;
        onNetwork([n=network_,id]{n->end(id);});
        writeLog("Stopping video decoder and abandoning surface");view_->end();writeLog("Video decoder stopped");
        connect_->setEnabled(true);disconnect_->setEnabled(false);status(why);
    }
    void stopConnection(QString why){
        recovering_=resume_=false;recoveryTimer_.stop();retries_.reset();
        if(phase_!=Idle){view_->release();finish(why);}
        else{connect_->setEnabled(true);disconnect_->setEnabled(false);status(why);writeLog(why);}
    }
    void scheduleRecovery(QString why){
        if(phase_!=Idle){view_->release();finish(why);}
        if(background_){resume_=true;return;}
        if(!recovering_||retries_.exhausted()){
            stopConnection(QString("Connection failed after %1 retries: %2").arg(retries_.attempts).arg(why));return;
        }
        auto delay=retries_.delayMs();
        auto message=QString("Retry %1/%2 in %3 s — %4").arg(retries_.attempts+1).arg(ReconnectSequence::maximum).arg(delay/1000.0,0,'g',2).arg(why);
        status(message);writeLog(message);connect_->setEnabled(false);disconnect_->setEnabled(true);recoveryTimer_.start(delay);
    }
    void transportFailure(QString why){
        if(!recovering_){recovering_=true;retries_.reset();}
        scheduleRecovery(why);
    }
    void connectionFailure(QString why){if(recovering_)scheduleRecovery(why);else stopConnection(why);}
    void decoderFailure(QString why){
        writeLog("Decoder failure: "+why+" "+view_->decoder.errorText());
        if(hevc_&&allowHevc_){allowHevc_=false;if(!profilePending_)persistTarget();
            transportFailure("H.265 failed; retrying H.264");}
        else connectionFailure(why);
    }
    void recoverOverload(QString why){
        writeLog("Video pressure: "+why);
        if(!overloadBudget_.allow(monotonicMs())){stopConnection("Video recovery limit reached");return;}
        transportFailure(why);
    }
    void connectDialog(){
        auto* form=new WxWidgets::Form(*layers,"Connect to Windows","Connect");
        auto* target=new TargetPicker(target_,profiles_.keys(),[form](QAbstractButton* button){form->acceptTouch(button);});
        target->changedLayout=[form]{form->refreshForm();};
        if(!profilesReadable_)form->showError("Saved settings could not be read; the file will not be overwritten.");
        else if(profileSaveFailed_)form->showError("Last connection settings could not be saved.");
        auto* host=new QLineEdit(host_);host->setPlaceholderText("Windows LAN / VPN IPv4 address");
        auto* token=new QLineEdit(QString::fromLatin1(savedToken_));token->setPlaceholderText("64-character pairing token");token->setEchoMode(QLineEdit::Password);
        auto* portField=new QSpinBox;portField->setRange(1,65535);portField->setValue(port_);
        auto* hevcField=new QCheckBox("Prefer hardware H.265 when available");hevcField->setChecked(allowHevc_);
        auto* engineField=new QCheckBox("Native Wx Player EGL renderer");engineField->setChecked(nativeEngine_);
        form->rows->addRow("Target Machine",target);form->rows->addRow("Host IPv4",host);form->rows->addRow("Port",portField);form->rows->addRow("Pairing token",token);form->rows->addRow("",hevcField);form->rows->addRow("",engineField);
        target->selected=[this,host,token,portField](const QString& name){
            auto o=profiles_.value(name).toObject();if(o.isEmpty())return;
            host->setText(o.value("hostAddress").toString());portField->setValue(o.value("port").toInt(int(port)));
            token->setText(cryptPairing("wxUnprotectPairing",o.value("protectedToken").toString()));
        };
        target->newTarget=[host,token,portField]{host->clear();token->clear();portField->setValue(int(port));};
        form->validate=[form,target,host,token]{
            if(target->text().trimmed().isEmpty()||target->text().contains(QRegularExpression("[\\x00-\\x1f]"))){form->showError("Enter a target machine name.");return false;}
            QHostAddress a;
            if(!a.setAddress(host->text().trimmed())||a.protocol()!=QAbstractSocket::IPv4Protocol||!QRegularExpression("^[0-9a-fA-F]{64}$").match(token->text().trimmed()).hasMatch()){
                form->showError("Enter an IPv4 address and the host's 64-character hexadecimal token.");return false;
            }return true;
        };
        form->open([this,target,host,token,portField,hevcField,engineField](bool ok){
            if(!ok)return;
            target_=target->text().trimmed();host_=host->text().trimmed();port_=portField->value();allowHevc_=hevcField->isChecked();nativeEngine_=engineField->isChecked();
            savedToken_=token->text().trimmed().toLower().toLatin1();token->clear();
            profilePending_=true;resetViewOnHeader_=true;retries_.reset();
            startConnection();
        });
    }
public:
    RemoteWindow():AppWindow("Wx Remote Desktop 0.1.13",10000,Body::OwnScrollBars){
        content->setContentsMargins(0,0,0,0);content->setSpacing(0);
        view_=new VideoView;content->addWidget(view_,1);status_=new QLabel("Start the Windows host, then Connect.");
        status_->setMargin(5);content->addWidget(status_);
        auto make=[&](QString s){auto* b=new QPushButton(s);b->setFocusPolicy(Qt::NoFocus);commandButtons->addWidget(b);return b;};
        connect_=make("Connect");disconnect_=make("Disconnect");disconnect_->setEnabled(false);
        auto* keyboard=make("Keyboard");auto* mode=make("Pan");mode->setCheckable(true);auto* minus=make("−");auto* plus=make("+");auto* fit=make("Fit");
        auto* refresh=make("Refresh");auto* stats=make("Stats");stats->setCheckable(true);
        diagPanel_=new QWidget;content->addWidget(diagPanel_);diagPanel_->setObjectName("diagnosticPanel");diagPanel_->setStyleSheet("#diagnosticPanel { background-color: rgba(12,20,31,220); border: 1px solid #8baad0; border-radius: 5px; } QLabel { color: white; background: transparent; }");
        auto* layout=new QVBoxLayout(diagPanel_);layout->setContentsMargins(8,5,8,5);diagText_=new QLabel("Waiting for diagnostics");diagText_->setWordWrap(true);
        layout->addWidget(diagText_);diagActions_=new QWidget;auto* actions=new QHBoxLayout(diagActions_);actions->setContentsMargins(5,0,5,0);
        auto* twoFinger=new QCheckBox("Two finger");twoFinger->setChecked(true);twoFinger->setFocusPolicy(Qt::NoFocus);actions->addWidget(twoFinger);
        auto* resync=new QPushButton("Resync video");resync->setFocusPolicy(Qt::NoFocus);actions->addWidget(resync);
        copy_=new QPushButton("Copy Diagnostics");export_=new QPushButton("Export Diagnostics");diagResult_=new QLabel;diagResult_->setWordWrap(true);
        for(auto* button:{copy_,export_}){button->setFocusPolicy(Qt::NoFocus);actions->addWidget(button);}
        actions->addWidget(diagResult_,1);content->addWidget(diagActions_);diagActions_->hide();
        diagTimer_.setInterval(200);connect(&diagTimer_,&QTimer::timeout,this,[this]{pollDiagnosticAction();});
        diagPanel_->hide();connect(stats,&QPushButton::toggled,this,[this](bool on){diagPanel_->setVisible(on);diagActions_->setVisible(on);if(on){sampleDiagnostics();}});
        connect(copy_,&QPushButton::clicked,this,[this]{diagnosticAction(false);});
        connect(export_,&QPushButton::clicked,this,[this]{diagnosticAction(true);});
        openLog();resetDiagnosticCounters();loadSettings();
        view_->eventLog=[this](QString s){writeLog(s);};
        connect(twoFinger,&QCheckBox::toggled,view_,&VideoView::setTwoFinger);
        connect(refresh,&QPushButton::clicked,this,[this]{view_->refreshCanvas();});
        connect(resync,&QPushButton::clicked,this,[this]{
            if(phase_!=Frames||background_||recovering_)return;
            writeLog("Manual video resync requested");
            recovering_=true;retries_.reset();scheduleRecovery("Manual video resync");
        });
        setupNetwork();startWatchdog();
        connect(connect_,&QPushButton::clicked,this,[this]{recovering_=resume_=false;recoveryTimer_.stop();retries_.reset();overloadBudget_=RecoveryBudget{};connectDialog();});
        connect(disconnect_,&QPushButton::clicked,this,[this]{stopConnection("Disconnected");});
        connect(keyboard,&QPushButton::clicked,view_,&VideoView::showKeyboard);
        connect(mode,&QPushButton::toggled,view_,&VideoView::panMode);
        connect(minus,&QPushButton::clicked,this,[this]{view_->zoomStep(false);});
        connect(plus,&QPushButton::clicked,this,[this]{view_->zoomStep(true);});
        connect(fit,&QPushButton::clicked,this,[this]{view_->resetView();});
        view_->surfaceError=[this](QString s){writeLog("Surface: "+s);auto session=sessionStart_;QTimer::singleShot(0,this,[this,s,session]{if(phase_!=Idle&&session==sessionStart_){if(background_||QGuiApplication::applicationState()!=Qt::ApplicationActive){resume_=true;finish("Graphics paused");}else if(s.startsWith("Graphics context changed")){if(!recovering_){recovering_=true;retries_.reset();}scheduleRecovery(s);}else connectionFailure(s);}});};
        view_->send=[this](const Packet& p){
            if(phase_!=Frames)return;
            if(pendingInputs_.load()>=256){
                QTimer::singleShot(0,this,[this,id=generation_]{if(current(id))transportFailure("Input worker backlog");});return;
            }
            ++pendingInputs_;auto id=generation_;
            onNetwork([this,n=network_,id,p]{n->input(id,p);--pendingInputs_;});
        };
        recoveryTimer_.setSingleShot(true);
        connect(&recoveryTimer_,&QTimer::timeout,this,[this]{
            if(!recovering_||background_||phase_!=Idle)return;
            if(retries_.begin())startConnection();
        });
        connect(qApp,&QGuiApplication::applicationStateChanged,this,[this](Qt::ApplicationState s){
            writeLog(QString("Application state %1").arg(int(s)));
            if(s==Qt::ApplicationHidden||s==Qt::ApplicationSuspended){
                if(background_)return;
                background_=true;resume_=resume_||recovering_||phase_!=Idle;recoveryTimer_.stop();recovering_=false;
                if(phase_!=Idle){view_->release();finish("Video paused — will reconnect");}
            }else if(s==Qt::ApplicationActive){
                background_=false;
                if(resume_){resume_=false;recovering_=true;retries_.reset();status("Resuming connection…");connect_->setEnabled(false);disconnect_->setEnabled(true);recoveryTimer_.start(350);}
                else restoreUiAfterFocus("Application active");
            }else view_->release();
        });
        connect(&timer_,&QTimer::timeout,this,[this]{
            sampleDiagnostics();
            if(background_)return;
            if(phase_!=Frames)return;
            if(recovering_&&view_->presented.count.load()>0){
                recovering_=false;retries_.reset();writeLog("Recovery: first frame presented");
            }
            if(!view_->presented.count.load()&&monotonicMs()-decodeStart_>8000){
                transportFailure("Timed out waiting for first video frame");return;
            }
            auto rendererError=view_->renderError();
            if(!rendererError.isEmpty()){writeLog("Native renderer error: "+rendererError);connectionFailure(rendererError);return;}
            auto error=view_->decoder.errorText();if(!error.isEmpty()){decoderFailure(error);return;}
            if(!view_->presented.count.load())return;
            uint64_t count=view_->decoder.rendered.load();
            status(QString("%1 × %2 | host %3 fps | decoded %4 fps | %5").arg(w_).arg(h_).arg(fps_).arg(count-lastFrames_).arg(hevc_?"H.265":"H.264")+(profileSaveFailed_?" | Target settings not saved":""));
            lastFrames_=count;
        });timer_.start(1000);
    }
    ~RemoteWindow() override {
        writeLog("Application exit");view_->eventLog={};phase_=Idle;
        guiHeartbeat_.stop();watchdogStop_=true;if(watchdog_.joinable())watchdog_.join();
        onNetwork([n=network_,id=generation_]{n->end(id);});
        networkThread_.quit();networkThread_.wait();view_->end();
    }
};
int main(int argc,char** argv){
    WxWidgets::configureAndroidInput();
    QCoreApplication::setAttribute(Qt::AA_UseOpenGLES);
    QSurfaceFormat f;f.setRenderableType(QSurfaceFormat::OpenGLES);f.setVersion(2,0);f.setSwapInterval(1);QSurfaceFormat::setDefaultFormat(f);
    QApplication app(argc,argv);app.setOrganizationName("Wx");app.setApplicationName("WxRemoteDesktop");app.setApplicationDisplayName("Wx Remote Desktop");
    WxWidgets::applyVividBlue(app);RemoteWindow window;window.showMaximized();return app.exec();
}
