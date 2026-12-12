// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/UsercardAppearance.hpp"

#include "common/Literals.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Settings.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace {

using namespace chatterino;
using namespace chatterino::literals;

constexpr int MIN_USERNAME_SIZE = 10;
constexpr int MAX_USERNAME_SIZE = 30;
constexpr int MIN_DETAIL_SIZE = 8;
constexpr int MAX_DETAIL_SIZE = 22;

struct ColorField {
    const char *key;
    const char *label;
    QColor UsercardAppearance::*member;
};

constexpr std::array COLOR_FIELDS{
    ColorField{"usernameColor", "Username color",
               &UsercardAppearance::usernameColor},
    ColorField{"detailColor", "Details color",
               &UsercardAppearance::detailColor},
    ColorField{"followingColor", "Following color",
               &UsercardAppearance::followingColor},
    ColorField{"subscriberColor", "Subscription color",
               &UsercardAppearance::subscriberColor},
};

QStringSetting &appearanceSetting()
{
    static QStringSetting setting{"/muggyrino/usercard/appearance", {}};
    return setting;
}

QColor opaqueColor(QColor color)
{
    if (color.isValid())
    {
        color.setAlpha(255);
    }
    return color;
}

std::optional<QColor> readColor(const QString &value)
{
    const auto text = value.trimmed();
    if (text.isEmpty())
    {
        return QColor{};
    }
    const QColor color(text);
    if (!color.isValid() || !text.startsWith(u'#') || text.size() != 7)
    {
        return std::nullopt;
    }
    return color;
}

qreal luminance(const QColor &color)
{
    const auto channel = [](qreal value) {
        return value <= 0.04045 ? value / 12.92
                                : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF()) +
           0.0722 * channel(color.blueF());
}

