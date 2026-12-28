// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/TestDriveDialog.hpp"

#include "common/Literals.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "util/AppImageLauncher.hpp"
#include "widgets/Notebook.hpp"
#include "widgets/Window.hpp"
#include "widgets/dialogs/AppImageSetupDialog.hpp"
#include "widgets/dialogs/SettingsDialog.hpp"
#include "widgets/dialogs/SetupPackDialog.hpp"
#include "widgets/dialogs/WorkspaceScenesDialog.hpp"
#include "widgets/layout/FlowLayout.hpp"
#include "widgets/splits/SplitContainer.hpp"

#ifdef Q_OS_MACOS
#    include "util/MacOsHelpers.h"
#endif

#include <QCheckBox>
#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QTextBrowser>
#include <QTextDocument>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <cmath>

namespace chatterino {
namespace {

using namespace literals;

class SetupArtwork final : public QWidget
{
public:
    explicit SetupArtwork(QWidget *parent)
        : QWidget(parent)
    {
        this->setFixedHeight(86);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(this->rect(), QColor("#171a27"));
        if (this->art_.isNull())
        {
            return;
        }
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const auto factor = std::max(qreal(this->width()) / this->art_.width(),
                                    qreal(this->height()) / this->art_.height());
        const auto height = this->art_.height() * factor;
        painter.drawPixmap(QRectF(0, (this->height() - height) / 2,
                                  this->art_.width() * factor, height),
                           this->art_, this->art_.rect());
    }

private:
    QPixmap art_{u":/installer/banner.png"_s};
};

QLabel *textLabel(QString text, QWidget *parent)
{
    auto *label = new QLabel(std::move(text), parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

void applyDialogPalette(QDialog *dialog)
{
    const auto *theme = getTheme();
    auto palette = theme->palette;
    palette.setColor(QPalette::Window, theme->window.background);
    palette.setColor(QPalette::WindowText, theme->window.text);
    dialog->setPalette(palette);
}

struct SampleMessage {
    QStringView name;
    QStringView text;
};

constexpr std::array SAMPLE_CHAT{
    SampleMessage{u"PixelMoth", u"I like the brighter names with the dark theme."},
    SampleMessage{u"DeskFern", u"Try saving this line. You can find it again below."},
    SampleMessage{u"MoonRelay", u"I keep the emotes large in my cozy chat."},
    SampleMessage{u"PeachTape", u"Hover the colored C to see where the badge comes from."},
    SampleMessage{u"PixelMoth", u"Try scrolling back a few messages."},
    SampleMessage{u"DeskFern", u"This second chat can keep a different conversation open."},
    SampleMessage{u"MoonRelay", u"The message is still here when the room gets quiet."},
    SampleMessage{u"PeachTape", u"See you in the next stream."},
};

class SampleChat final : public QTextBrowser
{
public:
    explicit SampleChat(QWidget *parent)
        : QTextBrowser(parent)
        , animation_(this->verticalScrollBar(), "value", this)
    {
        this->setOpenLinks(false);
        this->setUndoRedoEnabled(false);
        this->setMinimumHeight(132);
        this->animation_.setDuration(125);
        this->animation_.setEasingCurve(QEasingCurve::OutCubic);
        auto *document = this->document();
        document->addResource(QTextDocument::ImageResource, QUrl(u"demo:badge"_s),
                              QImage(u":/icon.png"_s));
        document->addResource(QTextDocument::ImageResource, QUrl(u"demo:emote"_s),
                              QImage(u":/tiktok/heart.png"_s));
    }

    void updatePreview(const ThemeCustomizationProfile &theme,
                       int emoteSize, int badgeSize, bool reverse, bool smooth,
                       int offset)
    {
        this->reverse_ = reverse;
        this->smooth_ = smooth;
        auto palette = this->palette();
        palette.setColor(QPalette::Base, theme.chatBackground);
        palette.setColor(QPalette::Text, theme.chatText);
        this->setPalette(palette);
        const auto text = theme.chatText.name();
        const auto accent = theme.accent.name();
        auto html = u"<body style='color:%1;margin:7px'>"_s.arg(text);
        for (std::size_t i = 0; i < SAMPLE_CHAT.size() * 2; ++i)
        {
            const auto &message = SAMPLE_CHAT[(i + offset) % SAMPLE_CHAT.size()];
            html += u"<p style='margin:4px 0'>"_s;
            if (i % 4 == 0)
            {
                html += u"<a href='demo:source'><img src='demo:badge' width='%1' height='%1' alt='MuggyRino badge'></a> "_s.arg(badgeSize);
            }
            html += u"<b>%1</b> %2"_s.arg(message.name, message.text);
            if (i % 4 == 2)
            {
                html += u" <img src='demo:emote' width='%1' height='%1' alt='Sample emote'>"_s.arg(emoteSize);
            }
            if (i == 1 && offset == 0)
            {
                html += u" <a style='color:%1' href='demo:save'>Save</a>"_s.arg(accent);
            }
            html += u"</p>"_s;
        }
        this->animation_.stop();
        const auto oldPosition = this->verticalScrollBar()->value();
        this->setHtml(html + u"</body>"_s);
        this->verticalScrollBar()->setValue(oldPosition);
    }

protected:
    void wheelEvent(QWheelEvent *event) override
    {
        const auto pixels = event->pixelDelta().y();
        const auto delta = pixels != 0 ? pixels : event->angleDelta().y();
        if (!delta || event->modifiers().testFlag(Qt::ControlModifier))
        {
            event->ignore();
            return;
        }
        auto *bar = this->verticalScrollBar();
        const auto oldTarget = this->animation_.state() == QAbstractAnimation::Running
                                   ? this->animation_.endValue().toInt()
                                   : bar->value();
        this->animation_.stop();
        const auto target = std::clamp(
            oldTarget + (this->reverse_ ? delta : -delta), 0, bar->maximum());
        if (this->smooth_ && pixels == 0)
        {
            this->animation_.setStartValue(bar->value());
            this->animation_.setEndValue(target);
            this->animation_.start();
        }
        else
        {
            bar->setValue(target);
        }
        event->accept();
    }

private:
    QPropertyAnimation animation_;
    bool reverse_ = false;
    bool smooth_ = false;
};

int sizePercent(float scale)
{
    return std::isfinite(scale) ? qRound(std::clamp(scale, 0.5F, 3.F) * 100) : 100;
}

class TestDriveDialog final : public QDialog
{
public:
    explicit TestDriveDialog(QWidget *parent)
        : QDialog(parent)
    {
        this->setObjectName(u"MuggyRinoTestDrive"_s);
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setWindowTitle(u"MuggyRino Test Drive"_s);
        applyDialogPalette(this);

        auto *layout = new QVBoxLayout(this);
        layout->addWidget(new SetupArtwork(this));
        layout->addWidget(textLabel(
            u"Try a new look and scroll through two sample chats. Save your preferences when they feel right."_s,
            this));

        auto *form = new QFormLayout;
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        this->theme_ = new QComboBox(this);
        this->theme_->setObjectName(u"TestDriveTheme"_s);
        this->theme_->setMinimumContentsLength(14);
        this->theme_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        this->theme_->addItem(u"Current theme"_s, QString{});
        for (const auto &theme : Theme::builtInThemes)
        {
            this->theme_->addItem(theme.name, theme.key);
        }
        form->addRow(u"&Theme"_s, this->theme_);

        auto *sizes = new QHBoxLayout;
        this->emote_ = this->sizeControl(u"Emote size"_s, getSettings()->emoteScale);
        this->badge_ = this->sizeControl(u"Badge size"_s, getSettings()->badgeScale);
        sizes->addWidget(textLabel(u"Emotes"_s, this));
        sizes->addWidget(this->emote_);
        sizes->addWidget(textLabel(u"Badges"_s, this));
        sizes->addWidget(this->badge_);
        sizes->addStretch();
        form->addRow(sizes);
        auto *scrolling = new FlowLayout(FlowLayout::Options{0, 8, 6});
        this->reverse_ = new QCheckBox(u"Reverse scrolling"_s, this);
        this->smooth_ = new QCheckBox(u"Smooth scrolling"_s, this);
        this->reverse_->setChecked(getSettings()->reverseChatScrolling);
        this->smooth_->setChecked(getSettings()->enableSmoothScrolling);
        scrolling->addWidget(this->reverse_);
        scrolling->addWidget(this->smooth_);
        form->addRow(scrolling);
        layout->addLayout(form);

        auto *rooms = new QHBoxLayout;
        for (std::size_t i = 0; i < this->chats_.size(); ++i)
        {
            auto *room = new QVBoxLayout;
            const auto name = i == 0 ? u"Cozy chat"_s : u"Stream lounge"_s;
            auto *title = textLabel(name, this);
            auto font = title->font();
            font.setBold(true);
            title->setFont(font);
            room->addWidget(title);
            auto *chat = new SampleChat(this);
            chat->setAccessibleName(name);
            room->addWidget(chat);
            rooms->addLayout(room, 1);
            this->chats_[i] = chat;
            connect(chat, &QTextBrowser::highlighted, chat, [chat](const QUrl &link) {
                if (link == QUrl(u"demo:source"_s))
                {
                    QToolTip::showText(QCursor::pos(),
                                      u"MuggyRino • Sample community badge"_s, chat);
                }
                else
                {
                    QToolTip::hideText();
                }
            });
            connect(chat, &QTextBrowser::anchorClicked, this, [this](const QUrl &link) {
                if (link == QUrl(u"demo:save"_s))
                {
                    this->saved_->setText(u"Sample saved • Try saving this line. You can find it again below."_s);
                }
            });
        }
        layout->addLayout(rooms, 1);
        this->saved_ = textLabel(u"Select Save beside a sample message to try it here."_s, this);
        this->saved_->setObjectName(u"TestDriveSavedMessage"_s);
        layout->addWidget(this->saved_);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        auto *apply = buttons->addButton(u"Use these settings"_s, QDialogButtonBox::AcceptRole);
        apply->setEnabled(getSettings()->isSaveEnabled());
        layout->addWidget(buttons);

        const auto refresh = [this] { this->refreshSamples(); };
        connect(this->theme_, &QComboBox::currentIndexChanged, this, refresh);
        connect(this->emote_, &QSpinBox::valueChanged, this, refresh);
        connect(this->badge_, &QSpinBox::valueChanged, this, refresh);
        connect(this->reverse_, &QCheckBox::toggled, this, refresh);
        connect(this->smooth_, &QCheckBox::toggled, this, refresh);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(apply, &QPushButton::clicked, this, [this] {
            auto *settings = getSettings();
            if (!settings->isSaveEnabled())
            {
                return;
            }
            if (const auto key = this->theme_->currentData().toString(); !key.isEmpty())
            {
                getTheme()->selectTheme(key);
            }
            if (this->emote_->value() != sizePercent(settings->emoteScale))
            {
                settings->emoteScale = this->emote_->value() / 100.F;
            }
            if (this->badge_->value() != sizePercent(settings->badgeScale))
            {
                settings->badgeScale = this->badge_->value() / 100.F;
            }
            settings->reverseChatScrolling = this->reverse_->isChecked();
            settings->enableSmoothScrolling = this->smooth_->isChecked();
            // Keep these explicit choices if the Settings window cancels its
            // own pending edits after Test Drive closes.
            settings->updateSnapshotFor({
                settings->emoteScale.getData(),
                settings->badgeScale.getData(),
                settings->reverseChatScrolling.getData(),
                settings->enableSmoothScrolling.getData(),
            });
            settings->requestSave();
            this->accept();
        });
        this->refreshSamples();
        this->resize(618, 480);
    }

private:
    QSpinBox *sizeControl(const QString &name, float scale)
    {
        auto *size = new QSpinBox(this);
        size->setAccessibleName(name);
        size->setRange(50, 300);
        size->setSingleStep(10);
        size->setSuffix(u"%"_s);
        size->setValue(sizePercent(scale));
        return size;
    }

    void refreshSamples()
    {
        auto *theme = getTheme();
        auto colors = theme->customization;
        colors.chatBackground = theme->messages.backgrounds.regular;
        colors.chatText = theme->messages.textColors.regular;
        if (auto key = this->theme_->currentData().toString(); !key.isEmpty())
        {
            if (const auto json = theme->themeJson(key))
            {
                colors = customizationProfileFromTheme(*json).value_or(
                    customizationProfileFromClassicTheme(*json, key, key));
            }
        }
        auto smooth = this->smooth_->isChecked();
#ifdef Q_OS_MACOS
        smooth = smooth && !macOSPrefersReducedMotion();
#endif
        for (std::size_t i = 0; i < this->chats_.size(); ++i)
        {
            this->chats_[i]->updatePreview(
                colors, qRound(this->emote_->value() * .22),
                qRound(this->badge_->value() * .16), this->reverse_->isChecked(),
                smooth, i * 3);
        }
    }

    QComboBox *theme_{};
    QSpinBox *emote_{};
    QSpinBox *badge_{};
    QCheckBox *reverse_{};
    QCheckBox *smooth_{};
    QLabel *saved_{};
    std::array<SampleChat *, 2> chats_{};
};

void showSwitchFromFork(Window *window)
{
    auto *dialog = new QDialog(window);
    dialog->setObjectName(u"MuggyRinoSwitchFromFork"_s);
    dialog->setWindowTitle(u"Switch from another fork"_s);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    applyDialogPalette(dialog);

    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(textLabel(
        u"Bring a copy of your chat tabs or appearance from a compatible profile, or open a MuggyRino setup pack."_s,
        dialog));
    auto *tabs = new QPushButton(u"Preview chat tabs…"_s, dialog);
    auto *appearance = new QPushButton(u"Import appearance…"_s, dialog);
    auto *pack = new QPushButton(u"Open a setup pack…"_s, dialog);
    layout->addWidget(tabs);
    layout->addWidget(appearance);
    layout->addWidget(pack);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *back = buttons->addButton(u"Back"_s, QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);

    QObject::connect(tabs, &QPushButton::clicked, dialog, [dialog, window] {
        if (importForkChatTabs(window, dialog))
        {
            dialog->accept();
        }
    });
    QObject::connect(appearance, &QPushButton::clicked, dialog, [dialog] {
        dialog->accept();
        SettingsDialog::showDialog(SettingsDialogPreference::CustomizationImport);
    });
    QObject::connect(pack, &QPushButton::clicked, dialog, [dialog, window] {
        dialog->accept();
        showSetupPack(window, true);
    });
    QObject::connect(back, &QPushButton::clicked, dialog, [dialog, window] {
        dialog->accept();
        showMuggyRinoWelcome(window);
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    dialog->resize(420, dialog->sizeHint().height());
    dialog->show();
}

}  // namespace

void showTestDrive(QWidget *parent)
{
    if (auto *existing = parent->findChild<QDialog *>(
            u"MuggyRinoTestDrive"_s, Qt::FindDirectChildrenOnly))
    {
        existing->raise();
        existing->activateWindow();
        return;
    }
    auto *dialog = new TestDriveDialog(parent);
    dialog->show();
}

void showMuggyRinoWelcome(Window *window)
{
    if (!window)
    {
        return;
    }
    if (auto *existing = window->findChild<QDialog *>(
            u"MuggyRinoWelcome"_s, Qt::FindDirectChildrenOnly))
    {
        if (existing->isVisible())
        {
            existing->raise();
            existing->activateWindow();
            return;
        }
    }
    if (auto *existing = window->findChild<QDialog *>(
            u"MuggyRinoSwitchFromFork"_s, Qt::FindDirectChildrenOnly))
    {
        if (existing->isVisible())
        {
            existing->raise();
            existing->activateWindow();
            return;
        }
    }
    auto *dialog = new QDialog(window);
    dialog->setObjectName(u"MuggyRinoWelcome"_s);
    dialog->setWindowTitle(u"Welcome to MuggyRino"_s);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    applyDialogPalette(dialog);

    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(new SetupArtwork(dialog));
    layout->addWidget(textLabel(
        u"Paste a channel link or enter a name to open chat. You can read Twitch chat before signing in."_s,
        dialog));
    auto *open = new QPushButton(u"Open a chat…"_s, dialog);
    auto *test = new QPushButton(u"Try a sample chat"_s, dialog);
    layout->addWidget(open);
    layout->addWidget(test);
    auto *account = new QPushButton(u"Sign in…"_s, dialog);
    layout->addWidget(account);
    auto *bring = new QPushButton(u"Switch from another fork…"_s, dialog);
    layout->addWidget(bring);
    QObject::connect(account, &QPushButton::clicked, dialog, [dialog] {
        dialog->accept();
        SettingsDialog::showDialog(SettingsDialogPreference::Accounts);
    });
    QObject::connect(bring, &QPushButton::clicked, dialog, [dialog, window] {
        dialog->accept();
        showSwitchFromFork(window);
    });
    if (!appimage::runningImage().isEmpty())
    {
        auto *launcher = new QPushButton(u"AppImage setup…"_s, dialog);
        layout->addWidget(launcher);
        QObject::connect(launcher, &QPushButton::clicked, dialog, [dialog, window] {
            dialog->accept();
            showAppImageSetup(window);
        });
    }
    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    layout->addWidget(close);
    QObject::connect(close, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(open, &QPushButton::clicked, dialog, [dialog, window] {
        dialog->accept();
        window->getNotebook().getOrAddSelectedPage()->appendNewSplit(true);
    });
    QObject::connect(test, &QPushButton::clicked, dialog, [dialog, window] {
        dialog->accept();
        showTestDrive(window);
    });
    dialog->resize(420, dialog->sizeHint().height());
    open->setDefault(true);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

}  // namespace chatterino
