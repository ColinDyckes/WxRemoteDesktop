#include "wxwidgets/wxappearance.h"
#include "wxwidgets/wxappwindow.h"
#include "wxwidgets/wxform.h"
#include "decoder.hpp"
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
    uint64_t shown_=0;
    bool haveFrame_=false, active_=false, panMode_=false, touchDown_=false, mousePan_=false, tabletPan_=false;
    uint32_t tabletButton_=0;
    QPointF last_, pinchCenter_;
    double pinchDistance_=0,zoom_=1;
    QPointF pan_;
    int srcW_=3840,srcH_=2160;
    QTimer redraw_;
    Viewport viewport() const {return Viewport::fit(qMax(1,width()),qMax(1,height()),srcW_,srcH_,zoom_,pan_.x(),pan_.y());}
    void identity(){for(int i=0;i<16;++i)matrix_[i]=(i%5==0?1.0f:0.0f);}
    void emitPacket(Kind k,uint32_t a=0,uint32_t b=0){if(active_&&send)send(packet(k,a,b));}
    bool move(QPointF p,bool clamp=false){auto v=viewport();if(!clamp&&!v.contains(p.x(),p.y()))return false;auto n=v.point(p.x(),p.y());emitPacket(Move,n[0],n[1]);return true;}
    void zoomAt(double factor,QPointF anchor){
        auto old=viewport();double u=(anchor.x()-old.x)/old.w,v=(anchor.y()-old.y)/old.h;
        zoom_=qBound(1.0,zoom_*factor,8.0);auto next=viewport();
        pan_+=anchor-QPointF(next.x+u*next.w,next.y+v*next.h);
        constrain();update();
    }
    void constrain(){
        auto fit=Viewport::fit(qMax(1,width()),qMax(1,height()),srcW_,srcH_,zoom_);
        double mx=qMax(0.0,(fit.w-width())/2),my=qMax(0.0,(fit.h-height())/2);
        pan_.setX(qBound(-mx,pan_.x(),mx));pan_.setY(qBound(-my,pan_.y(),my));
    }
    void localDrag(QPointF p){pan_+=p-last_;last_=p;constrain();update();}
    void cleanup(){
        redraw_.stop();decoder.stop();active_=false;
        if(native_){ANativeWindow_release(native_);native_=nullptr;}
        if(surface_.isValid())surface_.callMethod<void>("release");
        if(surfaceTexture_.isValid())surfaceTexture_.callMethod<void>("release");
        surface_=QJniObject();surfaceTexture_=QJniObject();
        if(texture_&&context()&&QOpenGLContext::currentContext()==context())glDeleteTextures(1,&texture_);
        texture_=0;shader_.reset();haveFrame_=false;
    }
public:
    Decoder decoder;
    std::function<void(const Packet&)> send;
    std::function<void(QString)> surfaceError;
    explicit VideoView(QWidget* parent=nullptr):QOpenGLWidget(parent){
        setMouseTracking(true);setFocusPolicy(Qt::StrongFocus);setAttribute(Qt::WA_AcceptTouchEvents);
        setAttribute(Qt::WA_InputMethodEnabled);setInputMethodHints(Qt::ImhNoPredictiveText|Qt::ImhSensitiveData);
        identity();redraw_.setTimerType(Qt::PreciseTimer);redraw_.setInterval(8);
        connect(&redraw_,&QTimer::timeout,this,[this]{if(active_)update();});
    }
    ~VideoView() override {if(context())makeCurrent();cleanup();if(context())doneCurrent();}
    bool begin(int w,int h,int fps){
        if(!native_||!shader_||!shader_->isLinked())return false;
        srcW_=w;srcH_=h;shown_=0;haveFrame_=false;resetView();
        surfaceTexture_.callMethod<void>("setDefaultBufferSize","(II)V",w,h);
        active_=decoder.start(native_,w,h,fps);
        if(active_)redraw_.start();
        return active_;
    }
    void end(){release();active_=false;redraw_.stop();decoder.stop();haveFrame_=false;update();}
    void release(){emitPacket(Release);touchDown_=mousePan_=tabletPan_=false;tabletButton_=0;pinchDistance_=0;}
    void panMode(bool b){release();panMode_=b;setFocus();}
    void zoomStep(bool in){zoomAt(in?1.25:0.8,QPointF(width()/2.0,height()/2.0));setFocus();}
    void resetView(){zoom_=1;pan_=QPointF();update();}
    void showKeyboard(){setFocus(Qt::OtherFocusReason);QGuiApplication::inputMethod()->show();}
    void sendText(const QString& s){for(QChar c:s)if(c.unicode())emitPacket(Text,c.unicode());}
