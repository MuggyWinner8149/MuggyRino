// SPDX-FileCopyrightText: 2019 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/buttons/Button.hpp"

#include "singletons/Theme.hpp"
#include "util/FunctionEventFilter.hpp"

#include <QAccessibleWidget>
#include <QApplication>
#include <QDebug>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>
#include <QPointer>
#include <QScreen>

namespace chatterino {

namespace {

bool isButtonActivationKey(int key)
{
    return key == Qt::Key_Space || key == Qt::Key_Return ||
           key == Qt::Key_Enter;
}

}  // namespace

class AccessibleButton final : public QAccessibleWidget
{
public:
    explicit AccessibleButton(Button *button)
        : QAccessibleWidget(button, button->keyboardMenu_
                                        ? QAccessible::ButtonMenu
                                        : QAccessible::Button)
    {
    }

    static QAccessibleInterface *create(const QString &, QObject *object)
    {
        auto *button = qobject_cast<Button *>(object);
        return button && button->keyboardNavigation_ ? new AccessibleButton(button)
                                                      : nullptr;
    }

    QAccessible::State state() const override
    {
        auto state = QAccessibleWidget::state();
        const auto *button = static_cast<const Button *>(this->widget());
        state.disabled |= !button || !button->enabled();
        return state;
    }

    QStringList actionNames() const override
    {
        auto actions = QAccessibleWidget::actionNames();
        actions.append(QAccessibleActionInterface::pressAction());
        return actions;
    }

