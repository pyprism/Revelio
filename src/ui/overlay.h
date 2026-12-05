// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#pragma once

#include <QPointer>
#include <QTimer>
#include <QWidget>

class QGraphicsOpacityEffect;
class QLabel;
class QPropertyAnimation;

// A floating panel over the image: rounded, translucent, in the colors of the theme. It
// fades in and out, and keeps its place when the image area is resized.
class Overlay : public QWidget
{
    Q_OBJECT
public:
    explicit Overlay(QWidget *area);

    void reveal();
    void conceal();
    bool isRevealed() const { return m_revealed; }

    // For overlays that take the keyboard: where the focus was, to give it back.
    void takeFocusFrom(QWidget *widget) { m_previousFocus = widget; }
    void giveFocusBack();

    // Fades are skipped in power-saving mode.
    static void setAnimated(bool animated);
    static bool isAnimated();

    // The overlay colors for the area's palette.
    static bool isDark(const QWidget *widget);
    static QColor foreground(const QWidget *widget);
    static QColor background(const QWidget *widget);

protected:
    virtual void place() = 0; // position within the area
    virtual void themeChanged() {}
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void changeEvent(QEvent *event) override;
    QWidget *area() const { return parentWidget(); }

private:
    QGraphicsOpacityEffect *m_opacity;
    QPropertyAnimation *m_fade;
    bool m_revealed = false;
    QPointer<QWidget> m_previousFocus;
};

// A short message on the image: "Copied", "Zoom 200%", an error. Shown wherever the image
// is, full screen included.
class Toast : public Overlay
{
    Q_OBJECT
public:
    enum class Kind { Info, Error };
    explicit Toast(QWidget *area);
    void showMessage(const QString &text, Kind kind = Kind::Info, int milliseconds = 0);
    QString text() const;

protected:
    void place() override;
    void themeChanged() override;

private:
    QLabel *m_label;
    QTimer m_timer;
    Kind m_kind = Kind::Info;
};