protected:
    void initializeGL() override {
        initializeOpenGLFunctions();identity();
        connect(context(),&QOpenGLContext::aboutToBeDestroyed,this,[this]{
            if(active_&&surfaceError)surfaceError("Graphics context changed; reconnect");
            makeCurrent();cleanup();doneCurrent();
        },Qt::DirectConnection);
        glGenTextures(1,&texture_);glBindTexture(GL_TEXTURE_EXTERNAL_OES,texture_);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        surfaceTexture_=QJniObject("android/graphics/SurfaceTexture","(I)V",jint(texture_));
        if(!surfaceTexture_.isValid()){if(surfaceError)surfaceError("Cannot create SurfaceTexture");return;}
        surface_=QJniObject("android/view/Surface","(Landroid/graphics/SurfaceTexture;)V",surfaceTexture_.object<jobject>());
        if(!surface_.isValid()){if(surfaceError)surfaceError("Cannot create decoder surface");return;}
        QJniEnvironment env;native_=ANativeWindow_fromSurface(env.jniEnv(),surface_.object<jobject>());
        shader_=std::make_unique<QOpenGLShaderProgram>();
        bool ok=shader_->addShaderFromSourceCode(QOpenGLShader::Vertex,
            "attribute vec2 position; attribute vec2 uv; uniform mat4 texMatrix; varying vec2 tc; void main(){gl_Position=vec4(position,0.,1.); tc=(texMatrix*vec4(uv,0.,1.)).xy;}");
        ok=ok&&shader_->addShaderFromSourceCode(QOpenGLShader::Fragment,
            "#extension GL_OES_EGL_image_external : require\nprecision mediump float; varying vec2 tc; uniform samplerExternalOES frame; void main(){gl_FragColor=texture2D(frame,tc);}");
        if(!ok||!shader_->link()){if(surfaceError)surfaceError("External GPU texture shader unavailable: "+shader_->log());}
    }
    void paintGL() override {
        glClearColor(0.025f,0.035f,0.05f,1);glClear(GL_COLOR_BUFFER_BIT);
        if(!active_||!shader_||!shader_->isLinked())return;
        auto r=decoder.rendered.load(std::memory_order_acquire);
        if(r!=shown_){
            surfaceTexture_.callMethod<void>("updateTexImage");
            QJniEnvironment env;
            auto arr=env->NewFloatArray(16);
            if(arr){surfaceTexture_.callMethod<void>("getTransformMatrix","([F)V",arr);
                env->GetFloatArrayRegion(arr,0,16,matrix_);env->DeleteLocalRef(arr);}
            shown_=r;haveFrame_=true;
        }
        if(!haveFrame_)return;
        auto v=viewport();
        float l=float(2*v.x/width()-1),rgt=float(2*(v.x+v.w)/width()-1);
        float t=float(1-2*v.y/height()),b=float(1-2*(v.y+v.h)/height());
        const GLfloat pos[]={l,b,rgt,b,l,t,rgt,t},uv[]={0,0,1,0,0,1,1,1};
        shader_->bind();glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_EXTERNAL_OES,texture_);
        shader_->setUniformValue("frame",0);
        GLint uniform=shader_->uniformLocation("texMatrix");glUniformMatrix4fv(uniform,1,GL_FALSE,matrix_);
        shader_->enableAttributeArray("position");shader_->setAttributeArray("position",GL_FLOAT,pos,2);
        shader_->enableAttributeArray("uv");shader_->setAttributeArray("uv",GL_FLOAT,uv,2);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        shader_->disableAttributeArray("position");shader_->disableAttributeArray("uv");shader_->release();
    }
    void resizeGL(int,int) override {constrain();}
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
            mousePan_=false;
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
            else if(move(p)){tabletButton_=buttonId(e->button());if(!tabletButton_)tabletButton_=1;emitPacket(Button,tabletButton_,1);}
        }else if(e->type()==QEvent::TabletMove){
            if(panMode_){if(tabletPan_)localDrag(p);}else move(p,tabletButton_!=0);
        }else if(e->type()==QEvent::TabletRelease){
            if(tabletButton_){move(p,true);emitPacket(Button,tabletButton_,0);tabletButton_=0;}tabletPan_=false;
        }
        e->accept();
    }
    bool event(QEvent* e) override {
        if(e->type()==QEvent::TouchBegin||e->type()==QEvent::TouchUpdate||e->type()==QEvent::TouchEnd||e->type()==QEvent::TouchCancel){
            auto* t=static_cast<QTouchEvent*>(e);auto pts=t->points();
            if(e->type()==QEvent::TouchCancel||pts.isEmpty()){if(touchDown_)emitPacket(Button,1,0);touchDown_=false;pinchDistance_=0;e->accept();return true;}
            auto p=pts.first().position();
            if(panMode_){
                if(pts.size()>=2&&e->type()!=QEvent::TouchEnd){
                    auto q=pts[1].position();auto c=(p+q)/2;double d=QLineF(p,q).length();
                    if(pinchDistance_>1){pan_+=c-pinchCenter_;zoomAt(d/pinchDistance_,c);}
                    pinchDistance_=d;pinchCenter_=c;last_=p;
                }else{
                    if(e->type()==QEvent::TouchBegin||pinchDistance_>0)last_=p;
                    else if(e->type()==QEvent::TouchUpdate)localDrag(p);
                    pinchDistance_=0;
                }
            }else if(e->type()==QEvent::TouchBegin){
                setFocus();touchDown_=move(p);if(touchDown_)emitPacket(Button,1,1);
            }else if(e->type()==QEvent::TouchUpdate&&touchDown_)move(p,true);
            else if(e->type()==QEvent::TouchEnd&&touchDown_){move(p,true);emitPacket(Button,1,0);touchDown_=false;}
            e->accept();return true;
        }
        // Accept Tab/F-keys etc rather than letting Qt focus-traversal or shortcuts intercept.
        if(active_&&e->type()==QEvent::ShortcutOverride){e->accept();return true;}
        return QOpenGLWidget::event(e);
    }
    bool focusNextPrevChild(bool) override {return !active_&&QOpenGLWidget::focusNextPrevChild(true);}
    void focusOutEvent(QFocusEvent* e) override {release();QOpenGLWidget::focusOutEvent(e);}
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
    QTcpSocket socket_;
    QByteArray incoming_,token_;
    enum Phase {Idle,Nonce,Header,Frames} phase_=Idle;
    QString host_;
    QTimer timer_;
    int fps_=0,w_=0,h_=0;
    uint64_t lastFrames_=0;
    void status(QString s){status_->setText(s);}
    void finish(QString why){
        phase_=Idle;view_->end();socket_.abort();incoming_.clear();token_.fill(0);token_.clear();
        connect_->setEnabled(true);disconnect_->setEnabled(false);status(why);
    }
    void consume(){
        incoming_+=socket_.readAll();
        if(incoming_.size()>qsizetype(maxFrame)*2){finish("Receive buffer exceeded");return;}
        for(;;){
            if(phase_==Nonce){
                if(incoming_.size()<32)return;
                auto nonce=incoming_.left(32);incoming_.remove(0,32);
                auto mac=QMessageAuthenticationCode::hash(nonce,token_,QCryptographicHash::Sha256);
                socket_.write(mac);token_.fill(0);token_.clear();phase_=Header;
                status("Pairing sent. Type YES in the Windows host console.");
            }else if(phase_==Header){
                if(incoming_.size()<16)return;
                auto p=reinterpret_cast<const uint8_t*>(incoming_.constData());
                auto m=get(p),w=get(p+4),h=get(p+8),f=get(p+12);
                if(m!=magic||w<2||w>4096||h<2||h>2160||w%2||h%2||f<15||f>120){finish("Invalid stream header");return;}
                incoming_.remove(0,16);
                if(!view_->begin(int(w),int(h),int(f))){finish("GPU surface not ready");return;}
                w_=int(w);h_=int(h);fps_=int(f);lastFrames_=0;phase_=Frames;view_->setFocus();status("Waiting for first video frame...");
            }else if(phase_==Frames){
                if(incoming_.size()<4)return;
                const auto len=get(reinterpret_cast<const uint8_t*>(incoming_.constData()));
                if(!len||len>maxFrame){finish("Invalid video frame");return;}
                if(incoming_.size()<qsizetype(4+len))return;
                const auto p=reinterpret_cast<const uint8_t*>(incoming_.constData())+4;
                Bytes data(p,p+len);incoming_.remove(0,4+len);
                if(!view_->decoder.push(std::move(data))){finish("Decoder backlog or failure — lower host bitrate/frame rate and reconnect");return;}
            }else return;
        }
    }
    void connectDialog(){
        auto* form=new WxWidgets::Form(*layers,"Connect to Windows","Connect");
        auto* host=new QLineEdit(host_);host->setPlaceholderText("Windows LAN / VPN IPv4 address");
        auto* token=new QLineEdit;token->setPlaceholderText("64-character pairing token");token->setEchoMode(QLineEdit::Password);
        form->rows->addRow("Host IPv4",host);form->rows->addRow("Pairing token",token);
        form->validate=[form,host,token]{
            QHostAddress a;
            if(!a.setAddress(host->text().trimmed())||a.protocol()!=QAbstractSocket::IPv4Protocol||!QRegularExpression("^[0-9a-fA-F]{64}$").match(token->text().trimmed()).hasMatch()){
                form->showError("Enter an IPv4 address and the host's 64-character hexadecimal token.");return false;
            }return true;
        };
        form->open([this,host,token](bool ok){
            if(!ok)return;
            host_=host->text().trimmed();QSettings().setValue("host",host_);
            token_=token->text().trimmed().toLower().toLatin1();token->clear();
            phase_=Nonce;connect_->setEnabled(false);disconnect_->setEnabled(true);
            incoming_.clear();status("Connecting…");
            socket_.connectToHost(host_,uint16_t(port));
        });
    }
