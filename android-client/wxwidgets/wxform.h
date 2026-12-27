#pragma once

#include "wxkeyboard.h"

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputMethod>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QStackedLayout>
#include <QTouchEvent>
#include <QVBoxLayout>
#include <functional>
#include <optional>

namespace WxWidgets {

// A dialog on the browser surface shares the same Android input and backing
// store as the file views. Its form scrolls when the keyboard reduces space.
class Form final : public QWidget {
public:
    enum class Body { Scrollable, OwnScrollBar };
    enum class FooterPlacement { SeparateRow, Inline };

    Form(QStackedLayout &layers, const QString &title, const QString &acceptText,
         int panelWidth = 570, Body body = Body::Scrollable)
        : layers_(layers)
    {
        setObjectName("dialogShade");
        setAttribute(Qt::WA_StyledBackground);
        revealTimer_.setSingleShot(true);
        connect(&revealTimer_, &QTimer::timeout, this, [this] {
            if (!pendingEditor_ || !pendingEditor_->hasFocus() || !isVisible())
                return;
            revealField(pendingEditor_);
#ifdef Q_OS_ANDROID
            auto *input = QGuiApplication::inputMethod();
            if (!input->isVisible() && (!keyboardRequest_.isValid() || keyboardRequest_.elapsed() > 350)) {
                keyboardRequest_.start();
                input->show();
            }
#endif
        });
        overlay_ = new QVBoxLayout(this);
        auto *overlay = overlay_;
        overlay->setContentsMargins(10, 6, 10, 6);
        overlay->addStretch(1);

        auto *panel = new QFrame;
        panel->setObjectName("dialogPanel");
        panel->setMaximumWidth(panelWidth);
        panel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(1, 1, 1, 1);
        layout->setSpacing(0);
        auto *heading = label(QGuiApplication::applicationDisplayName());
        heading->setObjectName("dialogCaption");
        layout->addWidget(heading);

        auto *content = new QWidget;
        content->setObjectName("dialogContent");
        rows = new QFormLayout(content);
        rows->setContentsMargins(18, 10, 18, 14);
        rows->setSpacing(9);
        auto *titleLabel = label(title);
        titleLabel->setObjectName("dialogTitle");
        rows->addRow(titleLabel);
        rows->setRowWrapPolicy(QFormLayout::WrapLongRows);
        rows->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        if (body == Body::Scrollable) {
            scroll_ = new QScrollArea;
            scroll_->setObjectName("dialogScroll");
            scroll_->setFrameShape(QFrame::NoFrame);
            scroll_->setWidgetResizable(true);
            scroll_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
            scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            scroll_->setWidget(content);
            layout->addWidget(scroll_, 1);
        } else {
            layout->addWidget(content, 1);
        }

        error_ = label({});
        error_->setObjectName("dialogError");
        layout->addWidget(error_);
        error_->hide();

        buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        accept_ = buttons_->button(QDialogButtonBox::Ok);
        accept_->setText(acceptText);
        accept_->setObjectName("dialogAccept");
        auto *footer = new QWidget;
        footer->setObjectName("dialogFooter");
        footerLayout_ = new QVBoxLayout(footer);
        footerLayout_->setContentsMargins(16, 8, 16, 8);
        footerLayout_->addWidget(buttons_);
        layout->addWidget(footer);
        for (auto *button : buttons_->buttons()) {
            button->setProperty("wxFooterAction", true);
            acceptTouch(button);
        }

        auto *center = new QHBoxLayout;
        center->addStretch();
        center->addWidget(panel, 100);
        center->addStretch();
        overlay->addLayout(center);
        overlay->addStretch(2);
        if (body == Body::OwnScrollBar) {
            overlay->setStretch(0, 0);
            overlay->setStretch(1, 1);
            overlay->setStretch(2, 0);
        }

        connect(buttons_, &QDialogButtonBox::accepted, this, [this] {
            if (accepted_)
                return;
            if (editing_)
                QGuiApplication::inputMethod()->commit();
            if (!validate || validate()) {
                accepted_ = true;
                finish();
            }
        });
        connect(buttons_, &QDialogButtonBox::rejected, this, [this] { finish(); });
        connect(qApp, &QCoreApplication::aboutToQuit, &loop_, &QEventLoop::quit);
        auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
        escape->setContext(Qt::WidgetWithChildrenShortcut);
        connect(escape, &QShortcut::activated, this, [this] { finish(); });
    }