    void doAction(const QString &action) override
    {
        if (action == QAccessibleActionInterface::pressAction())
        {
            if (auto *button = static_cast<Button *>(this->widget()))
            {
                button->activateFromKeyboard();
            }
            return;
        }
        QAccessibleWidget::doAction(action);
    }
};

Button::Button(BaseWidget *parent)
    : BaseWidget(parent)
{
    connect(&this->effectTimer_, &QTimer::timeout, this,
            &Button::onMouseEffectTimeout);

    this->effectTimer_.setInterval(20);

    this->setMouseTracking(true);
}

bool Button::enabled() const noexcept
{
    return this->enabled_;
}

void Button::setEnabled(bool enabled)
{
    this->enabled_ = enabled;
    if (this->keyboardNavigation_)
    {
        this->setFocusPolicy(enabled ? Qt::TabFocus : Qt::NoFocus);
    }

    this->update();
}

bool Button::mouseOver() const noexcept
{
    return this->mouseOver_;
}

bool Button::leftMouseButtonDown() const noexcept
{
    return this->leftMouseButtonDown_;
}

bool Button::menuVisible() const noexcept
{
    return this->menuVisible_;
}

QColor Button::borderColor() const noexcept
{
    return this->borderColor_;
}

void Button::setBorderColor(const QColor &color)
{
    this->borderColor_ = color;

    this->update();
}

void Button::setIconScale(qreal scale)
{
    if (this->iconScale_ != scale)
    {
        this->iconScale_ = scale;
        this->invalidateContent();
    }
}

qreal Button::iconScale() const
{
    return this->iconScale_;
}

std::optional<QColor> Button::mouseEffectColor() const
{
    return this->mouseEffectColor_;
}

void Button::setMouseEffectColor(std::optional<QColor> color)
{
    this->mouseEffectColor_ = color;
}

QMenu *Button::menu() const
{
    return this->menu_.get();
}

void Button::setMenu(std::unique_ptr<QMenu> menu)
{
    if (this->menu_)
    {
        this->menu_.release()->deleteLater();
    }

    this->menu_ = std::move(menu);
    this->menuVisible_ = this->menu_ && this->menu_->isVisible();
    if (!this->menu_)
    {
        return;
    }

    const QPointer<Button> self(this);
    this->menu_->installEventFilter(new FunctionEventFilter(
        this->menu_.get(), [self](QObject *watched, QEvent *event) {
            if (self && watched == self->menu_.get() &&
                event->type() == QEvent::Hide)
            {
                const QPointer<QMenu> menu(self->menu_.get());
                QTimer::singleShot(20, self.data(), [self, menu] {
                    if (menu && self->menu_.get() == menu && !menu->isVisible())
                    {
                        self->menuVisible_ = false;
                    }
                });
            }
            return false;
        }));
}

void Button::setMenuPopupDelay(int milliseconds)
{
    this->menuPopupDelayMs_ = milliseconds;
}

void Button::enableKeyboardNavigation(const QString &name, bool opensMenu,
                                      QWidget *returnFocus)
{
    static const auto factoryInstalled = [] {
        QAccessible::installFactory(&AccessibleButton::create);
        return true;
    }();
    (void)factoryInstalled;
    this->keyboardNavigation_ = true;
    this->keyboardMenu_ = opensMenu;
    this->keyboardFocusReturn_ = returnFocus;
    this->setAccessibleName(name);
    this->setFocusPolicy(this->enabled_ ? Qt::TabFocus : Qt::NoFocus);
}

void Button::setKeyboardFocusReturn(QWidget *target)
{
    this->keyboardFocusReturn_ = target;
}

void Button::enableDrops(const std::vector<QString> &acceptedDropMimes_)
{
    this->setAcceptDrops(true);
    this->acceptedDropMimes = acceptedDropMimes_;
}

void Button::dragEnterEvent(QDragEnterEvent *event)
{
    auto anyMatches = std::ranges::any_of(
        this->acceptedDropMimes, [event](const QString &acceptedMime) {
            return event->mimeData()->hasFormat(acceptedMime);
        });

    if (!anyMatches)
    {
        return;
    }

    event->acceptProposedAction();

    this->addClickEffect(QPoint{
        this->width() / 2,
        this->height() / 2,
    });
}

void Button::paintEvent(QPaintEvent * )
{
    QPainter painter(this);
    this->paintButton(painter);
    if (this->keyboardNavigation_ && this->hasFocus())
    {
        painter.setPen(QPen(this->palette().color(QPalette::Highlight), 2));
        painter.drawRect(this->rect().adjusted(1, 1, -2, -2));
    }
}

void Button::invalidateContent()
{
    this->pixmapValid_ = false;
    this->update();
}

bool Button::contentCacheEnabled() const noexcept
{
    return this->cachePixmap_;
}

void Button::setContentCacheEnabled(bool enabled)
{
    if (this->cachePixmap_ == enabled)
    {
        return;
    }

    if (!enabled)
    {
        this->cachedPixmap_ = {};
    }
    this->cachePixmap_ = enabled;
}

bool Button::opaqueContent() const noexcept
{
    return this->opaqueContent_;
}

void Button::setOpaqueContent(bool opaqueContent)
{
    this->opaqueContent_ = opaqueContent;
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
void Button::enterEvent(QEnterEvent * )
#else
void Button::enterEvent(QEvent * )
#endif
{
    if (!this->mouseOver_)
    {
        this->mouseOver_ = true;
        this->effectTimer_.start();
        this->update();
        this->mouseOverUpdated();
    }
}

void Button::leaveEvent(QEvent * )
{
    if (this->mouseOver_)
    {
        this->mouseOver_ = false;
        this->effectTimer_.start();
        this->update();
        this->mouseOverUpdated();
    }
}

void Button::mousePressEvent(QMouseEvent *event)
{
    if (!this->enabled_)
    {
        return;
    }

    switch (event->button())
    {
        case Qt::MouseButton::LeftButton: {
            const bool menuWasVisible = this->menuVisible_;
            this->leftMouseButtonDown_ = true;

            this->addClickEffect(event->pos());

            this->leftMousePress();

            if (this->menu_ && !menuWasVisible)
            {
                QTimer::singleShot(this->menuPopupDelayMs_, this, [this] {
                    this->showMenu();
                });
                this->leftMouseButtonDown_ = false;
                this->mouseOver_ = false;
            }
        }
        break;
        case Qt::MouseButton::RightButton: {
            this->rightMouseButtonDown_ = true;
        }
        break;
        case Qt::MouseButton::MiddleButton: {
            this->middleMouseButtonDown_ = true;
        }
        break;

        default:

            return;
    }
}

void Button::mouseReleaseEvent(QMouseEvent *event)
{

    bool hadCorrectButtonPressed = false;
    switch (event->button())
    {
        case Qt::MouseButton::LeftButton: {
            hadCorrectButtonPressed = this->leftMouseButtonDown_;
            this->leftMouseButtonDown_ = false;
        }
        break;
        case Qt::MouseButton::RightButton: {
            hadCorrectButtonPressed = this->rightMouseButtonDown_;
            this->rightMouseButtonDown_ = false;
        }
        break;
        case Qt::MouseButton::MiddleButton: {
            hadCorrectButtonPressed = this->middleMouseButtonDown_;
            this->middleMouseButtonDown_ = false;
        }
        break;

        default:

            return;
    }

    if (!this->enabled_)
    {
        return;
    }

    bool isInside = this->rect().contains(event->pos());

    if (isInside && hadCorrectButtonPressed)
    {
        if (event->button() == Qt::LeftButton)
        {
            this->leftClicked();
        }

        this->clicked(event->button());
    }
}

bool Button::event(QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride && this->keyboardNavigation_ &&
        this->hasFocus() && this->enabled_ && this->isEnabled())
    {
        const auto &key = *static_cast<QKeyEvent *>(event);
        if (isButtonActivationKey(key.key()) &&
            (key.modifiers() == Qt::NoModifier || key.modifiers() == Qt::KeypadModifier))
        {
            // A focused composer control gets Enter before Send can claim it.
            event->accept();
            return true;
        }
    }
    return BaseWidget::event(event);
}

void Button::keyPressEvent(QKeyEvent *event)
{
    if (this->keyboardNavigation_ && isButtonActivationKey(event->key()))
    {
        event->accept();
        if (!event->isAutoRepeat())
        {
            this->activateFromKeyboard();
        }
        return;
    }
    BaseWidget::keyPressEvent(event);
}

void Button::activateFromKeyboard()
{
    if (!this->enabled_ || !this->isEnabled() || this->menuVisible_)
    {
        return;
    }
    const QPointer<Button> self(this);
    this->leftMousePress();
    if (!self)
    {
        return;
    }
    if (this->menu_)
    {
        this->restoreFocusAfterMenu(*this->menu_);
        this->showMenu();
        return;
    }
    this->leftClicked();
    if (self)
    {
        this->clicked(Qt::LeftButton);
    }
    if (self && this->keyboardMenu_)
    {
        if (auto *popup = qobject_cast<QMenu *>(QApplication::activePopupWidget()))
        {
            this->restoreFocusAfterMenu(*popup);
        }
    }
}

void Button::restoreFocusAfterMenu(QMenu &menu)
{
    const auto target = this->keyboardFocusReturn_;
    if (!target)
    {
        return;
    }
    const QPointer<Button> source(this);
    connect(&menu, &QMenu::aboutToHide, &menu, [source, target] {
        if (!target)
        {
            return;
        }
        QTimer::singleShot(0, target.data(), [source, target] {
            const auto *focused = QApplication::focusWidget();
            const auto *active = QApplication::activeWindow();
            if (target && target->isVisible() &&
                (!active || target->window() == active) &&
                !QApplication::activePopupWidget() &&
                (!focused || !focused->isVisible() || focused == source.data() ||
                 focused == target->window()))
            {
                target->setFocus(Qt::OtherFocusReason);
            }
        });
    }, Qt::SingleShotConnection);
}

void Button::mouseMoveEvent(QMouseEvent *event)
{
    if (this->enabled_)
    {
        this->mousePos_ = event->pos();

        this->update();
    }
}

void Button::addClickEffect(QPoint position)
{
    this->clickEffects_.emplace_back(position);
    this->effectTimer_.start();
}

void Button::onMouseEffectTimeout()
{
    bool performUpdate = false;

    if (this->mouseOver_)
    {
        if (this->hoverMultiplier_ != 1)
        {
            this->hoverMultiplier_ =
                std::min(1.0, this->hoverMultiplier_ + 0.5);
            performUpdate = true;
        }
    }
    else
    {
        if (this->hoverMultiplier_ != 0)
        {
            this->hoverMultiplier_ =
                std::max(0.0, this->hoverMultiplier_ - 0.3);
            performUpdate = true;
        }
    }

    if (!this->clickEffects_.empty())
    {
        performUpdate = true;

        for (auto it = this->clickEffects_.begin();
             it != this->clickEffects_.end();)
        {
            it->progress += this->leftMouseButtonDown_ ? 0.02 : 0.07;

            if (it->progress >= 1.0)
            {
                it = this->clickEffects_.erase(it);
            }
            else
            {
                it++;
            }
        }
    }

    if (performUpdate)
    {
        this->update();
    }

    const bool hoverAnimationFinished =
        (this->mouseOver_ && this->hoverMultiplier_ == 1) ||
        (!this->mouseOver_ && this->hoverMultiplier_ == 0);
    if (hoverAnimationFinished && this->clickEffects_.empty())
    {
        this->effectTimer_.stop();
    }
}

void Button::showMenu()
{
    if (!this->menu_)
    {
        return;
    }

    auto menuSizeHint = this->menu_->sizeHint();
    auto point = this->mapToGlobal(
        QPoint(this->width() - menuSizeHint.width(), this->height()));

    auto *screen = QApplication::screenAt(point);
    if (screen == nullptr)
    {
        screen = QApplication::primaryScreen();
    }
    auto bounds = screen->availableGeometry();

    if (point.y() + menuSizeHint.height() > bounds.bottom())
    {

        point.setY(point.y() - menuSizeHint.height() - this->height());
    }

    this->menu_->popup(point);
    this->menuVisible_ = true;
}

void Button::paintButton(QPainter &painter)
{
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    if (this->cachePixmap_)
    {
        if (this->cachedPixmap_.size() / this->devicePixelRatio() !=
            this->size())
        {
            this->cachedPixmap_ =
                QPixmap(this->size() * this->devicePixelRatio());
            this->cachedPixmap_.setDevicePixelRatio(this->devicePixelRatio());
            this->pixmapValid_ = false;
        }

        if (!this->pixmapValid_)
        {
            if (!this->opaqueContent_)
            {
                this->cachedPixmap_.fill(Qt::transparent);
            }

            {
                QPainter pixmapPainter(&this->cachedPixmap_);
                this->paintContent(pixmapPainter);
            }

            this->pixmapValid_ = true;
        }
        // Disable smooth transformation, as we know the drawn pixmap has the
        // same size as the target area (in pixels).
        painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
        painter.drawPixmap(this->rect(), this->cachedPixmap_,
                           {{}, this->cachedPixmap_.size()});
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
    }
    else
    {
        this->paintContent(painter);
    }

    this->fancyPaint(painter);

    if (this->borderColor_.isValid())
    {
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.setPen(this->borderColor_);
        painter.drawRect(0, 0, this->width() - 1, this->height() - 1);
    }
}

void Button::fancyPaint(QPainter &painter)
{
    if (!this->enabled_)
    {
        return;
    }

    painter.setRenderHint(QPainter::Antialiasing);
    QColor c;

    if (this->mouseEffectColor_)
    {
        c = *this->mouseEffectColor_;
    }
    else
    {
        c = this->theme->isLightTheme() ? QColor(0, 0, 0)
                                        : QColor(255, 255, 255);
    }

    if (this->hoverMultiplier_ > 0)
    {
        QRadialGradient gradient(QPointF(this->mousePos_),
                                 static_cast<qreal>(this->width()) / 2.0);

        gradient.setColorAt(0, QColor(c.red(), c.green(), c.blue(),
                                      int(50 * this->hoverMultiplier_)));
        gradient.setColorAt(1, QColor(c.red(), c.green(), c.blue(),
                                      int(40 * this->hoverMultiplier_)));

        painter.fillRect(this->rect(), gradient);
    }

    for (auto effect : this->clickEffects_)
    {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(c.red(), c.green(), c.blue(),
                                int((1 - effect.progress) * 95)));
        painter.drawEllipse(QPointF(effect.position),
                            effect.progress * qreal(this->width()) * 2,
                            effect.progress * qreal(this->width()) * 2);
    }
}

}
