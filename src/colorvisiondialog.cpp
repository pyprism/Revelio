// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

#include "colorvisiondialog.h"

#include <QDialogButtonBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

using namespace ColorVision;

namespace {

constexpr int kPlate = 112; // logical pixels

QString typeName(Type type)
{
    switch (type) {
    case Type::Protan: return QObject::tr("red-weak (protan)");
    case Type::Deutan: return QObject::tr("green-weak (deutan)");
    case Type::Tritan: return QObject::tr("blue-weak (tritan)");
    case Type::None: break;
    }
    return QObject::tr("none");
}

// Plates side by side, each shown through `correction`.
QPixmap panel(const QList<std::pair<Type, double>> &plates, const Matrix &correction, quint32 seed,
              qreal dpr)
{
    const int side = int(kPlate * dpr);
    QImage row(side * int(plates.size()) + int(8 * dpr) * int(plates.size() - 1), side,
               QImage::Format_ARGB32_Premultiplied);
    row.fill(Qt::transparent);
    QPainter painter(&row);
    for (int i = 0; i < plates.size(); ++i) {
        const auto &[axis, contrast] = plates.at(i);
        const int shape = int((seed + quint32(i) * 7) % kPlateShapes);
        const QImage plain = plate(axis, contrast, shape, QSize(side, side), seed * 31 + quint32(i));
        const QImage shown = forDisplay(plain, ColorVision::Display{correction, Hue::None});
        painter.drawImage(i * (side + int(8 * dpr)), 0, shown.isNull() ? plain : shown);
    }
    painter.end();
    QPixmap pixmap = QPixmap::fromImage(row);
    pixmap.setDevicePixelRatio(dpr);
    return pixmap;
}

QToolButton *tile(const QString &name, const QString &label, const QPixmap &picture)
{
    auto *button = new QToolButton;
    button->setObjectName(name);
    button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    button->setIcon(QIcon(picture));
    button->setIconSize(picture.deviceIndependentSize().toSize());
    button->setText(label);
    button->setToolTip(QObject::tr("Panel %1").arg(label));
    // A frame of its own, so that it is clear which plates belong together.
    button->setAutoRaise(false);
    return button;
}

QLabel *wrapped(const QString &text)
{
    auto *label = new QLabel(text);
    label->setWordWrap(true);
    return label;
}

} // namespace

ColorVisionDialog::ColorVisionDialog(const QImage &sample, const QString &toggleKey, QWidget *parent)
    : QDialog(parent)
    , m_toggleKey(toggleKey)
{
    // Sharp on any screen: the preview is made in device pixels.
    const qreal dpr = devicePixelRatioF();
    if (!sample.isNull()) {
        m_sample = sample.scaled(QSize(280, 200) * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        m_sample.setDevicePixelRatio(dpr);
    }
    setWindowTitle(tr("Tune for My Color Vision"));
    m_pages = new QStackedWidget;
    m_pages->addWidget(introPage());
    m_pages->addWidget(typePage());
    m_pages->addWidget(strengthPage());
    m_pages->addWidget(resultPage());
    m_pages->addWidget(directPage()); // last, so that the others keep their places
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_pages);
}

