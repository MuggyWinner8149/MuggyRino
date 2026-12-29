// SPDX-FileCopyrightText: 2020 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/settingspages/GeneralPageView.hpp"

#include "Application.hpp"
#include "common/QLogging.hpp"
#include "util/LayoutHelper.hpp"
#include "util/RapidJsonSerializeQString.hpp"
#include "widgets/helper/Line.hpp"
#include "widgets/helper/SettingsTheme.hpp"
#include "widgets/settingspages/SettingWidget.hpp"

#include <QEvent>
#include <QMenu>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>

#include <algorithm>

namespace {

constexpr int MAX_TOOLTIP_LINE_LENGTH = 50;
const auto MAX_TOOLTIP_LINE_LENGTH_PATTERN =
    QStringLiteral(R"(.{%1}\S*\K(\s+))").arg(MAX_TOOLTIP_LINE_LENGTH);
const QRegularExpression MAX_TOOLTIP_LINE_LENGTH_REGEX(
    MAX_TOOLTIP_LINE_LENGTH_PATTERN);
}

namespace chatterino {

GeneralPageView::GeneralPageView(QWidget *parent)
    : QWidget(parent)
    , contentScrollArea_(new QScrollArea)
    , contentLayout_(new QVBoxLayout)
{
    auto *contentWidget = new QWidget;
    contentWidget->setLayout(this->contentLayout_);
    this->contentScrollArea_->setWidget(contentWidget);
    this->contentScrollArea_->setObjectName("generalSettingsScrollContent");
    this->contentScrollArea_->setWidgetResizable(true);
}

GeneralPageView *GeneralPageView::withoutNavigation(QWidget *parent)
{
    auto *view = new GeneralPageView(parent);

    view->setLayout(makeLayout<QHBoxLayout>({
        view->contentScrollArea_,
    }));

    return view;
}

GeneralPageView *GeneralPageView::withNavigation(QWidget *parent)
{
    auto *view = new GeneralPageView(parent);

    auto *navigation =
        wrapLayout(view->navigationLayout_ = makeLayout<QVBoxLayout>({}));
    view->navigationPanel_ = navigation;
    navigation->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Minimum);
    view->navigationLayout_->setAlignment(Qt::AlignTop);
    view->navigationLayout_->setContentsMargins(16, 0, 0, 0);
    view->navigationLayout_->addSpacing(6);

    auto *compactNavigation = new QPushButton("Jump to section");
    view->compactNavigation_ = compactNavigation;
    compactNavigation->setObjectName("compactSettingsNavigation");
    compactNavigation->setFocusPolicy(Qt::StrongFocus);
    compactNavigation->setMenu(new QMenu(compactNavigation));
    compactNavigation->hide();
    auto *content = makeLayout<QVBoxLayout>({
        compactNavigation,
        view->contentScrollArea_,
    });
    content->setAlignment(compactNavigation, Qt::AlignLeft);
    auto *row = new QHBoxLayout(view);
    row->setContentsMargins(0, 0, 0, 0);
    row->addLayout(content, 1);
    row->addWidget(navigation);

    QObject::connect(view->contentScrollArea_->verticalScrollBar(),
                     &QScrollBar::valueChanged, view, [view] {
                         view->updateNavigationHighlighting();
                     });

    return view;
}

void GeneralPageView::addWidget(QWidget *widget, const QStringList &keywords)
{
    this->contentLayout_->addWidget(widget);
    if (!this->groups_.empty())
    {
        this->groups_.back().widgets.push_back({
            .element = widget,
            .keywords = keywords,
        });
    }
}

void GeneralPageView::scrollToTop()
{
    auto *scrollBar = this->contentScrollArea_->verticalScrollBar();
    scrollBar->setValue(scrollBar->minimum());
}

void GeneralPageView::scrollToWidget(QWidget *widget, bool alignTop)
{
    if (widget == nullptr)
    {
        return;
    }
    this->expandAdvancedGroupFor(widget);
    if (alignTop)
    {
        const auto top = widget->mapTo(this->contentScrollArea_->widget(), QPoint{}).y();
        this->contentScrollArea_->verticalScrollBar()->setValue(top - 12);
        return;
    }
    this->contentScrollArea_->ensureWidgetVisible(widget, 12, 12);
}

void GeneralPageView::expandAdvancedGroupFor(QWidget *widget)
{
    for (const auto &[container, toggle, body] : this->advancedGroups_)
    {
        if (body->isAncestorOf(widget) && !toggle->isChecked())
        {
            toggle->setChecked(true);
            container->layout()->activate();
            this->contentLayout_->activate();
            return;
        }
    }
}

void GeneralPageView::registerWidget(QWidget *widget,
                                     const QStringList &keywords,
                                     QWidget *parentElement)
{
    if (!this->groups_.empty())
    {
        this->groups_.back().widgets.push_back({
            .element = widget,
            .keywords = keywords,
            .parentElement = parentElement,
        });
    }
}