qreal contrast(const QColor &first, const QColor &second)
{
    const auto a = luminance(first);
    const auto b = luminance(second);
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

class AppearanceEditor final : public QDialog
{
public:
    using Preview = std::function<void(std::optional<UsercardAppearance>)>;

    AppearanceEditor(QWidget *card, Preview preview)
        : QDialog(card)
        , preview_(std::move(preview))
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setWindowTitle(u"Card appearance"_s);
        this->resize(430, 426);

        auto *layout = new QVBoxLayout(this);
        auto *description = new QLabel(
            u"Changes preview on this card. Save to use them on profile cards."_s,
            this);
        description->setWordWrap(true);
        layout->addWidget(description);

        auto *form = new QFormLayout;
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        layout->addLayout(form);

        this->useThemeFont_ = new QCheckBox(u"Use theme font"_s, this);
        form->addRow(this->useThemeFont_);
        this->family_ = new QFontComboBox(this);
        this->family_->setAccessibleName(u"Card font"_s);
        this->family_->setSizeAdjustPolicy(
            QComboBox::AdjustToMinimumContentsLengthWithIcon);
        this->family_->setMinimumContentsLength(12);
        form->addRow(u"Card font"_s, this->family_);

        this->usernameSize_ = new QSpinBox(this);
        this->usernameSize_->setRange(MIN_USERNAME_SIZE, MAX_USERNAME_SIZE);
        this->usernameSize_->setSuffix(u" pt"_s);
        this->usernameSize_->setAccessibleName(u"Username size"_s);
        form->addRow(u"Username size"_s, this->usernameSize_);

        this->detailSize_ = new QComboBox(this);
        this->detailSize_->setAccessibleName(u"Details size"_s);
        this->detailSize_->addItem(u"Theme size"_s, 0);
        for (int size = MIN_DETAIL_SIZE; size <= MAX_DETAIL_SIZE; ++size)
        {
            this->detailSize_->addItem(u"%1 pt"_s.arg(size), size);
        }
        form->addRow(u"Details size"_s, this->detailSize_);

        for (std::size_t i = 0; i < COLOR_FIELDS.size(); ++i)
        {
            auto *row = new QHBoxLayout;
            auto *edit = new QLineEdit(this);
            edit->setPlaceholderText(u"Theme color"_s);
            edit->setAccessibleName(QString::fromLatin1(COLOR_FIELDS[i].label));
            edit->setMaxLength(7);
            edit->setClearButtonEnabled(true);
            auto *pick = new QPushButton(u"Choose…"_s, this);
            pick->setAccessibleName(
                u"Choose %1"_s.arg(QString::fromLatin1(COLOR_FIELDS[i].label)));
            pick->setAutoDefault(false);
            row->addWidget(edit, 1);
            row->addWidget(pick);
            form->addRow(QString::fromLatin1(COLOR_FIELDS[i].label), row);
            this->colors_[i] = edit;
            connect(edit, &QLineEdit::textChanged, this, [this] {
                this->updatePreview();
            });
            connect(pick, &QPushButton::clicked, this, [this, edit] {
                auto *picker = new QColorDialog(this);
                picker->setAttribute(Qt::WA_DeleteOnClose);
                picker->setOption(QColorDialog::DontUseNativeDialog);
                const auto color = readColor(edit->text());
                picker->setCurrentColor(
                    color && color->isValid()
                        ? *color
                        : this->palette().windowText().color());
                connect(picker, &QColorDialog::colorSelected, edit,
                        [edit](const QColor &selected) {
                            if (selected.isValid())
                            {
                                edit->setText(selected.name());
                            }
                        });
                picker->open();
            });
        }

        this->status_ = new QLabel(this);
        this->status_->setWordWrap(true);
        this->status_->setTextFormat(Qt::PlainText);
        layout->addWidget(this->status_);
        auto *reset = new QPushButton(u"Reset"_s, this);
        reset->setObjectName(u"UsercardAppearanceReset"_s);
        reset->setToolTip(
            u"Restore the default card font, sizes, and colors"_s);
        reset->setAutoDefault(false);
        layout->addWidget(reset, 0, Qt::AlignLeft);
        auto *buttons = new QDialogButtonBox(
            QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
        this->save_ = buttons->button(QDialogButtonBox::Save);
        layout->addWidget(buttons);

        const auto changed = [this] {
            this->updatePreview();
        };
        connect(this->useThemeFont_, &QCheckBox::toggled, this, changed);
        connect(this->family_, &QFontComboBox::currentFontChanged, this,
                changed);
        connect(this->usernameSize_, &QSpinBox::valueChanged, this, changed);
        connect(this->detailSize_, &QComboBox::currentIndexChanged, this,
                changed);
        connect(reset, &QPushButton::clicked, this, [this] {
            this->populate({});
        });
        connect(buttons, &QDialogButtonBox::accepted, this, [this] {
            const auto appearance = this->readControls();
            if (!appearance || !getSettings()->isSaveEnabled())
            {
                return;
            }
            appearanceSetting().setValue(appearance->toJson());
            getSettings()->requestSave();
            this->accept();
        });
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(this, &QDialog::finished, card, [preview = this->preview_] {
            preview(std::nullopt);
        });
        this->populate(getUsercardAppearance());
    }

private:
    void populate(const UsercardAppearance &appearance)
    {
        const QSignalBlocker themeBlock(this->useThemeFont_);
        const QSignalBlocker fontBlock(this->family_);
        const QSignalBlocker nameSizeBlock(this->usernameSize_);
        const QSignalBlocker detailSizeBlock(this->detailSize_);
        this->useThemeFont_->setChecked(appearance.family.isEmpty());
        this->family_->setCurrentFont(appearance.family.isEmpty()
                                          ? this->parentWidget()->font()
                                          : QFont(appearance.family));
        this->usernameSize_->setValue(appearance.usernameSize);
        this->detailSize_->setCurrentIndex(
            this->detailSize_->findData(appearance.detailSize));
        for (std::size_t i = 0; i < this->colors_.size(); ++i)
        {
            const QSignalBlocker block(this->colors_[i]);
            const auto &color = appearance.*COLOR_FIELDS[i].member;
            this->colors_[i]->setText(color.isValid() ? color.name()
                                                      : QString{});
        }
        this->updatePreview();
    }

    std::optional<UsercardAppearance> readControls() const
    {
        UsercardAppearance result;
        if (!this->useThemeFont_->isChecked())
        {
            result.family = this->family_->currentFont().family();
        }
        result.usernameSize = this->usernameSize_->value();
        result.detailSize = this->detailSize_->currentData().toInt();
        for (std::size_t i = 0; i < this->colors_.size(); ++i)
        {
            const auto color = readColor(this->colors_[i]->text());
            if (!color)
            {
                return std::nullopt;
            }
            result.*COLOR_FIELDS[i].member = *color;
        }
        return result;
    }

    void updatePreview()
    {
        this->family_->setEnabled(!this->useThemeFont_->isChecked());
        const auto appearance = this->readControls();
        this->save_->setEnabled(appearance.has_value() &&
                                getSettings()->isSaveEnabled());
        if (!appearance)
        {
            this->status_->setText(
                u"Enter a color such as #8A2BE2, or leave the field blank for the theme color."_s);
            return;
        }
        this->status_->setText(
            getSettings()->isSaveEnabled()
                ? u"Colors with low contrast use the theme text color."_s
                : u"Settings cannot be saved in this session."_s);
        this->preview_(*appearance);
    }

    Preview preview_;
    QCheckBox *useThemeFont_{};
    QFontComboBox *family_{};
    QSpinBox *usernameSize_{};
    QComboBox *detailSize_{};
    std::array<QLineEdit *, COLOR_FIELDS.size()> colors_{};
    QLabel *status_{};
    QPushButton *save_{};
};

}  // namespace

