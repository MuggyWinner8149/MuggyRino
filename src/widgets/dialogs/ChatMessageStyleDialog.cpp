// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/ChatMessageStyleDialog.hpp"

#include "Application.hpp"
#include "common/ChatMessageStyle.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "messages/Message.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "singletons/WindowManager.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/splits/Split.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>

namespace chatterino {
namespace {

class Editor final : public QDialog
{
public:
    Editor(Split &split, const std::shared_ptr<const Message> &sample,
           const QString &sourceName)
        : QDialog(&split)
        , split_(split)
    {
        this->setWindowTitle(QStringLiteral("Message styles for this split"));
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setMinimumWidth(320);
        this->resize(430, 360);
        auto *layout = new QVBoxLayout(this);
        auto *form = new QFormLayout;
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        layout->addLayout(form);

        this->match_ = new QComboBox(this);
        this->match_->setSizeAdjustPolicy(
            QComboBox::AdjustToMinimumContentsLengthWithIcon);
        this->match_->setMinimumContentsLength(15);
        form->addRow(QStringLiteral("Apply to"), this->match_);

        if (sample)
        {
            const auto &login =
                getApp()->getAccounts()->twitch.getCurrent()->getUserName();
            for (auto target : chatStyleTargets(*sample, login))
            {
                if (target.match == ChatStyleMatch::SharedSource)
                {
                    target.name = sourceName;
                }
                this->addTarget(std::move(target));
            }
        }
        for (const auto &style : split.getChannelView().messageStyles())
        {
            this->addTarget(style.target);
        }
        if (!sample)
        {
            for (const auto match :
                 {ChatStyleMatch::Chat, ChatStyleMatch::RepliesToMe,
                  ChatStyleMatch::FirstMessage, ChatStyleMatch::ChannelPoints,
                  ChatStyleMatch::PowerUp, ChatStyleMatch::CustomPowerUp})
            {
                this->addTarget({match, {}, {}});
            }
        }

        this->customFont_ =
            new QCheckBox(QStringLiteral("Choose a font"), this);
        this->fonts_ = new QFontComboBox(this);
        this->fonts_->setMinimumContentsLength(12);
        this->fonts_->setSizeAdjustPolicy(
            QComboBox::AdjustToMinimumContentsLengthWithIcon);
        auto *fontsRow = new QVBoxLayout;
        fontsRow->addWidget(this->customFont_);
        fontsRow->addWidget(this->fonts_);
        form->addRow(QStringLiteral("Message font"), fontsRow);

        this->scale_ = new QSpinBox(this);
        this->scale_->setRange(80, 160);
        this->scale_->setSuffix(QStringLiteral("%"));
        this->scale_->setSingleStep(5);
        form->addRow(QStringLiteral("Text size"), this->scale_);
        this->spacing_ = new QSpinBox(this);
        this->spacing_->setRange(0, 10);
        this->spacing_->setSuffix(QStringLiteral(" px"));
        form->addRow(QStringLiteral("Extra row spacing"), this->spacing_);

        auto *colors = new QHBoxLayout;
        this->textColorButton_ = new QPushButton(this);
        this->accentButton_ = new QPushButton(this);
        colors->addWidget(this->textColorButton_);
        colors->addWidget(this->accentButton_);
        form->addRow(QStringLiteral("Colors"), colors);
        auto *resetColors =
            new QPushButton(QStringLiteral("Use theme colors"), this);
        form->addRow(QString(), resetColors);

        this->still_ =
            new QCheckBox(QStringLiteral("Still, compact emotes"), this);
        this->alert_ = new QCheckBox(
            QStringLiteral("Play my chat alert in the active window"), this);
        form->addRow(QStringLiteral("Animation"), this->still_);
        form->addRow(QStringLiteral("Sound"), this->alert_);

        this->sample_ = new QLabel(this);
        this->sample_->setObjectName(QStringLiteral("messageStylePreview"));
        this->sample_->setTextFormat(Qt::PlainText);
        this->sample_->setWordWrap(true);
        this->sample_->setAutoFillBackground(true);
        this->sample_->setContentsMargins(10, 6, 8, 6);
        this->sample_->setText(
            sample && !sample->messageText.isEmpty()
                ? sample->messageText.simplified().left(175)
                : QStringLiteral("This is how a matching message will look."));
        this->sample_->setAccessibleName(
            QStringLiteral("Message style preview"));
        layout->addWidget(this->sample_);
        auto *help =
            new QLabel(QStringLiteral("The last style you save takes priority "
                                      "when several styles match."),
                       this);
        help->setWordWrap(true);
        layout->addWidget(help);

        auto *buttons = new QDialogButtonBox(
            QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
        this->remove_ = buttons->addButton(QStringLiteral("Remove style"),
                                           QDialogButtonBox::DestructiveRole);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(buttons, &QDialogButtonBox::accepted, this, [this] {
            this->save(false);
        });
        connect(this->remove_, &QPushButton::clicked, this, [this] {
            this->save(true);
        });
        connect(this->match_, &QComboBox::currentIndexChanged, this, [this] {
            this->load();
        });
        connect(this->customFont_, &QCheckBox::toggled, this, [this] {
            this->refreshPreview();
        });
        connect(this->fonts_, &QFontComboBox::currentFontChanged, this, [this] {
            this->refreshPreview();
        });
        connect(this->scale_, &QSpinBox::valueChanged, this, [this] {
            this->refreshPreview();
        });
        connect(this->spacing_, &QSpinBox::valueChanged, this, [this] {
            this->refreshPreview();
        });
        connect(resetColors, &QPushButton::clicked, this, [this] {
            this->textColor_ = {};
            this->accent_ = {};
            this->refreshPreview();
        });
        connect(this->textColorButton_, &QPushButton::clicked, this, [this] {
            this->chooseColor(this->textColor_);
        });
        connect(this->accentButton_, &QPushButton::clicked, this, [this] {
            this->chooseColor(this->accent_);
        });
        this->load();
    }

private:
    void addTarget(ChatStyleTarget target)
    {
        if (std::ranges::none_of(this->targets_, [&](const auto &candidate) {
                return candidate.sameMatch(target);
            }))
        {
            this->match_->addItem(target.label());
            this->targets_.push_back(std::move(target));
        }
    }

    void chooseColor(QColor &color)
    {
        const auto choice = QColorDialog::getColor(
            color.isValid() ? color : this->palette().text().color(), this);
        if (choice.isValid())
        {
            color = choice;
            this->refreshPreview();
        }
    }

    void load()
    {
        const auto &target = this->targets_.at(this->match_->currentIndex());
        const auto &styles = this->split_.getChannelView().messageStyles();
        const auto found = std::ranges::find_if(styles, [&](const auto &style) {
            return style.target.sameMatch(target);
        });
        const auto style = found == styles.end() ? ChatMessageStyle{} : *found;
        this->customFont_->setChecked(!style.fontFamily.isEmpty());
        this->fonts_->setCurrentFont(style.fontFamily.isEmpty()
                                         ? this->font()
                                         : QFont(style.fontFamily));
        this->scale_->setValue(style.textScale);
        this->spacing_->setValue(style.spacing);
        this->still_->setChecked(style.stillEmotes);
        this->alert_->setChecked(style.playAlert);
        this->textColor_ = style.textColor;
        this->accent_ = style.accent;
        this->remove_->setEnabled(found != styles.end());
        this->refreshPreview();
    }

    void refreshPreview()
    {
        const auto usesFont = this->customFont_->isChecked();
        this->fonts_->setVisible(usesFont);
        auto font = usesFont ? this->fonts_->currentFont() : this->font();
        font.setPointSizeF(qMax(8.0, this->font().pointSizeF()) *
                           this->scale_->value() / 100.0);
        this->sample_->setFont(font);
        auto colors = this->palette();
        if (this->textColor_.isValid())
        {
            colors.setColor(QPalette::WindowText, this->textColor_);
        }
        this->sample_->setPalette(colors);
        this->sample_->setStyleSheet(
            this->accent_.isValid()
                ? QStringLiteral("QLabel#messageStylePreview { border-left: "
                                 "3px solid %1; }")
                      .arg(this->accent_.name())
                : QString{});
        this->sample_->setContentsMargins(10, 6, 8,
                                          6 + this->spacing_->value());
        this->textColorButton_->setText(
            this->textColor_.isValid()
                ? QStringLiteral("Text %1").arg(this->textColor_.name())
                : QStringLiteral("Text color…"));
        this->accentButton_->setText(
            this->accent_.isValid()
                ? QStringLiteral("Accent %1").arg(this->accent_.name())
                : QStringLiteral("Accent color…"));
    }

    void save(bool remove)
    {
        const auto &target = this->targets_.at(this->match_->currentIndex());
        auto &view = this->split_.getChannelView();
        auto styles = view.messageStyles();
        std::erase_if(styles, [&](const auto &style) {
            return style.target.sameMatch(target);
        });
        ChatMessageStyle style{
            .target = target,
            .fontFamily = this->customFont_->isChecked()
                              ? this->fonts_->currentFont().family()
                              : QString{},
            .textColor = this->textColor_,
            .accent = this->accent_,
            .textScale = this->scale_->value(),
            .spacing = this->spacing_->value(),
            .stillEmotes = this->still_->isChecked(),
            .playAlert = this->alert_->isChecked(),
        };
        if (!remove && style.hasAppearance())
        {
            if (styles.size() >= MAX_CHAT_MESSAGE_STYLES)
            {
                this->sample_->setText(QStringLiteral(
                    "Remove a saved style to add another to this split."));
                return;
            }
            styles.push_back(std::move(style));
        }
        view.setMessageStyles(std::move(styles));
        getApp()->getWindows()->queueSave();
        this->accept();
    }

    Split &split_;
    std::vector<ChatStyleTarget> targets_;
    QComboBox *match_{};
    QCheckBox *customFont_{};
    QFontComboBox *fonts_{};
    QSpinBox *scale_{};
    QSpinBox *spacing_{};
    QCheckBox *still_{};
    QCheckBox *alert_{};
    QPushButton *textColorButton_{};
    QPushButton *accentButton_{};
    QPushButton *remove_{};
    QLabel *sample_{};
    QColor textColor_;
    QColor accent_;
};

}  // namespace

void showChatMessageStyleEditor(Split &split,
                                std::shared_ptr<const Message> sample,
                                const QString &sourceName)
{
    (new Editor(split, sample, sourceName))->open();
}

}  // namespace chatterino
