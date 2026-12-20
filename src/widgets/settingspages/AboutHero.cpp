// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/settingspages/AboutHero.hpp"

#include "widgets/dialogs/MuggyRinoUpdateDialog.hpp"

#include <QEvent>
#include <QFontInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace chatterino {
namespace {

constexpr int ICON_SIZE = 60;
constexpr int CELL_SIZE = 4;

constexpr std::array<int, 64> BAYER{
    0,  32, 8,  40, 2,  34, 10, 42, 48, 16, 56, 24, 50, 18, 58, 26,
    12, 44, 4,  36, 14, 46, 6,  38, 60, 28, 52, 20, 62, 30, 54, 22,
    3,  35, 11, 43, 1,  33, 9,  41, 51, 19, 59, 27, 49, 17, 57, 25,
    15, 47, 7,  39, 13, 45, 5,  37, 63, 31, 55, 23, 61, 29, 53, 21,
};

qreal smooth(qreal value)
{
    value = std::clamp(value, qreal(0), qreal(1));
    return value * value * (3 - 2 * value);
}

QColor interpolate(const QColor &from, const QColor &to, qreal progress)
{
    const auto blend = [progress](qreal a, qreal b) {
        return a + (b - a) * progress;
    };
    return QColor::fromRgbF(blend(from.redF(), to.redF()),
                            blend(from.greenF(), to.greenF()),
                            blend(from.blueF(), to.blueF()));
}

void paintTexture(QPainter &painter, const QRectF &bounds)
{
    const qreal width = bounds.width();
    const qreal height = bounds.height();
    const qreal origin = width * 0.57;
    const qreal rightWidth = width - origin;

    QRadialGradient glow(QPointF(width * 0.92, height * 0.54), rightWidth);
    glow.setColorAt(0, QColor(111, 118, 188, 67));
    glow.setColorAt(0.48, QColor(69, 126, 153, 25));
    glow.setColorAt(1, Qt::transparent);
    painter.fillRect(QRectF(origin, 0, rightWidth, height), glow);

    // Fluted highlights behind the ordered dither. Everything is rendered
    // into one cached pixmap, including at Retina scale.
    for (int x = qCeil(origin); x < width; x += 8)
    {
        const qreal u = (x - origin) / rightWidth;
        const auto alpha = qRound(20 * smooth(u * 1.3));
        QLinearGradient rib(x, 0, x, height);
        rib.setColorAt(0, QColor(149, 154, 218, 0));
        rib.setColorAt(0.38, QColor(149, 154, 218, alpha));
        rib.setColorAt(0.72, QColor(137, 196, 222, alpha / 2));
        rib.setColorAt(1, QColor(137, 196, 222, 0));
        painter.fillRect(QRectF(x, 0, 1, height), rib);
    }

    const QColor lilac(168, 158, 234);
    const QColor glacier(131, 213, 228);
    const QColor peach(238, 177, 152);
    painter.setRenderHint(QPainter::Antialiasing, false);
    for (int y = CELL_SIZE; y < height; y += CELL_SIZE)
    {
        const qreal v = y / height;
        auto ink = interpolate(lilac, glacier, smooth((v - 0.23) / 0.54));
        ink = interpolate(ink, peach, 0.72 * smooth((v - 0.78) / 0.22));
        for (int x = qCeil(origin); x < width; x += CELL_SIZE)
        {
            const qreal u = (x - origin) / rightWidth;
            const qreal lead = 0.83 - 0.53 * u + 0.061 * std::sin(7.6 * u);
            const qreal trailing = lead + 0.25 + 0.055 * std::cos(9.0 * u);
            const qreal leadInk = std::exp(-std::pow((v - lead) * 9.0, 2));
            const qreal trailInk =
                std::exp(-std::pow((v - trailing) * 15.0, 2));
            const qreal density =
                (0.73 * leadInk + 0.34 * trailInk) * smooth(u * 1.5);
            const int cell = ((y / CELL_SIZE) % 8) * 8 + ((x / CELL_SIZE) % 8);
            if (density * 64 > BAYER.at(cell) + 0.5)
            {
                ink.setAlphaF(0.19 + 0.24 * smooth(u));
                painter.fillRect(QRectF(x, y, 2, 2), ink);
            }
        }
    }

    // A fine contour catches the light near the rim of the two dither bands.
    QLinearGradient outline(origin, 0, width, 0);
    outline.setColorAt(0, QColor(152, 174, 223, 0));
    outline.setColorAt(0.68, QColor(175, 186, 234, 70));
    outline.setColorAt(1, QColor(150, 213, 226, 25));
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(QBrush(outline), 1));
    painter.setBrush(Qt::NoBrush);
    for (const qreal offset : {qreal(0), qreal(0.055)})
    {
        QPainterPath arc(QPointF(origin, height * (0.83 + offset)));
        arc.cubicTo(width * 0.73, height * (0.91 + offset), width * 0.83,
                    height * (0.13 + offset), width, height * (0.32 + offset));
        painter.drawPath(arc);
    }
}

QLabel *makeText(const QString &text, const QString &color, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setStyleSheet(
        QStringLiteral("color: %1; background: transparent;").arg(color));
    label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    return label;
}

}  // namespace

