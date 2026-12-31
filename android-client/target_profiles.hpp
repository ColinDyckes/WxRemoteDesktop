#pragma once
#include <QJsonObject>
#include <QJsonDocument>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QSaveFile>
#include <QtGlobal>

namespace wxrd {
// The persisted data contains protected tokens only. Encryption/decryption
// remains in Android Keystore, outside this portable file codec.
struct TargetProfiles {
    QJsonObject entries;
    QString lastTarget;
    bool allowHevc=true,nativeEngine=true;
    bool decode(const QJsonObject& doc,int defaultPort){
        TargetProfiles next;
        next.allowHevc=doc.value("allowHevc").toBool(true);
        next.nativeEngine=doc.value("nativeEngine").toBool(true);
        if(doc.contains("profileCount")){
            bool valid=false;
            const int count=doc.value("profileCount").toString().toInt(&valid);
            if(!valid||count<0||count>256)return false;
            next.lastTarget=doc.value("lastTarget").toString();
            for(int i=0;i<count;++i){
                const auto key=QString("profile.%1.").arg(i);
                const auto name=doc.value(key+"name").toString();
                if(name.isEmpty()||name.size()>128||next.entries.contains(name))return false;
                next.entries.insert(name,QJsonObject{{"hostAddress",doc.value(key+"hostAddress")},
                    {"port",doc.value(key+"port").toString().toInt()},{"protectedToken",doc.value(key+"protectedToken")}});
            }
            if(count&&!next.entries.contains(next.lastTarget))return false;
        }else if(doc.contains("hostAddress")){
            next.lastTarget=doc.value("hostAddress").toString();
            if(!next.lastTarget.isEmpty())next.entries.insert(next.lastTarget,QJsonObject{
                {"hostAddress",next.lastTarget},{"port",qBound(1,doc.value("port").toInt(defaultPort),65535)},
                {"protectedToken",doc.value("protectedToken")}});
        }else return false;
        *this=next;return true;
    }
    bool load(const QString& path,int defaultPort){
        QFile f(path);
        if(!f.open(QIODevice::ReadOnly)||f.size()>1024*1024)return false;
        QJsonParseError error;auto doc=QJsonDocument::fromJson(f.readAll(),&error);
        return error.error==QJsonParseError::NoError&&doc.isObject()&&decode(doc.object(),defaultPort);
    }
    bool save(const QString& path,int defaultPort) const{
        if(entries.size()>256||lastTarget.isEmpty()||!entries.contains(lastTarget))return false;
        QJsonObject doc{{"lastTarget",lastTarget},{"profileCount",QString::number(entries.size())},
            {"allowHevc",allowHevc},{"nativeEngine",nativeEngine}};
        int i=0;for(auto it=entries.constBegin();it!=entries.constEnd();++it){
            auto key=QString("profile.%1.").arg(i++);auto o=it.value().toObject();
            doc.insert(key+"name",it.key());doc.insert(key+"hostAddress",o.value("hostAddress"));
            doc.insert(key+"port",QString::number(o.value("port").toInt(defaultPort)));
            doc.insert(key+"protectedToken",o.value("protectedToken"));
        }
        QDir().mkpath(QFileInfo(path).absolutePath());QSaveFile f(path);
        if(!f.open(QIODevice::WriteOnly)||!f.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner))return false;
        auto data=QJsonDocument(doc).toJson();
        return f.write(data)==data.size()&&f.commit();
    }
};
}