QWidget *ColorVisionDialog::introPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(wrapped(tr("<h3>Colors that work for your eyes</h3>"
                                 "<p>You will see panels of colored dots with shapes hidden in them. "
                                 "Choose the ones where the shapes are clearest; Revelio then adjusts "
                                 "the colors of every image to match. It takes about a minute.</p>"
                                 "<p>Sit as you usually do, at your usual brightness. This tunes Revelio "
                                 "to your eyes on this screen; it is not a medical test.</p>"
                                 "<p>The colors you see depend on the screen. Before you start, turn off "
                                 "anything that tints it (a night light, a blue-light filter, automatic "
                                 "color or True Tone), and use your normal brightness.</p>")));
    layout->addStretch();
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    QPushButton *start = buttons->addButton(tr("Start"), QDialogButtonBox::AcceptRole);
    start->setObjectName(QStringLiteral("start"));
    start->setDefault(true);
    connect(start, &QPushButton::clicked, this, [this] { m_pages->setCurrentIndex(1); });
    // For someone who knows the result of a test they had.
    QPushButton *direct = buttons->addButton(tr("I Know My Type…"), QDialogButtonBox::ActionRole);
    direct->setObjectName(QStringLiteral("direct"));
    connect(direct, &QPushButton::clicked, this, [this] { m_pages->setCurrentIndex(4); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    return page;
}

QWidget *ColorVisionDialog::typePage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(wrapped(tr("<p>Which panel shows its shapes most clearly?</p>")));
    const qreal dpr = devicePixelRatioF();
    // Each panel holds the same three plates, one for each kind of color confusion, shown
    // through a different correction; the one that suits these eyes shows them best.
    const QList<std::pair<Type, double>> plates{{Type::Protan, 0.7}, {Type::Deutan, 0.7}, {Type::Tritan, 0.7}};
    auto *grid = new QGridLayout;
    const Type order[] = {Type::None, Type::Protan, Type::Deutan, Type::Tritan};
    for (int i = 0; i < 4; ++i) {
        const Type type = order[i];
        QToolButton *button = tile(QStringLiteral("type%1").arg(i), QString(QChar('A' + i)),
                                   panel(plates, correction(type, 0.8), 3, dpr));
        connect(button, &QToolButton::clicked, this, [this, type] { chooseType(type); });
        grid->addWidget(button, i / 2, i % 2);
    }
    layout->addLayout(grid);
    auto *same = new QPushButton(tr("They All Look the Same"));
    same->setObjectName(QStringLiteral("allSame"));
    connect(same, &QPushButton::clicked, this, [this] { chooseType(Type::None); });
    auto *row = new QHBoxLayout;
    row->addWidget(same);
    row->addStretch();
    layout->addLayout(row);
    return page;
}

QWidget *ColorVisionDialog::directPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(wrapped(tr("<h3>Choose your type</h3><p>If a test or an eye doctor told you which "
                                 "kind of color vision you have, choose it here. You set the strength "
                                 "on the next page.</p>")));
    const Type kinds[] = {Type::Protan, Type::Deutan, Type::Tritan, Type::None};
    for (const Type kind : kinds) {
        auto *button = new QPushButton(kind == Type::None ? tr("No correction") : typeName(kind));
        button->setObjectName(QStringLiteral("direct%1").arg(int(kind)));
        connect(button, &QPushButton::clicked, this, [this, kind] {
            m_type = kind;
            m_amount = kind == Type::None ? 0.0 : 0.75;
            showResult();
        });
        layout->addWidget(button);
    }
    layout->addStretch();
    auto *back = new QPushButton(tr("Back"));
    connect(back, &QPushButton::clicked, this, [this] { m_pages->setCurrentIndex(0); });
    auto *row = new QHBoxLayout;
    row->addWidget(back);
    row->addStretch();
    layout->addLayout(row);
    return page;
}

QWidget *ColorVisionDialog::strengthPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->addWidget(wrapped(tr("<p>Which is the <b>weakest</b> panel in which you can still see all "
                                 "three shapes? A weaker correction keeps colors more natural.</p>")));
    auto *grid = new QGridLayout;
    for (int i = 0; i < 4; ++i) {
        QToolButton *button = tile(QStringLiteral("strength%1").arg(i), QString(QChar('A' + i)), QPixmap());
        const double amount = 0.25 * (i + 1);
        connect(button, &QToolButton::clicked, this, [this, amount] { chooseAmount(amount); });
        grid->addWidget(button, i / 2, i % 2);
        m_strengthTiles << button;
    }
    layout->addLayout(grid);
    auto *row = new QHBoxLayout;
    auto *back = new QPushButton(tr("Back"));
    connect(back, &QPushButton::clicked, this, [this] { m_pages->setCurrentIndex(1); });
    row->addWidget(back);
    row->addStretch();
    layout->addLayout(row);
    return page;
}

