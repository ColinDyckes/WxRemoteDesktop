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
    StreamReceiver::Hooks hooks;
    hooks.status=[](uint64_t,QString){};
    hooks.header=[&](uint64_t id,int w,int h,int fps,bool hevc){if(id==7&&w==3840&&h==2160&&fps==60&&!hevc)++headers;};
    hooks.failed=[&](uint64_t,StreamReceiver::Failure,QString){++errors;};
    hooks.queueDepth=[](){return size_t(0);};
    hooks.push=[&](uint64_t id,Bytes b){auto n=received.load();if(id!=7||b.size()!=128||b[0]!=n)ordered=false;++received;return true;};
    hooks.decoderError=[](){return QString();};hooks.hevcAvailable=[](){return true;};
    QThread worker;auto* receiver=new StreamReceiver(metrics,std::move(hooks));receiver->moveToThread(&worker);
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
        return 0;
    }();
    worker.quit();worker.wait();
    if(result){std::cerr<<"Network integration test stage "<<result<<" failed\n";return result;}
    std::cout<<"Worker handshake, surface gating, ordered 60-AU reception during GUI pause, generation-checked input, disconnect passed\n";
}