public:
    RemoteWindow():AppWindow("Wx Remote Desktop 0.1.2",10000,Body::OwnScrollBars){
        content->setContentsMargins(0,0,0,0);content->setSpacing(0);
        view_=new VideoView;content->addWidget(view_,1);status_=new QLabel("Start the Windows host, then Connect.");
        status_->setMargin(5);content->addWidget(status_);
        auto make=[&](QString s){auto* b=new QPushButton(s);b->setFocusPolicy(Qt::NoFocus);commandButtons->addWidget(b);return b;};
        connect_=make("Connect");disconnect_=make("Disconnect");disconnect_->setEnabled(false);
        auto* keyboard=make("Keyboard");auto* mode=make("Pan");mode->setCheckable(true);auto* minus=make("−");auto* plus=make("+");auto* fit=make("Fit");
        host_=QSettings().value("host").toString();
        connect(connect_,&QPushButton::clicked,this,[this]{connectDialog();});
        connect(disconnect_,&QPushButton::clicked,this,[this]{view_->release();socket_.flush();finish("Disconnected");});
        connect(keyboard,&QPushButton::clicked,view_,&VideoView::showKeyboard);
        connect(mode,&QPushButton::toggled,view_,&VideoView::panMode);
        connect(minus,&QPushButton::clicked,this,[this]{view_->zoomStep(false);});
        connect(plus,&QPushButton::clicked,this,[this]{view_->zoomStep(true);});
        connect(fit,&QPushButton::clicked,this,[this]{view_->resetView();});
        connect(&socket_,&QTcpSocket::connected,this,[this]{socket_.setSocketOption(QAbstractSocket::LowDelayOption,1);status("Receiving pairing challenge…");});
        connect(&socket_,&QTcpSocket::readyRead,this,[this]{consume();});
        connect(&socket_,&QTcpSocket::disconnected,this,[this]{if(phase_!=Idle)finish("Host disconnected or denied connection");});
        connect(&socket_,&QTcpSocket::errorOccurred,this,[this](auto){if(phase_!=Idle)finish(socket_.errorString());});
        view_->surfaceError=[this](QString s){QTimer::singleShot(0,this,[this,s]{finish(s);});};
        view_->send=[this](const Packet& p){
            if(phase_!=Frames)return;
            if(socket_.bytesToWrite()>65536){QTimer::singleShot(0,this,[this]{finish("Input connection stalled");});return;}
            socket_.write(reinterpret_cast<const char*>(p.data()),p.size());
        };
        connect(qApp,&QGuiApplication::applicationStateChanged,this,[this](Qt::ApplicationState s){if(s!=Qt::ApplicationActive&&phase_!=Idle){view_->release();socket_.flush();finish("Paused — reconnect to resume");}});
        connect(&timer_,&QTimer::timeout,this,[this]{
            if(phase_!=Frames)return;
            auto error=view_->decoder.errorText();if(!error.isEmpty()){finish(error);return;}
            uint64_t count=view_->decoder.rendered.load();
            status(QString("%1 × %2 | host %3 fps | decoded %4 fps | H.264").arg(w_).arg(h_).arg(fps_).arg(count-lastFrames_));
            lastFrames_=count;
        });timer_.start(1000);
    }
    ~RemoteWindow() override {phase_=Idle;view_->end();socket_.abort();}
};
int main(int argc,char** argv){
    WxWidgets::configureAndroidInput();
    QCoreApplication::setAttribute(Qt::AA_UseOpenGLES);
    QSurfaceFormat f;f.setRenderableType(QSurfaceFormat::OpenGLES);f.setVersion(2,0);f.setSwapInterval(1);QSurfaceFormat::setDefaultFormat(f);
    QApplication app(argc,argv);app.setOrganizationName("Wx");app.setApplicationName("WxRemoteDesktop");app.setApplicationDisplayName("Wx Remote Desktop");
    WxWidgets::applyVividBlue(app);RemoteWindow window;window.showMaximized();return app.exec();
}
