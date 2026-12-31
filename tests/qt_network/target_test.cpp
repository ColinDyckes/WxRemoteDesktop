#include "../../android-client/target_picker.hpp"
#include "../../android-client/target_profiles.hpp"
#include "../../android-client/wxwidgets/wxform.h"
#include <QApplication>
#include <QTemporaryDir>
#include <QStackedLayout>
#include <QTest>
#include <iostream>
#include <cstdlib>

static void check(bool ok,const char* message){
    if(!ok){std::cerr<<message<<'\n';std::exit(1);}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);
    wxrd::TargetProfiles profiles;
    QTemporaryDir dir;check(dir.isValid(),"temporary dir");
    auto path=dir.filePath("WxRemoteDesktopTargets.json");
    check(profiles.decode(QJsonObject{{"hostAddress","192.0.2.1"},{"port",48990},
        {"protectedToken","cipher-one"},{"allowHevc",false}},48990),"legacy decode");
    check(profiles.entries.size()==1&&profiles.lastTarget=="192.0.2.1","legacy profile");
    profiles.entries.insert("MiniPC",QJsonObject{{"hostAddress","192.0.2.2"},
        {"port",49000},{"protectedToken","cipher-two"}});
    profiles.lastTarget="MiniPC";
    check(profiles.save(path,48990),"atomic save");
    wxrd::TargetProfiles loaded;
    check(loaded.load(path,48990),"reopen settings");
    check(loaded.lastTarget=="MiniPC"&&loaded.entries==profiles.entries&&
        !loaded.allowHevc,"two profiles and prefs round trip");
    loaded.entries.insert("MiniPC",QJsonObject{{"hostAddress","192.0.2.3"},
        {"port",49001},{"protectedToken","cipher-three"}});
    check(loaded.save(path,48990)&&profiles.load(path,48990),"update and reopen");
    check(profiles.entries.size()==2&&profiles.entries.value("192.0.2.1").toObject().value("protectedToken")=="cipher-one"&&
          profiles.entries.value("MiniPC").toObject().value("port").toInt()==49001,"update retains other profile");
    check(!profiles.decode(QJsonObject{{"profileCount","2"},{"lastTarget","MiniPC"}},48990)
        &&profiles.entries.size()==2,"incomplete data rejected without partial replacement");
    QWidget window;window.resize(700,650);auto* layers=new QStackedLayout(&window);
    layers->addWidget(new QWidget);
    auto* form=new WxWidgets::Form(*layers,"Connect to Windows","Connect");
    auto* picker=new wxrd::TargetPicker(profiles.lastTarget,profiles.entries.keys(),
        [form](QAbstractButton* button){form->acceptTouch(button);});
    picker->changedLayout=[form]{form->refreshForm();};
    form->rows->addRow("Target Machine",picker);
    QString selected;bool newTarget=false;
    picker->selected=[&](QString name){selected=name;};
    picker->newTarget=[&]{newTarget=true;};
    form->open();window.show();app.processEvents();
    auto* arrow=picker->findChild<QPushButton*>("targetArrow");
    auto* list=picker->findChild<QScrollArea*>("targetList");
    auto* counter=picker->findChild<QLabel*>("targetCount");
    check(arrow&&list&&counter&&counter->text()=="Saved targets: 2"&&list->isHidden(),"initial field/count");
    check(arrow->testAttribute(Qt::WA_AcceptTouchEvents),"arrow touch bridge registered");
    QTest::mouseClick(arrow,Qt::LeftButton);app.processEvents();
    check(list->isVisible()&&list->window()==&window,"expanded in same widget window");
    auto item=[&](QString text){for(auto* b:list->findChildren<QPushButton*>())if(b->text()==text)return b;return static_cast<QPushButton*>(nullptr);};
    auto* first=item("192.0.2.1");check(first&&first->testAttribute(Qt::WA_AcceptTouchEvents),"saved row and touch bridge");
    QTest::mouseClick(first,Qt::LeftButton);app.processEvents();
    check(selected=="192.0.2.1"&&picker->text()==selected&&list->isHidden(),"saved selection");
    QTest::mouseClick(arrow,Qt::LeftButton);app.processEvents();
    auto* fresh=item(QStringLiteral("New target…"));check(fresh,"new option");
    QTest::mouseClick(fresh,Qt::LeftButton);app.processEvents();
    check(newTarget&&picker->text().isEmpty()&&list->isHidden(),"new target");
    form->closeForm();app.processEvents();
    // Empty list still has an actionable dropdown.
    wxrd::TargetPicker empty({}, {}, [](QAbstractButton*){});
    empty.show();app.processEvents();
    auto* emptyArrow=empty.findChild<QPushButton*>("targetArrow");
    QTest::mouseClick(emptyArrow,Qt::LeftButton);app.processEvents();
    check(empty.findChild<QScrollArea*>("targetList")->isVisible(),"empty dropdown opens");
    std::cout<<"Target profile migration, two-target atomic persistence, update, invalid data and inline dropdown tests passed\n";
}