    static QLabel *label(const QString &text)
    {
        auto *result = new QLabel(text);
        result->setTextFormat(Qt::PlainText);
        result->setWordWrap(true);
        return result;
    }

    bool run(QWidget *first = nullptr)
    {
        present(first);
        loop_.exec();
        dismiss();
        setParent(nullptr);
        return accepted_;
    }

    // The form dismisses and deletes itself before invoking the completion.
    void open(std::function<void(bool)> done = {},
              QDialogButtonBox::StandardButton focus = QDialogButtonBox::Ok)
    {
        asynchronous_ = true;
        done_ = std::move(done);
        present(focus == QDialogButtonBox::Ok ? nullptr : findChild<QDialogButtonBox *>()->button(focus));
    }

    void closeForm() { finish(); }
    void submit() { accept_->click(); }
    void setAcceptEnabled(bool enabled) { accept_->setEnabled(enabled); }
    void setAcceptText(const QString &text) { accept_->setText(text); }

    void refreshForm()
    {
        rows->activate();
        if (scroll_)
            scroll_->setMaximumHeight(scroll_->widget()->sizeHint().height() + 2);
    }

    bool handleBack(QEvent::Type type)
    {
        if (type == QEvent::KeyRelease) {
            revealTimer_.stop();
            auto *input = QGuiApplication::inputMethod();
            if (input->isVisible())
                input->hide();
            else
                closeForm();
        }
        return true;
    }

    void addFooterAction(QAbstractButton *button, FooterPlacement placement = FooterPlacement::SeparateRow)
    {
        button->setProperty("wxFooterAction", true);
        acceptTouch(button);
        if (placement == FooterPlacement::Inline)
            buttons_->addButton(button, QDialogButtonBox::ActionRole);
        else
            footerLayout_->insertWidget(0, button);
    }

    void setKeyboardInset(int inset)
    {
        overlay_->setContentsMargins(10, 6, 10, 6 + inset);
        QTimer::singleShot(0, this, [this] { revealFocusedField(); });
    }

    void acceptTouch(QAbstractButton *button)
    {
        button->setAttribute(Qt::WA_AcceptTouchEvents);
        button->installEventFilter(this);
    }

    void showError(const QString &text)
    {
        error_->setText(text);
        error_->setVisible(!text.isEmpty());
    }

    QFormLayout *rows = nullptr;
    std::function<bool()> validate;

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (auto *button = qobject_cast<QAbstractButton *>(object)) {
            switch (event->type()) {
            case QEvent::TouchBegin:
            case QEvent::TouchUpdate:
            case QEvent::TouchEnd:
            case QEvent::TouchCancel: {
                const auto *touch = static_cast<QTouchEvent *>(event);
                const bool inside = event->type() != QEvent::TouchCancel && touch->points().size() == 1
                    && button->rect().contains(touch->points().first().position().toPoint());
                // The IME may move the footer between press and release.
                const bool editingAction = editing_ && (button->property("wxFooterAction").toBool());
                if (event->type() == QEvent::TouchBegin && editingAction) {
                    touchOrigin_.reset();
                    if (inside)
                        touchOrigin_ = touch->points().first().globalPosition();
                }
                const bool stationary = editingAction && touchOrigin_
                    && touch->points().size() == 1
                    && (touch->points().first().globalPosition() - *touchOrigin_).manhattanLength()
                        <= QApplication::startDragDistance();
                if (event->type() == QEvent::TouchEnd || event->type() == QEvent::TouchCancel) {
                    const bool click = event->type() == QEvent::TouchEnd
                        && ((button->isDown() && inside) || stationary);
                    if (editingAction)
                        touchOrigin_.reset();
                    button->setDown(false);
                    if (click && button->isEnabled())
                        button->click();
                } else {
                    if (editingAction && !stationary)
                        touchOrigin_.reset();
                    button->setDown(inside || stationary);
                }
                event->accept();
                return true;
            }
            default:
                return false;
            }
        }
        if (event->type() == QEvent::FocusIn || event->type() == QEvent::MouseButtonRelease)
            revealEditor(static_cast<QWidget *>(object));
        return QWidget::eventFilter(object, event);
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        QTimer::singleShot(0, this, [this] { revealFocusedField(); });
    }

private:
    void revealField(QWidget *field)
    {
        if (!scroll_)
            return;
        const auto center = field->mapTo(scroll_->widget(), field->rect().center());
        scroll_->ensureVisible(center.x(), center.y(), 0, (field->height() + 1) / 2 + 5);
    }

