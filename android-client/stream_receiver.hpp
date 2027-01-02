#pragma once
#include "../common/client_flow.hpp"
#include "../common/diagnostics.hpp"
#include <QObject>
#include <QTcpSocket>
#include <QTimer>
#include <QMessageAuthenticationCode>
#include <QCryptographicHash>
#include <functional>

// The socket, timer, framing and pacing live entirely in one QThread.
// Callbacks may marshal control events to the GUI, never compressed frames.
class StreamReceiver final : public QObject {
public:
    enum class Failure { Transport, Protocol, Decoder, Pressure };
    struct Timing {int connectMs,challengeMs,headerMs;};
    struct Hooks {
        std::function<void(uint64_t,QString)> status;
        std::function<void(uint64_t,int,int,int,bool)> header;
        std::function<void(uint64_t,Failure,QString)> failed;
        std::function<size_t()> queueDepth;
        std::function<bool(uint64_t,wxrd::Bytes)> push;
        std::function<QString()> decoderError;
        std::function<bool()> hevcAvailable;
    };
    struct Metrics {
        wxrd::Stage bytes,frames,inputs,workerBeat;
        std::atomic<uint64_t> buffered{0};
        std::atomic<uint64_t> epoch{0};
    };
private:
    enum Phase {Idle,Nonce,Header,AwaitSurface,Frames};
    Phase phase_=Idle;
    uint64_t epoch_=0;
    QTcpSocket* socket_=nullptr;
    QTimer *pump_=nullptr,*beat_=nullptr,*deadline_=nullptr;
    Timing timing_;
    QByteArray incoming_,token_;
    qsizetype offset_=0;
    bool allowHevc_=false;
    wxrd::ReceivePacing pacing_;
    Hooks hooks_;
    Metrics& metrics_;
    static constexpr qsizetype capacity=qsizetype(wxrd::maxFrame)*2;
    qsizetype available() const {return incoming_.size()-offset_;}
    const uint8_t* data() const {return reinterpret_cast<const uint8_t*>(incoming_.constData()+offset_);}
    void take(qsizetype n){offset_+=n;metrics_.buffered=uint64_t(available());}
    void compact(){if(offset_){incoming_.remove(0,offset_);offset_=0;}}
    void schedule(int ms=1){if(phase_!=Idle&&phase_!=AwaitSurface&&!pump_->isActive())pump_->start(ms);}
    void fail(Failure kind,QString why){
        if(phase_==Idle)return;
        auto id=epoch_;end(id);hooks_.failed(id,kind,std::move(why));
    }
    void ensure(){
        if(pump_)return;
        pump_=new QTimer(this);pump_->setSingleShot(true);
        beat_=new QTimer(this);beat_->setInterval(250);
        connect(beat_,&QTimer::timeout,this,[this]{metrics_.workerBeat.mark();});beat_->start();
        connect(pump_,&QTimer::timeout,this,[this]{consume();});
        deadline_=new QTimer(this);deadline_->setSingleShot(true);deadline_->setTimerType(Qt::PreciseTimer);
        connect(deadline_,&QTimer::timeout,this,[this]{
            if(phase_==Nonce)fail(Failure::Transport,socket_->state()==QAbstractSocket::ConnectedState?
                "Timed out waiting for pairing challenge":"TCP connection timed out");
            else if(phase_==Header)fail(Failure::Transport,"Timed out waiting for authenticated video header");
        });
    }
    void newSocket(){
        socket_=new QTcpSocket(this);socket_->setReadBufferSize(capacity);
        connect(socket_,&QTcpSocket::connected,this,[this]{
            if(phase_==Idle)return;
            socket_->setSocketOption(QAbstractSocket::LowDelayOption,1);
            deadline_->start(timing_.challengeMs);
            hooks_.status(epoch_,"Receiving pairing challenge…");
        });
        // Coalesce readyRead notifications into one bounded, scheduled pump.
        connect(socket_,&QTcpSocket::readyRead,this,[this]{schedule();});
        connect(socket_,&QTcpSocket::disconnected,this,[this]{fail(Failure::Transport,"Host disconnected or denied connection");});
        connect(socket_,&QTcpSocket::errorOccurred,this,[this](auto){fail(Failure::Transport,socket_->errorString());});
    }
    void consume(){
        using namespace wxrd;
        if(phase_==Idle||phase_==AwaitSurface)return;
        metrics_.workerBeat.mark();
        compact();
        auto chunk=socket_->read(std::min<qint64>(256*1024,capacity-available()));
        if(!chunk.isEmpty()){if(phase_==Header||phase_==Frames)metrics_.bytes.mark(uint64_t(chunk.size()));incoming_+=chunk;}
        metrics_.buffered=uint64_t(available());
        unsigned fed=0;auto started=monotonicMs();
        for(;;){
            if(phase_==Nonce){
                if(available()<32)break;
                QByteArray nonce(reinterpret_cast<const char*>(data()),32);take(32);
                auto mac=QMessageAuthenticationCode::hash(nonce,token_,QCryptographicHash::Sha256);
                token_.fill(0);token_.clear();
                if(socket_->write(mac)!=mac.size()){fail(Failure::Transport,"Pairing write failed");return;}
                uint32_t caps=avcCapability;
                if(allowHevc_&&hooks_.hevcAvailable())caps|=hevcCapability;
                uint8_t cap[4];put(cap,caps);
                if(socket_->write(reinterpret_cast<const char*>(cap),4)!=4){fail(Failure::Transport,"Capability write failed");return;}
                phase_=Header;deadline_->start(timing_.headerMs);hooks_.status(epoch_,"Pairing response sent; waiting for host video…");
            }else if(phase_==Header){
                if(available()<16)break;
                auto p=data();auto m=get(p),w=get(p+4),h=get(p+8),f=get(p+12);
                if((m!=magic&&m!=hevcMagic)||w<2||w>4096||h<2||h>2160||w%2||h%2||f<15||f>120){fail(Failure::Protocol,"Invalid stream header");return;}
                take(16);deadline_->stop();
                phase_=AwaitSurface;hooks_.header(epoch_,int(w),int(h),int(f),m==hevcMagic);
                return;
            }else if(phase_==Frames){
                if(available()<4)break;
                auto len=get(data());
                if(!len||len>maxFrame){fail(Failure::Protocol,"Invalid video frame");return;}
                if(available()<qsizetype(4+len))break;
                auto decision=pacing_.inspect(hooks_.queueDepth(),monotonicMs());
                if(decision==ReceivePacing::Restart){fail(Failure::Pressure,"Decoder queue did not drain within 300 ms");return;}
                if(decision==ReceivePacing::Defer){schedule(5);return;}
                const auto p=data()+4;
                Bytes frame(p,p+len);take(4+len);metrics_.frames.mark();
                if(!hooks_.push(epoch_,std::move(frame))){
                    auto error=hooks_.decoderError();
                    fail(error.isEmpty()?Failure::Pressure:Failure::Decoder,error.isEmpty()?QString("Decoder queue overflow"):error);return;
                }
                // A bounded time and AU budget keeps input/stop responsive even under load.
                if(++fed>=ReceivePacing::batch||monotonicMs()-started>=3){schedule();return;}
            }else return;
        }
        if(socket_->bytesAvailable())schedule();
    }
public:
    StreamReceiver(Metrics& metrics,Hooks hooks,Timing timing={5000,7000,45000}):timing_(timing),hooks_(std::move(hooks)),metrics_(metrics){}
    void start(uint64_t id,QString host,uint16_t port,QByteArray token,bool hevc){
        ensure();end(epoch_);epoch_=id;metrics_.epoch=id;metrics_.bytes.reset();metrics_.frames.reset();metrics_.inputs.reset();metrics_.buffered=0;
        phase_=Nonce;token_=std::move(token);allowHevc_=hevc;pacing_.reset();
        newSocket();deadline_->start(timing_.connectMs);socket_->connectToHost(host,port);
    }
    void beginFrames(uint64_t id){
        if(id!=epoch_||phase_!=AwaitSurface)return;
        phase_=Frames;schedule();
    }
    void end(uint64_t id){
        if(id!=epoch_)return;
        phase_=Idle;metrics_.epoch=0;
        if(pump_)pump_->stop();
        if(deadline_)deadline_->stop();
        if(socket_){
            // A new socket for each epoch prevents delayed errors from an old
            // connection being mistaken for a failure of its replacement.
            QObject::disconnect(socket_,nullptr,this,nullptr);
            socket_->abort();socket_->deleteLater();socket_=nullptr;
        }
        incoming_.clear();offset_=0;token_.fill(0);token_.clear();metrics_.buffered=0;pacing_.reset();
    }
    void input(uint64_t id,const wxrd::Packet& p){
        if(id!=epoch_||phase_!=Frames)return;
        if(socket_->bytesToWrite()>65536){fail(Failure::Transport,"Input connection stalled");return;}
        if(socket_->write(reinterpret_cast<const char*>(p.data()),p.size())==qint64(p.size()))metrics_.inputs.mark();
        else fail(Failure::Transport,"Input write failed");
    }
};