namespace chatterino {

UsercardAppearance UsercardAppearance::fromJson(const QString &data)
{
    UsercardAppearance appearance;
    const auto object = QJsonDocument::fromJson(data.toUtf8()).object();
    const auto family = object.value("family").toString().trimmed();
    if (family.size() <= 128)
    {
        appearance.family = family;
    }
    appearance.usernameSize =
        std::clamp(object.value("usernameSize").toInt(appearance.usernameSize),
                   MIN_USERNAME_SIZE, MAX_USERNAME_SIZE);
    const auto details = object.value("detailSize").toInt(appearance.detailSize);
    appearance.detailSize =
        details == 0 ? 0
                     : std::clamp(details, MIN_DETAIL_SIZE, MAX_DETAIL_SIZE);
    for (const auto &field : COLOR_FIELDS)
    {
        appearance.*field.member =
            readColor(object.value(QLatin1String(field.key)).toString())
                .value_or(QColor{});
    }
    return appearance;
}

QString UsercardAppearance::toJson() const
{
    QJsonObject object{{"family", this->family},
                       {"usernameSize", this->usernameSize},
                       {"detailSize", this->detailSize}};
    for (const auto &field : COLOR_FIELDS)
    {
        const auto &color = this->*field.member;
        if (color.isValid())
        {
            object.insert(QLatin1String(field.key), color.name());
        }
    }
    return QString::fromUtf8(
        QJsonDocument(object).toJson(QJsonDocument::Compact));
}

UsercardAppearance getUsercardAppearance()
{
    return UsercardAppearance::fromJson(appearanceSetting().getValue());
}

void connectUsercardAppearanceChanges(pajlada::Signals::SignalHolder &holder,
                                      std::function<void()> callback)
{
    appearanceSetting().connect(std::move(callback), holder, false);
}

QFont usercardFont(const UsercardAppearance &appearance, QFont base,
                   int pointSize, float scale)
{
    if (appearance.family.isEmpty() && pointSize == 0)
    {
        return base;
    }
    if (!appearance.family.isEmpty())
    {
        base.setFamily(appearance.family);
        base.setStyleName({});
    }
    if (pointSize > 0)
    {
        base.setPointSizeF(std::max<qreal>(1, pointSize * scale));
    }
    return makeResolvedFont(base, base.weight());
}

QColor usercardTextColor(const QColor &choice, const QColor &themeText,
                         const QColor &background)
{
    if (!choice.isValid() || !background.isValid() ||
        contrast(choice, background) < 4.5)
    {
        return themeText;
    }
    return opaqueColor(choice);
}

QDialog *openUsercardAppearanceEditor(
    QWidget *card,
    std::function<void(std::optional<UsercardAppearance>)> preview)
{
    auto *editor = new AppearanceEditor(card, std::move(preview));
    editor->open();
    return editor;
}

}  // namespace chatterino