    void revealFocusedField()
    {
        auto *field = QApplication::focusWidget();
        if (isVisible() && field && scroll_ && scroll_->widget()->isAncestorOf(field))
            revealField(field);
    }

    void present(QWidget *first)
    {
        editing_ = qobject_cast<QLineEdit *>(first) || !findChildren<QLineEdit *>().isEmpty();
        if (editing_) {
            // Keep the editor focused through a pointer press. In particular,
            // Android must not hide the IME and resize the form before release.
            for (auto *button : findChildren<QAbstractButton *>()) {
                if (button->focusPolicy() == Qt::StrongFocus || button->focusPolicy() == Qt::ClickFocus)
                    button->setFocusPolicy(Qt::TabFocus);
            }
#ifdef Q_OS_ANDROID
            // Keep the footer in reach even while the activity is laying out
            // its resized surface during a keyboard animation.
            overlay_->setStretch(0, 0);
#endif
        }
        previousFocus_ = QApplication::focusWidget();
        previous_ = layers_.currentWidget();
        previous_->setEnabled(false);
        if (editing_)
            keyboard_.start(*this, [this](int inset) { setKeyboardInset(inset); });
        layers_.addWidget(this);
        layers_.setCurrentWidget(this);
        show();
        refreshForm();

        for (auto *field : findChildren<QLineEdit *>()) {
            field->installEventFilter(this);
            if (!qobject_cast<QAbstractSpinBox *>(field->parentWidget())
                    && !field->property("wxKeepOpenOnReturn").toBool())
                connect(field, &QLineEdit::returnPressed, accept_, &QPushButton::click);
        }
        auto *focus = first ? first : accept_;
        focus->setFocus(Qt::OtherFocusReason);
        if (first && editing_)
            revealEditor(first);
    }

    void dismiss()
    {
        revealTimer_.stop();
        keyboard_.stop();
        hide();
        if (editing_)
            QGuiApplication::inputMethod()->hide();
        previous_->setEnabled(true);
        layers_.setCurrentWidget(previous_);
        layers_.removeWidget(this);
        if (previousFocus_ && previousFocus_->isVisible() && previousFocus_->isEnabled())
            previousFocus_->setFocus(Qt::OtherFocusReason);
    }

    void finish()
    {
        if (asynchronous_) {
            auto done = std::move(done_);
            dismiss();
            setObjectName({});
            deleteLater();
            if (done)
                done(accepted_);
        } else {
            loop_.quit();
        }
    }

    void revealEditor(QWidget *editor)
    {
        pendingEditor_ = editor;
        revealTimer_.start(25);
    }

    QStackedLayout &layers_;
    QVBoxLayout *overlay_ = nullptr;
    QVBoxLayout *footerLayout_ = nullptr;
    QLabel *error_ = nullptr;
    QScrollArea *scroll_ = nullptr;
    QDialogButtonBox *buttons_ = nullptr;
    QPushButton *accept_ = nullptr;
    QEventLoop loop_;
    QTimer revealTimer_;
    KeyboardInsets keyboard_;
    QPointer<QWidget> pendingEditor_;
    std::optional<QPointF> touchOrigin_;
#ifdef Q_OS_ANDROID
    QElapsedTimer keyboardRequest_;
#endif
    QPointer<QWidget> previousFocus_;
    QWidget *previous_ = nullptr;
    std::function<void(bool)> done_;
    bool asynchronous_ = false;
    bool editing_ = false;
    bool accepted_ = false;
};

} // namespace WxWidgets
