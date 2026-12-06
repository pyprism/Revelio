// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// Color vision: the correction tuned to a viewer, and the highlight of one hue family.

#include "mainwindow.h"
#include "settings.h"

#include "colorvision.h"
#include "colorvisiondialog.h"

#include <QAction>
#include <QActionGroup>
#include <QMenu>

namespace {
ColorVision::Type savedType()
{
    return ColorVision::Type(qBound(0, Settings::colorVisionType.value(), 3));
}
} // namespace

// What to press for a command, as the user has it bound.
QString MainWindow::keyOf(const QString &id) const
{
    const QAction *command = findAction(id);
    const QString key = command ? command->shortcut().toString(QKeySequence::NativeText) : QString();
    return key.isEmpty() ? tr("its command") : key;
}

void MainWindow::createColorVisionMenu(QMenu *view)
{
    using K = QKeySequence;
    QMenu *menu = view->addMenu(tr("&Color Vision"));
    menu->setObjectName(QStringLiteral("colorVisionMenu"));
    command(menu, "tuneColorVision", tr("&Tune for My Color Vision…"), {}, [this] { tuneColorVision(); });
    m_correctColors = command(menu, "correctColors", tr("&Correct Colors"), {K(Qt::Key_D)});
    m_correctColors->setCheckable(true);
    connect(m_correctColors, &QAction::triggered, this, [this](bool on) {
        if (on && savedType() == ColorVision::Type::None) {
            m_correctColors->setChecked(false);
            tuneColorVision(); // nothing to correct for yet
            return;
        }
        Settings::colorVisionOn.set(on);
        applyColorVision();
        notify(on ? tr("Colors corrected") : tr("Original colors"), 1500);
    });
    QMenu *strength = menu->addMenu(tr("Correction &Strength"));
    auto *strengths = new QActionGroup(this);
    for (const int percent : {25, 50, 75, 100}) {
        QAction *action = strength->addAction(QStringLiteral("%1%").arg(percent));
        action->setObjectName(QStringLiteral("strength%1").arg(percent));
        action->setCheckable(true);
        action->setData(percent);
        strengths->addAction(action);
        connect(action, &QAction::triggered, this, [this, percent] {
            if (savedType() == ColorVision::Type::None) {
                syncColorVisionActions();
                tuneColorVision(); // a strength of nothing yet
                return;
            }
            Settings::colorVisionAmount.set(percent / 100.0);
            Settings::colorVisionOn.set(true);
            applyColorVision();
        });
        m_strengthActions << action;
    }
    menu->addSeparator();
    m_highlightUnderPointer = command(menu, "highlightHue", tr("&Highlight Color Under Pointer"), {K(Qt::Key_G)});
    m_highlightUnderPointer->setCheckable(true);
    connect(m_highlightUnderPointer, &QAction::triggered, this, [this](bool on) {
        if (!on) {
            setHighlight(ColorVision::Hue::None);
            return;
        }
        const ColorVision::Hue hue = m_pixelColor.isValid() ? ColorVision::hueOf(m_pixelColor)
                                                            : ColorVision::Hue::None;
        if (hue == ColorVision::Hue::None) {
            m_highlightUnderPointer->setChecked(false);
            notify(m_pixelColor.isValid() ? tr("Point at a color, not a gray")
                                          : tr("Point at the color to highlight"));
            return;
        }
        setHighlight(hue);
    });
    QMenu *only = menu->addMenu(tr("Highlight &Only"));
    auto *hues = new QActionGroup(this);
    for (int i = 0; i < ColorVision::kHueCount; ++i) {
        const auto hue = ColorVision::Hue(i);
        QString name = ColorVision::hueName(hue);
        name[0] = name.at(0).toUpper();
        QAction *action = only->addAction(name);
        action->setObjectName(QStringLiteral("highlight%1").arg(i));
        action->setCheckable(true);
        hues->addAction(action);
        connect(action, &QAction::triggered, this, [this, hue] { setHighlight(hue); });
        m_highlightActions << action;
    }
    hues->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
    only->addSeparator();
    connect(only->addAction(tr("All Colors")), &QAction::triggered, this,
            [this] { setHighlight(ColorVision::Hue::None); });
}

ColorVision::Display MainWindow::colorVisionDisplay()
{
    ColorVision::Display display = ColorVision::display(); // keeps the highlight
    const ColorVision::Type type = savedType();
    display.correction = Settings::colorVisionOn.value() && type != ColorVision::Type::None
                             ? ColorVision::correction(type, qBound(0.0, Settings::colorVisionAmount.value(), 1.0))
                             : ColorVision::Matrix();
    return display;
}

void MainWindow::applyColorVision()
{
    const quint64 before = ColorVision::displayVersion();
    ColorVision::setDisplay(colorVisionDisplay());
    const bool changed = ColorVision::displayVersion() != before;
    for (MainWindow *window : all()) {
        window->syncColorVisionActions();
        if (changed)
            window->m_pipeline.refreshDisplay();
    }
}

void MainWindow::syncColorVisionActions()
{
    if (!m_correctColors)
        return;
    const ColorVision::Display display = ColorVision::display();
    m_correctColors->setChecked(!display.correction.isIdentity());
    const int percent = qRound(Settings::colorVisionAmount.value() * 100);
    for (QAction *action : std::as_const(m_strengthActions))
        action->setChecked(!display.correction.isIdentity() && action->data().toInt() == percent);
    m_highlightUnderPointer->setChecked(display.highlight != ColorVision::Hue::None);
    for (int i = 0; i < m_highlightActions.size(); ++i)
        m_highlightActions.at(i)->setChecked(int(display.highlight) == i);
    updateViewStatus();
}

void MainWindow::setHighlight(ColorVision::Hue hue)
{
    ColorVision::Display display = ColorVision::display();
    display.highlight = hue;
    const quint64 before = ColorVision::displayVersion();
    ColorVision::setDisplay(display);
    const bool changed = ColorVision::displayVersion() != before;
    for (MainWindow *window : all()) {
        window->syncColorVisionActions();
        if (changed)
            window->m_pipeline.refreshDisplay();
    }
    if (hue != ColorVision::Hue::None)
        notify(tr("Only %1 colors; %2 again for all")
                   .arg(ColorVision::hueName(hue), keyOf(QStringLiteral("highlightHue"))), 3000);
}

void MainWindow::tuneColorVision()
{
    const QImage &shown = m_view->image();
    ColorVisionDialog dialog(shown, keyOf(QStringLiteral("correctColors")), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    Settings::colorVisionType.set(int(dialog.type()));
    Settings::colorVisionAmount.set(dialog.amount());
    Settings::colorVisionOn.set(dialog.type() != ColorVision::Type::None);
    applyColorVision();
}
