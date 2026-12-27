#pragma once

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>
#include <QtMath>
#include <functional>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#endif

namespace WxWidgets {

// Uses the fixed-window IME inset handling from Wx File Explorer 0.1.33.
class KeyboardInsets
{
public:
    ~KeyboardInsets() { stop(); }

    void start(QWidget &window, std::function<void(int)> apply)
    {
#ifdef Q_OS_ANDROID
        auto activity = QNativeInterface::QAndroidApplication::context();
        if (!activity.callMethod<jboolean>("wxSetStableKeyboardLayout", static_cast<jboolean>(JNI_TRUE)))
            return;

        observed_ = 0;
        applied_ = 0;
        changed_.start();

        connection_ = QObject::connect(&timer_, &QTimer::timeout, &window,
            [this, activity, &window, apply] {
                const int pixels = activity.callMethod<jint>("wxKeyboardInset");
                const int inset = qCeil(pixels / window.devicePixelRatioF());
                if (inset != observed_) {
                    observed_ = inset;
                    changed_.restart();
                }
                // Keep the footer still during short IME restarts between fields.
                if (inset != applied_ && (inset > applied_ || changed_.elapsed() >= 300)) {
                    applied_ = inset;
                    apply(inset);
                }
            });
        timer_.start(40);
#else
        Q_UNUSED(window);
        Q_UNUSED(apply);
#endif
    }

    void stop()
    {
#ifdef Q_OS_ANDROID
        if (!timer_.isActive())
            return;
        timer_.stop();
        QObject::disconnect(connection_);
        QNativeInterface::QAndroidApplication::context().callMethod<jboolean>(
            "wxSetStableKeyboardLayout", static_cast<jboolean>(JNI_FALSE));
#endif
    }

private:
#ifdef Q_OS_ANDROID
    QTimer timer_;
    QElapsedTimer changed_;
    QMetaObject::Connection connection_;
    int observed_ = 0;
    int applied_ = 0;
#endif
};
} // namespace WxWidgets