void GeneralPageView::pushWidget(QWidget *widget)
{
    this->contentLayout_->addWidget(widget);
}

void GeneralPageView::addLayout(QLayout *layout)
{
    this->contentLayout_->addLayout(layout);
}

void GeneralPageView::addStretch()
{
    this->contentLayout_->addStretch();
}

TitleLabel *GeneralPageView::addTitle(const QString &title)
{

    if (!this->groups_.empty())
    {
        this->addWidget(this->groups_.back().space = new Space);
    }

    auto *label = new TitleLabel(title + ":");
    this->addWidget(label);

    NavigationLabel *navLabel = nullptr;
    QAction *navAction = nullptr;

    if (this->navigationLayout_ != nullptr)
    {
        navLabel = new NavigationLabel(title);
        navLabel->setCursor(Qt::PointingHandCursor);
        this->navigationLayout_->addWidget(navLabel);

        const auto jump = [this, label] {
            this->contentScrollArea_->verticalScrollBar()->setValue(label->y());
        };
        QObject::connect(navLabel, &NavigationLabel::leftMouseUp, label, jump);
        navAction =
            this->compactNavigation_->menu()->addAction(title, label, jump);
    }

    this->groups_.push_back({title, label, navLabel, navAction, nullptr, {}});

    if (this->groups_.size() == 1)
    {
        this->updateNavigationHighlighting();
    }

    return label;
}

SubtitleLabel *GeneralPageView::addSubtitle(const QString &title)
{
    auto *label = new SubtitleLabel(title + ":");
    this->addWidget(label);

    this->groups_.back().widgets.push_back({label, {title}});

    return label;
}

void GeneralPageView::addAdvancedGroup(
    const QString &accessibleName, const std::function<void()> &addSettings)
{
    auto *container = new QWidget;
    auto *layout = new QVBoxLayout(container);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *toggle = new QToolButton(container);
    toggle->setObjectName("advancedSettingsToggle");
    toggle->setAccessibleName(accessibleName);
    toggle->setText(tr("Advanced"));
    toggle->setCheckable(true);
    toggle->setFocusPolicy(Qt::StrongFocus);
    toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toggle->setArrowType(Qt::RightArrow);
    layout->addWidget(toggle, 0, Qt::AlignLeft);

    auto *body = new QWidget(container);
    auto *bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(this->contentLayout_->spacing());
    layout->addWidget(body);
    body->hide();
    QObject::connect(toggle, &QToolButton::toggled, body,
                     [toggle, body](bool expanded) {
        toggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        body->setVisible(expanded);
    });
    this->advancedGroups_.push_back({container, toggle, body});
    this->pushWidget(container);

    // Use the regular setting builders so search and favorites still know
    // about every control in the collapsed group.
    auto *outerLayout = std::exchange(this->contentLayout_, bodyLayout);
    const auto restoreLayout = qScopeGuard([this, outerLayout] {
        this->contentLayout_ = outerLayout;
    });
    addSettings();
}

ComboBox *GeneralPageView::addDropdown(const QString &text,
                                       const QStringList &list,
                                       QString toolTipText, QLabel **settingLabel)
{
    auto *layout = new QHBoxLayout;
    auto *combo = new ComboBox;
    combo->setFocusPolicy(Qt::StrongFocus);
    combo->addItems(list);

    auto *label = new QLabel(text + ":");
    label->setBuddy(combo);
    if (settingLabel)
    {
        *settingLabel = label;
    }
    layout->addWidget(label);
    layout->addStretch(1);
    layout->addWidget(combo);

    this->addToolTip(*label, toolTipText);
    this->addLayout(layout);

    this->groups_.back().widgets.push_back({combo, {text, toolTipText}});
    this->groups_.back().widgets.push_back({label, {text, toolTipText}});

    return combo;
}

void GeneralPageView::addNavigationSpacing()
{
    assert(this->navigationLayout_ != nullptr &&
           "addNavigationSpacing used without navigation");

    this->navigationLayout_->addSpacing(24);
}

DescriptionLabel *GeneralPageView::addDescription(const QString &text)
{
    auto *label = new DescriptionLabel(text);

    label->setTextInteractionFlags(Qt::TextBrowserInteraction |
                                   Qt::LinksAccessibleByKeyboard);
    label->setOpenExternalLinks(true);
    label->setWordWrap(true);

    this->addWidget(label);

    this->groups_.back().widgets.push_back({label, {text}});

    return label;
}

void GeneralPageView::addSeparator()
{
    this->addWidget(new Line(false));
}

