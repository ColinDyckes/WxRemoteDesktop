#pragma once

#include <QApplication>
#include <QFont>
#include <QPalette>
#include <QStyle>

namespace WxWidgets {

inline void configureAndroidInput()
{
#ifdef Q_OS_ANDROID
    qputenv("QT_ANDROID_SURFACE_CONTAINER_TYPE", "1");
    qputenv("QT_NO_FAST_SCROLL", "1");
#endif
    QApplication::setAttribute(Qt::AA_SynthesizeMouseForUnhandledTouchEvents);
    QApplication::setAttribute(Qt::AA_SynthesizeMouseForUnhandledTabletEvents);
}

inline void applyVividBlue(QApplication &app)
{
    app.setStyle("Fusion");
    QFont font = app.font();
    font.setPixelSize(14);
    app.setFont(font);

    QPalette palette = app.style()->standardPalette();
    palette.setColor(QPalette::Window, QColor("#e1eefb"));
    palette.setColor(QPalette::WindowText, QColor("#152941"));
    palette.setColor(QPalette::Base, Qt::white);
    palette.setColor(QPalette::AlternateBase, QColor("#f0f5fc"));
    palette.setColor(QPalette::Text, palette.color(QPalette::WindowText));
    palette.setColor(QPalette::Button, QColor("#f6faff"));
    palette.setColor(QPalette::ButtonText, palette.color(QPalette::Text));
    palette.setColor(QPalette::Highlight, QColor("#a5d1fc"));
    palette.setColor(QPalette::HighlightedText, QColor("#102f56"));
    palette.setColor(QPalette::PlaceholderText, QColor("#526d8a"));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor("#7a8ea5"));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor("#7a8ea5"));
    app.setPalette(palette);

    app.setStyleSheet(QStringLiteral(R"(
        QWidget#body { background: palette(window); }
        QWidget#commandBar { background: #0866a8; }
        QLabel#commandTitle { color: #eff7ff; font-size: 17px; font-weight: 700; }
        QWidget#dialogShade { background: rgba(6, 19, 37, 130); }
        QFrame#dialogPanel { background: palette(base); border: 1px solid #98b7d2; border-radius: 8px; }
        QLabel#dialogCaption { background: #0866a8; color: #eff7ff; padding: 9px 18px; font-weight: 600;
                               border-top-left-radius: 7px; border-top-right-radius: 7px; }
        QLabel#dialogTitle { font-size: 21px; font-weight: bold; padding-bottom: 3px; }
        QLabel#dialogHint { color: #496482; }
        QLabel#dialogError { color: #a12834; padding: 4px 18px; }
        QWidget#dialogFooter { background: #f1f6fd; border-top: 1px solid #98b7d2;
                               border-bottom-left-radius: 7px; border-bottom-right-radius: 7px; }
        QScrollArea#dialogScroll, QWidget#dialogContent { background: palette(base); }
        QScrollArea#dialogScroll QScrollBar:vertical { width: 18px; }
        QTreeWidget#wxTree, QTreeWidget#wxDetails, QTreeWidget#filePickerList {
            background: palette(base); border: 1px solid #98b7d2; border-radius: 4px;
        }
        QTreeWidget#wxTree::item, QTreeWidget#wxDetails::item { min-height: 36px; }
        QTreeWidget#filePickerList QScrollBar:vertical { width: 22px; }
        QTreeWidget#filePickerList QScrollBar::handle:vertical {
            background: #8baccc; border-radius: 4px; min-height: 28px;
        }
        QHeaderView::section { background: #d0e5f9; color: palette(text); padding: 6px; }
        QLineEdit, QSpinBox {
            background: palette(base); color: palette(text); border: 2px solid #98b7d2;
            border-radius: 4px; min-height: 38px; padding: 0 7px;
        }
        QSpinBox QLineEdit { border: 0; min-height: 26px; padding: 0; }
        QLineEdit:focus, QSpinBox:focus { border-color: #1b66ad; }
        QPushButton {
            background: palette(button); color: palette(button-text); border: 2px solid #98b7d2;
            border-radius: 5px; min-height: 38px; min-width: 64px; padding: 0 8px;
        }
        QPushButton:hover, QPushButton:pressed { background: #c8e3fb; }
        QPushButton:focus { border-color: #1b66ad; }
        QPushButton#dialogAccept:enabled { color: white; background: #0066ad; }
        QPushButton#dialogAccept:enabled:hover, QPushButton#dialogAccept:enabled:pressed { background: #194d87; }
    )"));
}
} // namespace WxWidgets