AboutHero::AboutHero(const QString &buildLine, QWidget *parent)
    : QWidget(parent)
    , title_(makeText(QStringLiteral("MuggyRino"), QStringLiteral("#f7f9ff"),
                      this))
    , description_(makeText(
          QStringLiteral(
              "Desktop chat for Twitch, Kick, YouTube,\u00a0and\u00a0TikTok."),
          QStringLiteral("#d4dcec"), this))
    , build_(makeText(buildLine, QStringLiteral("#a7bdd7"), this))
{
    this->setObjectName(QStringLiteral("muggyAboutHero"));
    this->setAccessibleName(QStringLiteral("About MuggyRino"));
    this->setMinimumHeight(171);
    this->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(27, 23, 27, 23);
    layout->setSpacing(19);

    const QIcon icon(QStringLiteral(":/icon.png"));
    auto *eggMessage = makeText(QStringLiteral("Nice try. You found the rainbow."),
                                QStringLiteral("#f7f9ff"), this);
    auto *preview = new QPushButton(QStringLiteral("Preview blocked update…"), this);
    preview->setObjectName(QStringLiteral("blockedUpdatePreview"));
    eggMessage->hide();
    preview->hide();
    if (!icon.isNull())
    {
        auto *mark = new QToolButton(this);
        mark->setFixedSize(ICON_SIZE, ICON_SIZE);
        mark->setIcon(icon);
        mark->setIconSize(QSize(ICON_SIZE, ICON_SIZE));
        mark->setObjectName(QStringLiteral("muggyAboutRainbow"));
        mark->setAccessibleName(QStringLiteral("MuggyRino rainbow logo"));
        mark->setCursor(Qt::PointingHandCursor);
        mark->setStyleSheet(QStringLiteral(
            "QToolButton { background: transparent; border: 0px; padding: 0px; }"));
        layout->addWidget(mark, 0, Qt::AlignTop);
        QObject::connect(mark, &QToolButton::clicked, this,
                         [mark, eggMessage, preview, clicks = 0]() mutable {
            // The rainbow C counts to five.
            if (++clicks != 5)
            {
                return;
            }
            mark->setStyleSheet(QStringLiteral(
                "QToolButton { background: #6285b8; border: 0px; padding: 0px; }"));
            QTimer::singleShot(280, mark, [mark] {
                mark->setStyleSheet(QStringLiteral(
                    "QToolButton { background: transparent; border: 0px; padding: 0px; }"));
            });
            eggMessage->show();
            preview->show();
        });
    }
    QObject::connect(preview, &QPushButton::clicked, this, [this] {
        showMuggyRinoBlockedUpdatePreview(this->window());
    });

    auto *labels = new QVBoxLayout;
    labels->setSpacing(4);
    labels->addWidget(this->title_);
    labels->addWidget(this->description_);
    labels->addSpacing(8);
    labels->addWidget(this->build_);
    labels->addWidget(eggMessage);
    labels->addWidget(preview, 0, Qt::AlignLeft);
    labels->addStretch();
    layout->addLayout(labels, 1);
    this->refreshTypography();
}

void AboutHero::setTextureEnabled(bool enabled)
{
    if (this->textured_ == enabled)
    {
        return;
    }
    this->textured_ = enabled;
    this->backdrop_ = QPixmap{};
    this->update();
}

void AboutHero::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange ||
        event->type() == QEvent::StyleChange)
    {
        this->refreshTypography();
    }
}

void AboutHero::refreshTypography()
{
    const QFont base = this->font();
    const qreal points = std::max<qreal>(9, QFontInfo(base).pointSizeF());
    QFont title = base;
    title.setPointSizeF(std::clamp(points * 2.16, qreal(24), qreal(37)));
    title.setWeight(QFont::Bold);
    this->title_->setFont(title);
    this->description_->setFont(base);
    QFont build = base;
    build.setPointSizeF(std::max<qreal>(9, points * 0.87));
    this->build_->setFont(build);
}

void AboutHero::paintEvent(QPaintEvent * /*event*/)
{
    if (this->size().isEmpty())
    {
        return;
    }
    const qreal dpr = this->devicePixelRatioF();
    if (this->backdrop_.isNull() || this->cachedSize_ != this->size() ||
        this->backdrop_.devicePixelRatio() != dpr)
    {
        this->rebuildBackdrop(dpr);
    }
    QPainter painter(this);
    painter.drawPixmap(0, 0, this->backdrop_);
}

void AboutHero::rebuildBackdrop(qreal dpr)
{
    this->cachedSize_ = this->size();
    this->backdrop_ =
        QPixmap(qCeil(this->width() * dpr), qCeil(this->height() * dpr));
    this->backdrop_.setDevicePixelRatio(dpr);
    this->backdrop_.fill(Qt::transparent);

    QPainter painter(&this->backdrop_);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF bounds(QPointF(0, 0), QSizeF(this->size()));
    QPainterPath card;
    card.addRoundedRect(bounds.adjusted(0.5, 0.5, -0.5, -0.5), 11, 11);

    QLinearGradient background(bounds.topLeft(), bounds.topRight());
    background.setColorAt(0, QColor(15, 23, 37));
    background.setColorAt(0.54, QColor(19, 29, 47));
    background.setColorAt(1, QColor(32, 40, 65));
    painter.fillPath(card, background);
    if (this->textured_)
    {
        painter.save();
        painter.setClipPath(card);
        paintTexture(painter, bounds);
        painter.restore();
    }
    painter.setPen(QColor(112, 135, 178, 115));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(card);
}

}  // namespace chatterino
