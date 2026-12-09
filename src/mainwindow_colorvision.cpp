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
// A check of what a viewer with a deficiency sees; for this run only, never saved.
ColorVision::Type g_simulated = ColorVision::Type::None;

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
    // The amount the tuning arrived at, when it is none of those above.
    m_strengthCustom = strength->addAction(QString());
    m_strengthCustom->setObjectName(QStringLiteral("strengthTuned"));
    m_strengthCustom->setCheckable(true);
    m_strengthCustom->setVisible(false);
    strengths->addAction(m_strengthCustom);
    menu->addSeparator();
    m_patternsAction = command(menu, "colorPatterns", tr("Show &Patterns for Colors"), {});
    m_patternsAction->setCheckable(true);
    m_patternsAction->setToolTip(tr("Each family of colors gets a texture of its own, so that it can be told "
                                    "apart without its color."));
    connect(m_patternsAction, &QAction::triggered, this, [this](bool on) {
        Settings::colorVisionPatterns.set(on);
        applyColorVision();
        notify(on ? tr("Patterns for colors") : tr("No patterns"), 1500);
    });
    QMenu *simulate = menu->addMenu(tr("S&imulate Color Blindness"));
    simulate->setToolTip(tr("Shows the picture as a viewer with the deficiency sees it. With correction on, the "
                            "corrected picture is shown that way. Not saved."));
    auto *simulations = new QActionGroup(this);
    const std::pair<ColorVision::Type, QString> kinds[] = {{ColorVision::Type::None, tr("Off")},
                                                          {ColorVision::Type::Protan, tr("Red-weak (protan)")},
                                                          {ColorVision::Type::Deutan, tr("Green-weak (deutan)")},
                                                          {ColorVision::Type::Tritan, tr("Blue-weak (tritan)")}};
    for (const auto &[kind, text] : kinds) {
        QAction *action = simulate->addAction(text);
        action->setObjectName(QStringLiteral("simulate%1").arg(int(kind)));
        action->setCheckable(true);
        simulations->addAction(action);
        connect(action, &QAction::triggered, this, [this, kind] {
            g_simulated = kind;
            applyColorVision();
            if (kind != ColorVision::Type::None)
                notify(tr("Simulating color blindness; not what the file looks like"), 3000);
        });
        m_simulateActions << action;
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
    display.patterns = Settings::colorVisionPatterns.value();
    display.seenAs = g_simulated != ColorVision::Type::None ? ColorVision::simulation(g_simulated, 1.0)
                                                            : ColorVision::Matrix();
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
        if (changed) {
            window->m_pipeline.refreshDisplay();
            window->m_thumbTimer.start(); // pictures in the File List, if they follow the correction
        }
    }
}

void MainWindow::syncColorVisionActions()
{
    if (!m_correctColors)
        return;
    const ColorVision::Display display = ColorVision::display();
    m_correctColors->setChecked(!display.correction.isIdentity());
    const int percent = qRound(Settings::colorVisionAmount.value() * 100);
    bool listed = false;
    for (QAction *action : std::as_const(m_strengthActions)) {
        const bool same = !display.correction.isIdentity() && action->data().toInt() == percent;
        action->setChecked(same);
        listed |= action->data().toInt() == percent;
    }
    if (m_strengthCustom) {
        m_strengthCustom->setVisible(!listed && !display.correction.isIdentity());
        m_strengthCustom->setText(tr("%1% (tuned)").arg(percent));
        m_strengthCustom->setChecked(!listed && !display.correction.isIdentity());
    }
    m_patternsAction->setChecked(display.patterns);
    for (int i = 0; i < m_simulateActions.size(); ++i)
        m_simulateActions.at(i)->setChecked(int(g_simulated) == i);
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
