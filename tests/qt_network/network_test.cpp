#include "../../android-client/stream_receiver.hpp"
#include <QCoreApplication>
#include <QTcpServer>
#include <QHostAddress>
#include <QThread>
#include <QElapsedTimer>
#include <iostream>
#include <thread>
#include <chrono>
#include <mutex>
using namespace wxrd;
static bool waitFor(const std::function<bool()>& predicate,int ms=5000){
    QElapsedTimer timer;timer.start();
    while(!predicate()&&timer.elapsed()<ms){
        QCoreApplication::processEvents();QThread::msleep(2);
    }
    return predicate();
}
static QByteArray wire(const Packet& p){return QByteArray(reinterpret_cast<const char*>(p.data()),p.size());}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    QTcpServer server;if(!server.listen(QHostAddress::LocalHost,0))return 1;
    StreamReceiver::Metrics metrics;
    std::atomic<unsigned> headers{0},errors{0},received{0};
    std::atomic<bool> ordered{true};
    std::atomic<uint64_t> failedId{0};
    std::atomic<StreamReceiver::Failure> failedKind{StreamReceiver::Failure::Transport};
    StreamReceiver::Hooks hooks;
    hooks.status=[](uint64_t,QString){};
    hooks.header=[&](uint64_t id,int w,int h,int fps,bool hevc){if((id==7||id==13)&&w==3840&&h==2160&&fps==60&&!hevc)++headers;};
    hooks.failed=[&](uint64_t id,StreamReceiver::Failure kind,QString){failedId=id;failedKind=kind;++errors;};
    hooks.queueDepth=[](){return size_t(0);};
    hooks.push=[&](uint64_t id,Bytes b){auto n=received.load();if(id!=7||b.size()!=128||b[0]!=n)ordered=false;++received;return true;};
    hooks.decoderError=[](){return QString();};hooks.hevcAvailable=[](){return true;};
    QThread worker;auto* receiver=new StreamReceiver(metrics,std::move(hooks),{1000,1000,1000});receiver->moveToThread(&worker);
    QObject::connect(&worker,&QThread::finished,receiver,&QObject::deleteLater);worker.start();
    auto result=[&]() -> int {
        QByteArray token(64,'a');auto port=server.serverPort();
        QMetaObject::invokeMethod(receiver,[&]{receiver->start(7,"127.0.0.1",port,token,true);},Qt::QueuedConnection);
        if(!waitFor([&]{return server.hasPendingConnections();}))return 2;
        auto* peer=server.nextPendingConnection();QByteArray nonce(32,'n');
        peer->write(nonce.left(7));peer->flush();QThread::msleep(10);peer->write(nonce.mid(7));peer->flush();
        if(!waitFor([&]{return peer->bytesAvailable()>=36;}))return 3;
        auto reply=peer->read(36);
        if(reply.left(32)!=QMessageAuthenticationCode::hash(nonce,token,QCryptographicHash::Sha256)||get(reinterpret_cast<const uint8_t*>(reply.constData())+32)!=(avcCapability|hevcCapability))return 4;
        QByteArray header=wire(packet(magic,3840,2160,60));
        peer->write(header.left(5));peer->flush();QThread::msleep(8);peer->write(header.mid(5));peer->flush();
        if(!waitFor([&]{return headers==1;}))return 5;
        QByteArray stream;
        for(unsigned i=0;i<60;++i){uint8_t length[4];put(length,128);stream.append(reinterpret_cast<const char*>(length),4);stream.append(QByteArray(128,char(i)));}
        peer->write(stream);peer->flush();
        if(!waitFor([&]{return peer->bytesToWrite()==0;}))return 6;
        QThread::msleep(30);if(received!=0)return 7; // no feed until surface handshake
        QMetaObject::invokeMethod(receiver,[&]{receiver->beginFrames(7);},Qt::QueuedConnection);
        // Deliberately do not pump this thread's event loop. Network/decoder handoff must progress.
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
        if(received!=60||!ordered||metrics.frames.count!=60||errors)return 8;
        Packet input=packet(Key,65,1,0);
        QMetaObject::invokeMethod(receiver,[&]{receiver->input(6,input);receiver->input(7,input);},Qt::QueuedConnection);
        if(!waitFor([&]{return peer->bytesAvailable()>=16;}))return 9;
        if(peer->readAll()!=wire(input)||metrics.inputs.count!=1)return 10;
        peer->abort();
        if(!waitFor([&]{return errors==1;}))return 11;
        if(metrics.epoch!=0)return 12;
        // Simulate the host being absent during a worker restart.
        server.close();
        auto start=[&](uint64_t id){QMetaObject::invokeMethod(receiver,[&,id]{receiver->start(id,"127.0.0.1",port,token,true);},Qt::QueuedConnection);};
        start(8);
        if(!waitFor([&]{return errors==2;})||failedId!=8||metrics.epoch!=0)return 13;
        if(!server.listen(QHostAddress::LocalHost,port))return 14;
        // TCP connects but no challenge arrives: deadline retires this epoch.
        start(9);
        if(!waitFor([&]{return server.hasPendingConnections();}))return 15;
        auto* noChallenge=server.nextPendingConnection();
        if(!waitFor([&]{return errors==3;})||failedId!=9||metrics.epoch!=0)return 16;
        noChallenge->abort();
        // HMAC sent, host never supplies a valid video header.
        start(10);
        if(!waitFor([&]{return server.hasPendingConnections();}))return 17;
        auto* noHeader=server.nextPendingConnection();QByteArray nonce2(32,'b');
        noHeader->write(nonce2);noHeader->flush();
        if(!waitFor([&]{return noHeader->bytesAvailable()>=36;})||
           noHeader->read(36).left(32)!=QMessageAuthenticationCode::hash(nonce2,token,QCryptographicHash::Sha256))return 18;
        if(!waitFor([&]{return errors==4;})||failedId!=10||metrics.epoch!=0)return 19;
        noHeader->abort();
        // Cancellation during handshake must not emit failure after timeout.
        start(11);
        if(!waitFor([&]{return server.hasPendingConnections();}))return 20;
        auto* cancelled=server.nextPendingConnection();
        QMetaObject::invokeMethod(receiver,[&]{receiver->end(11);},Qt::QueuedConnection);
        if(!waitFor([&]{return metrics.epoch==0;}))return 21;
        QThread::msleep(1200);if(errors!=4)return 22;
        cancelled->abort();
        // Invalid protocol must be distinguishable from a transient transport failure.
        start(12);
        if(!waitFor([&]{return server.hasPendingConnections();}))return 23;
        auto* invalid=server.nextPendingConnection();
        invalid->write(nonce2);invalid->flush();
        if(!waitFor([&]{return invalid->bytesAvailable()>=36;}))return 24;
        invalid->write(QByteArray(16,'x'));invalid->flush();
        if(!waitFor([&]{return errors==5;})||failedId!=12||failedKind!=StreamReceiver::Failure::Protocol)return 25;
        invalid->abort();
        // Fresh connection with a different challenge and same saved token.
        start(13);
        if(!waitFor([&]{return server.hasPendingConnections();}))return 26;
        auto* restored=server.nextPendingConnection();QByteArray nonce3(32,'c');
        restored->write(nonce3);restored->flush();
        if(!waitFor([&]{return restored->bytesAvailable()>=36;}))return 27;
        if(restored->read(36).left(32)!=QMessageAuthenticationCode::hash(nonce3,token,QCryptographicHash::Sha256))return 28;
        restored->write(header);restored->flush();
        if(!waitFor([&]{return headers==2;})||errors!=5||metrics.epoch!=13)return 29;
        QMetaObject::invokeMethod(receiver,[&]{receiver->end(12);},Qt::QueuedConnection); // stale cancel
        QThread::msleep(50);if(metrics.epoch!=13)return 30;
        QMetaObject::invokeMethod(receiver,[&]{receiver->end(13);},Qt::QueuedConnection);
        if(!waitFor([&]{return metrics.epoch==0;})||errors!=5)return 31;
        return 0;
    }();
    worker.quit();worker.wait();
    if(result){std::cerr<<"Network integration test stage "<<result<<" failed\n";return result;}
    std::cout<<"Worker handshake, surface gating, ordered 60-AU reception during GUI pause, generation-checked input, disconnect, restart/refusal, handshake deadlines, cancellation, malformed header and fresh HMAC passed\n";
}