QWidget *ColorVisionDialog::resultPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    m_summary = wrapped(QString());
    m_summary->setObjectName(QStringLiteral("summary"));
    layout->addWidget(m_summary);
    m_previews = new QWidget;
    auto *previews = new QGridLayout(m_previews);
    previews->setContentsMargins(0, 0, 0, 0);
    m_before = new QLabel;
    m_after = new QLabel;
    for (QLabel *label : {m_before, m_after}) {
        label->setAlignment(Qt::AlignCenter);
        previews->addWidget(label, 0, label == m_before ? 0 : 1);
    }
    for (const auto &[column, text] : {std::pair{0, tr("As it is")}, std::pair{1, tr("Corrected")}}) {
        auto *caption = new QLabel(text);
        caption->setAlignment(Qt::AlignCenter);
        previews->addWidget(caption, 1, column);
    }
    layout->addWidget(m_previews);
    m_strengthRow = new QWidget;
    auto *strength = new QHBoxLayout(m_strengthRow);
    strength->setContentsMargins(0, 0, 0, 0);
    auto *strengthLabel = new QLabel(tr("Strength:"));
    m_slider = new QSlider(Qt::Horizontal);
    m_slider->setObjectName(QStringLiteral("strength"));
    m_slider->setRange(10, 100);
    m_slider->setSingleStep(5);
    m_slider->setPageStep(10);
    strengthLabel->setBuddy(m_slider);
    connect(m_slider, &QSlider::valueChanged, this, [this](int value) {
        m_amount = value / 100.0;
        updatePreview();
    });
    strength->addWidget(strengthLabel);
    strength->addWidget(m_slider);
    layout->addWidget(m_strengthRow);
    layout->addStretch();
    auto *buttons = new QDialogButtonBox;
    QPushButton *back = buttons->addButton(tr("Start Again"), QDialogButtonBox::ResetRole);
    connect(back, &QPushButton::clicked, this, [this] { m_pages->setCurrentIndex(1); });
    QPushButton *save = buttons->addButton(tr("Save"), QDialogButtonBox::AcceptRole);
    save->setObjectName(QStringLiteral("save"));
    save->setDefault(true);
    connect(save, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addButton(QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    return page;
}

void ColorVisionDialog::chooseType(Type type)
{
    m_type = type;
    if (type == Type::None) {
        m_amount = 0.0;
        showResult();
        return;
    }
    // Shapes ever fainter along this person's axis: the right strength shows them all.
    const qreal dpr = devicePixelRatioF();
    const QList<std::pair<Type, double>> plates{{type, 0.6}, {type, 0.45}, {type, 0.3}};
    for (int i = 0; i < m_strengthTiles.size(); ++i) {
        const QPixmap picture = panel(plates, correction(type, 0.25 * (i + 1)), 11, dpr);
        m_strengthTiles.at(i)->setIcon(QIcon(picture));
        m_strengthTiles.at(i)->setIconSize(picture.deviceIndependentSize().toSize());
    }
    m_pages->setCurrentIndex(2);
}

void ColorVisionDialog::chooseAmount(double amount)
{
    m_amount = amount;
    showResult();
}

void ColorVisionDialog::showResult()
{
    const bool none = m_type == Type::None;
    m_strengthRow->setVisible(!none);
    m_summary->setText(none ? tr("<h3>No correction needed</h3><p>You saw the shapes in every panel. "
                                 "Colors are shown as they are. You can tune again at any time from "
                                 "View &gt; Color Vision.</p>")
                            : tr("<h3>Your correction: %1</h3><p>Colors are adjusted so that the ones "
                                 "you might confuse look different. Press %2 to turn it off or on; "
                                 "the color names in the info line always describe the original "
                                 "colors.</p>")
                                  .arg(typeName(m_type), m_toggleKey.toHtmlEscaped()));
    {
        const QSignalBlocker blocker(m_slider);
        m_slider->setValue(qRound(m_amount * 100));
    }
    updatePreview();
    m_pages->setCurrentIndex(3);
}

void ColorVisionDialog::updatePreview()
{
    const bool show = m_type != Type::None && !m_sample.isNull();
    m_previews->setVisible(show);
    if (!show)
        return;
    m_before->setPixmap(QPixmap::fromImage(m_sample));
    const QImage corrected = forDisplay(m_sample, ColorVision::Display{correction(m_type, m_amount), Hue::None});
    m_after->setPixmap(QPixmap::fromImage(corrected.isNull() ? m_sample : corrected));
}