bool GeneralPageView::filterElements(const QString &query)
{
    bool any{};

    for (auto &&group : this->groups_)
    {

        bool descriptionMatches{};
        for (auto &&widget : group.widgets)
        {
            if (auto *x = dynamic_cast<DescriptionLabel *>(widget.element); x)
            {
                if (x->text().contains(query, Qt::CaseInsensitive))
                {
                    descriptionMatches = true;
                    break;
                }
            }
        }

        if (group.name.contains(query, Qt::CaseInsensitive) ||
            descriptionMatches)
        {
            for (auto &&widget : group.widgets)
            {
                widget.element->show();
                if (widget.parentElement != nullptr)
                {
                    widget.parentElement->show();
                }
            }

            group.title->show();
            if (group.navigationLink != nullptr)
            {
                group.navigationLink->show();
                group.navigationAction->setVisible(true);
            }
            any = true;
        }

        else
        {
            auto groupAny = false;

            QWidget *currentSubtitle = nullptr;
            bool currentSubtitleVisible = false;
            bool currentSubtitleSearched = false;

            for (auto &&widget : group.widgets)
            {
                if (auto *x = dynamic_cast<SubtitleLabel *>(widget.element))
                {
                    currentSubtitleSearched = false;
                    if (currentSubtitle)
                    {
                        currentSubtitle->setVisible(currentSubtitleVisible);
                    }

                    currentSubtitleVisible = false;
                    currentSubtitle = widget.element;

                    if (x->text().contains(query, Qt::CaseInsensitive))
                    {
                        currentSubtitleSearched = true;
                    }
                    continue;
                }

                if (auto *x = dynamic_cast<Line *>(widget.element))
                {

                    x->hide();
                }

                for (auto &&keyword : widget.keywords)
                {
                    if (keyword.contains(query, Qt::CaseInsensitive) ||
                        currentSubtitleSearched)
                    {
                        currentSubtitleVisible = true;
                        widget.element->show();
                        if (widget.parentElement != nullptr)
                        {
                            widget.parentElement->show();
                        }
                        groupAny = true;
                        break;
                    }

                    widget.element->hide();
                    if (widget.parentElement != nullptr)
                    {
                        widget.parentElement->hide();
                    }
                }
            }

            if (currentSubtitle)
            {
                currentSubtitle->setVisible(currentSubtitleVisible);
            }

            if (group.space)
            {
                group.space->setVisible(groupAny);
            }

            group.title->setVisible(groupAny);
            if (group.navigationLink != nullptr)
            {
                group.navigationLink->setVisible(groupAny);
                group.navigationAction->setVisible(groupAny);
            }
            any |= groupAny;
        }
    }

    for (const auto &[container, toggle, body] : this->advancedGroups_)
    {
        if (query.isEmpty())
        {
            container->show();
            toggle->show();
            body->setVisible(toggle->isChecked());
        }
        else
        {
            const auto rows = body->findChildren<QWidget *>(
                QString{}, Qt::FindDirectChildrenOnly);
            const bool matches = std::ranges::any_of(rows, [](auto *row) {
                return !row->isHidden();
            });
            toggle->hide();
            body->setVisible(matches);
            container->setVisible(matches);
        }
    }

    this->updateNavigationLayout();
    return any;
}

bool GeneralPageView::event(QEvent *event)
{
    const auto type = event->type();
    const bool result = QWidget::event(event);
    if (type == QEvent::Resize || type == QEvent::LayoutRequest ||
        type == QEvent::FontChange || type == QEvent::StyleChange)
    {
        this->updateNavigationLayout();
    }
    return result;
}

void GeneralPageView::updateNavigationLayout()
{
    if (this->navigationPanel_ == nullptr)
    {
        return;
    }

    const auto *area = this->contentScrollArea_;
    const int formWidth = area->widget()->minimumSizeHint().width() +
                          2 * area->frameWidth() +
                          area->verticalScrollBar()->sizeHint().width();
    const int widthWithSidebar = formWidth + this->layout()->spacing() +
                                this->navigationPanel_->sizeHint().width();
    const bool compact = this->width() < widthWithSidebar;
    this->navigationPanel_->setHidden(compact);
    this->compactNavigation_->setHidden(
        !compact || this->compactNavigation_->menu()->isEmpty());
}

void GeneralPageView::updateNavigationHighlighting()
{
    if (this->navigationLayout_ == nullptr)
    {
        return;
    }

    auto scrollY = this->contentScrollArea_->verticalScrollBar()->value();
    auto first = true;

    for (auto &&group : this->groups_)
    {
        if (first && (group.title->geometry().bottom() > scrollY ||
                      &group == &this->groups_.back()))
        {
            first = false;
            const auto &appearance = settingsTheme();
            group.navigationLink->setStyleSheet(
                QStringLiteral("color: %1; background-color: %2;")
                    .arg(appearance.accent.name(QColor::HexRgb),
                         appearance.selectionSurface.name(QColor::HexRgb)));
        }
        else
        {
            group.navigationLink->setStyleSheet("");
        }
    }
}

void GeneralPageView::addToolTip(QWidget &widget, QString text) const
{
    if (text.isEmpty())
    {
        return;
    }

    if (text.length() > MAX_TOOLTIP_LINE_LENGTH)
    {

        text.replace(MAX_TOOLTIP_LINE_LENGTH_REGEX, "\n");
    }

    widget.setToolTip(text);
}

}
