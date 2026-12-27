#pragma once

#include "wxform.h"

#include <QFrame>
#include <QKeyEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QStackedLayout>
#include <QVBoxLayout>
#include <QWidget>

namespace WxWidgets {

// A Windows-style command bar above the scrollable main view.
class AppWindow : public QWidget
{
public:
    enum class Body { Scrollable, OwnScrollBars };

    explicit AppWindow(const QString &title, int panelWidth = 580, Body body = Body::Scrollable)
        : layers(new QStackedLayout(this)), home(new QWidget)
    {
        qApp->installEventFilter(this);
        setWindowTitle(title);
        home->setObjectName("body");
        home->setAttribute(Qt::WA_StyledBackground);
        layers->addWidget(home);
        auto *layout = new QVBoxLayout(home);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        auto *commandBar = new QWidget;
        commandBar->setObjectName("commandBar");
        auto *commands = new QHBoxLayout(commandBar);
        commands->setContentsMargins(12, 6, 12, 6);
        auto *caption = new QLabel(title);
        caption->setObjectName("commandTitle");
        commands->addWidget(caption);
        commands->addStretch();
        layout->addWidget(commandBar);

        commandButtons = new QHBoxLayout;
        commands->addLayout(commandButtons);
        auto *surface = new QWidget;
        if (body == Body::Scrollable) {
            auto *scroll = new QScrollArea(home);
            scroll->setWidgetResizable(true);
            scroll->setFrameShape(QFrame::NoFrame);
            layout->addWidget(scroll, 1);
            scroll->setWidget(surface);
        } else {
            layout->addWidget(surface, 1);
        }
        auto *center = new QHBoxLayout(surface);
        center->addStretch();
        auto *panel = new QFrame;
        panel->setObjectName("dialogPanel");
        panel->setMaximumWidth(panelWidth);
        if (body == Body::Scrollable)
            center->addWidget(panel, 100, Qt::AlignTop);
        else
            center->addWidget(panel, 100);
        center->addStretch();
        content = new QVBoxLayout(panel);
        content->setContentsMargins(14, 9, 14, 12);
    }

protected:
#ifdef Q_OS_ANDROID
    bool event(QEvent *event) override
    {
        // Wx File Explorer expands the dirty region before Qt submits a frame.
        if (event->type() == QEvent::UpdateRequest && isVisible())
            update();
        return QWidget::event(event);
    }
#endif

    bool eventFilter(QObject *target, QEvent *event) override
    {
        const auto type = event->type();
        if (type != QEvent::KeyPress && type != QEvent::KeyRelease && type != QEvent::ShortcutOverride)
            return QWidget::eventFilter(target, event);
        const auto *widget = qobject_cast<QWidget *>(target);
        auto *form = dynamic_cast<Form *>(layers->currentWidget());
        if (!form || !widget || widget->window() != this
                || static_cast<QKeyEvent *>(event)->key() != Qt::Key_Back)
            return QWidget::eventFilter(target, event);
        event->accept();
        return form->handleBack(type);
    }

    QStackedLayout *layers;
    QWidget *home;
    QHBoxLayout *commandButtons;
    QVBoxLayout *content;
};
} // namespace WxWidgets
