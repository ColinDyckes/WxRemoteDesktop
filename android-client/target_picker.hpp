#pragma once
#include <QWidget>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QLabel>
#include <QStringList>
#include <functional>

namespace wxrd {
// No Qt::Popup/native window: the list lives within the existing Wx form.
// Register each button with the form's touch-event bridge.
class TargetPicker final : public QWidget {
    QLineEdit* edit_;
    QPushButton* arrow_;
    QScrollArea* list_;
public:
    std::function<void(QString)> selected;
    std::function<void()> newTarget;
    std::function<void()> changedLayout;
    TargetPicker(const QString& current,const QStringList& names,
                 const std::function<void(QAbstractButton*)>& acceptTouch,
                 QWidget* parent=nullptr):QWidget(parent){
        auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(4);
        auto* row=new QHBoxLayout;row->setContentsMargins(0,0,0,0);row->setSpacing(4);
        edit_=new QLineEdit(current);edit_->setObjectName("targetName");edit_->setMaxLength(128);
        edit_->setProperty("wxKeepOpenOnReturn",true);row->addWidget(edit_,1);
        arrow_=new QPushButton(QStringLiteral("▼"));arrow_->setObjectName("targetArrow");
        arrow_->setAccessibleName("Saved targets");arrow_->setToolTip("Show saved targets");
        arrow_->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);
        row->addWidget(arrow_);acceptTouch(arrow_);layout->addLayout(row);
        list_=new QScrollArea;list_->setObjectName("targetList");list_->setWidgetResizable(true);
        list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto* panel=new QWidget;auto* items=new QVBoxLayout(panel);items->setContentsMargins(2,2,2,2);items->setSpacing(3);
        auto add=[&](const QString& title,auto action){
            auto* button=new QPushButton(title);button->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
            button->setToolTip(title);acceptTouch(button);items->addWidget(button);
            connect(button,&QPushButton::clicked,this,action);return button;
        };
        add(QStringLiteral("New target…"),[this]{edit_->clear();setExpanded(false);if(newTarget)newTarget();edit_->setFocus(Qt::OtherFocusReason);});
        for(const auto& name:names)add(name,[this,name]{edit_->setText(name);setExpanded(false);if(selected)selected(name);});
        list_->setWidget(panel);items->activate();
        list_->setFixedHeight(qMin(220,panel->sizeHint().height()+8));layout->addWidget(list_);list_->hide();
        auto* count=new QLabel(QString("Saved targets: %1").arg(names.size()));count->setObjectName("targetCount");layout->addWidget(count);
        connect(arrow_,&QPushButton::clicked,this,[this]{setExpanded(list_->isHidden());});
    }
    QString text() const{return edit_->text();}
    void setExpanded(bool open){
        list_->setVisible(open);arrow_->setText(open?QStringLiteral("▲"):QStringLiteral("▼"));
        if(changedLayout)changedLayout();
    }
};
}
