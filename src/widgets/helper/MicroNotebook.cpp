#include "widgets/helper/MicroNotebook.hpp"

#include "singletons/Theme.hpp"
#include "widgets/buttons/LabelButton.hpp"

#ifdef Q_OS_MACOS
#    include "util/MacOsHelpers.h"
#endif

#include <QFrame>
#include <QStyle>
#include <QVariantAnimation>

#include <algorithm>

namespace {

using namespace chatterino;

QWidget *makeLine(bool horizontal)
{
    auto *line = new QFrame;
    line->setFrameShape(horizontal ? QFrame::HLine : QFrame::VLine);
    line->setFrameShadow(QFrame::Sunken);
    line->setLineWidth(1);
    return line;
}

QWidget *makeHLine()
{
    return makeLine(true);
}
QWidget *makeVLine()
{
    return makeLine(false);
}

class MicroNotebookButton : public LabelButton
{
public:
    MicroNotebookButton(const QString &text)
        : LabelButton(text, nullptr, {6, 3})
    {
    }

    void setSelected(bool selected, bool animate = false)
    {
        if (this->selected == selected)
        {
            return;
        }
        this->selected = selected;
        if (this->selectionAnimation_)
        {
            this->selectionAnimation_->stop();
        }
        this->selectionProgress_ = 1.0;
        if (selected && animate && this->isVisible())
        {
            this->playSelectionAnimation();
        }
        this->invalidateContent();
    }

protected:
    void paintContent(QPainter &painter) override
    {
        painter.setPen({});
        if (this->selected)
        {
            painter.setBrush(getTheme()->tabs.selected.backgrounds.regular);
        }
        else
        {
            painter.setBrush(getTheme()->tabs.regular.backgrounds.regular);
        }
        painter.drawRect(this->rect());

        if (this->selected)
        {
            painter.setPen({getTheme()->tabs.selected.line.regular, 1});
            const qreal center = this->rect().center().x();
            const qreal inset = (1.0 - this->selectionProgress_) * center;
            painter.drawLine(QPointF(inset, 1),
                             QPointF(this->rect().right() - inset, 1));
        }
    }

    void hideEvent(QHideEvent *event) override
    {
        if (this->selectionAnimation_)
        {
            this->selectionAnimation_->stop();
            this->selectionProgress_ = 1.0;
            this->invalidateContent();
        }
        LabelButton::hideEvent(event);
    }

private:
    void playSelectionAnimation()
    {
        const auto duration = this->style()->styleHint(
            QStyle::SH_Widget_Animation_Duration, nullptr, this);
        if (duration <= 0)
        {
            return;
        }
#ifdef Q_OS_MACOS
        if (macOSPrefersReducedMotion())
        {
            return;
        }
#endif
        if (!this->selectionAnimation_)
        {
            this->selectionAnimation_ = new QVariantAnimation(this);
            this->selectionAnimation_->setStartValue(0.28);
            this->selectionAnimation_->setEndValue(1.0);
            this->selectionAnimation_->setEasingCurve(QEasingCurve::OutCubic);
            QObject::connect(this->selectionAnimation_,
                             &QVariantAnimation::valueChanged, this,
                             [this](const QVariant &value) {
                                 this->selectionProgress_ = value.toReal();
                                 this->invalidateContent();
                             });
        }
        this->selectionProgress_ = this->selectionAnimation_->startValue().toReal();
        this->selectionAnimation_->setDuration(std::min(duration, 120));
        this->selectionAnimation_->start();
    }

    bool selected = false;
    qreal selectionProgress_ = 1.0;
    QVariantAnimation *selectionAnimation_ = nullptr;
};
}

namespace chatterino {

MicroNotebook::MicroNotebook(QWidget *parent)
    : QWidget(parent)
    , topWidget(new QWidget)
    , horizontalSeparator(makeHLine())
{
    auto *rootLayout = new QVBoxLayout(this);
    rootLayout->setSpacing(0);

    this->topWidget->setLayout(&this->topBar);
    rootLayout->addWidget(this->topWidget);
    rootLayout->addWidget(this->horizontalSeparator);

    auto *pageWidget = new QWidget;
    pageWidget->setLayout(&this->layout);
    rootLayout->addWidget(pageWidget, 1);

    rootLayout->setContentsMargins({});
    this->layout.setContentsMargins({});
    this->topBar.setContentsMargins({10, 10, 10, 0});
}

int MicroNotebook::addPage(QWidget *page, QString name)
{
    int index = this->layout.addWidget(page);
    if (!this->items.empty())
    {
        this->topBar.addSpacing(1);
        this->topBar.addWidget(makeVLine());
        this->topBar.addSpacing(1);
    }
    auto *pageButton = new MicroNotebookButton(name);
    pageButton->enableKeyboardNavigation(name);
    this->topBar.addWidget(pageButton);
    QObject::connect(pageButton, &MicroNotebookButton::leftClicked, this,
                     [this, index] {
                         this->layout.setCurrentIndex(index);
                     });
    QObject::connect(&this->layout, &QStackedLayout::currentChanged, pageButton,
                     [this, pageButton, index](int currentIndex) {
                         pageButton->setSelected(index == currentIndex,
                                                 this->selectionAnimationEnabled_);
                     });
    pageButton->setSelected(this->layout.currentIndex() == index);

    this->items.emplace_back(Item{.name = std::move(name), .index = index});
    return index;
}

void MicroNotebook::select(QWidget *page)
{
    this->layout.setCurrentWidget(page);
}

bool MicroNotebook::isSelected(QWidget *page) const
{
    return this->layout.currentWidget() == page;
}

void MicroNotebook::setShowHeader(bool showHeader)
{
    this->topWidget->setVisible(showHeader);
    this->horizontalSeparator->setVisible(showHeader);
}

void MicroNotebook::setSelectionAnimationEnabled(bool enabled)
{
    this->selectionAnimationEnabled_ = enabled;
}

}
