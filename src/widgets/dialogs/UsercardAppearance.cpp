// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/UsercardAppearance.hpp"

#include "common/Literals.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Settings.hpp"
#include "widgets/layout/FlowLayout.hpp"

#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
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
constexpr int MIN_AVATAR_SIZE = 52;
constexpr int MAX_AVATAR_SIZE = 112;
constexpr int MIN_BADGE_SIZE = 75;
constexpr int MAX_BADGE_SIZE = 150;
constexpr auto MAX_PROFILE_STYLES = 1000;
constexpr auto LOOK_PREFIX = u"MuggyRino Card v1\n";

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
    ColorField{"accentColor", "Header accent", &UsercardAppearance::accentColor},
};

QStringSetting &appearanceSetting()
{
    static QStringSetting setting{"/muggyrino/usercard/appearance", {}};
    return setting;
}

QStringSetting &profileStylesSetting()
{
    static QStringSetting setting{"/muggyrino/usercard/profileStyles", {}};
    return setting;
}

const QJsonObject &profileStyles()
{
    static QString previous;
    static QJsonObject parsed;
    const auto raw = profileStylesSetting().getValue();
    if (raw != previous)
    {
        previous = raw;
        parsed = raw.size() <= 1024 * 1024
                     ? QJsonDocument::fromJson(raw.toUtf8()).object()
                     : QJsonObject{};
    }
    return parsed;
}

void saveLook(const QString &profile, const UsercardAppearance &appearance)
{
    if (profile.isEmpty())
    {
        appearanceSetting().setValue(appearance.toJson());
        return;
    }
    auto styles = profileStyles();
    if (appearance == getUsercardAppearance())
    {
        styles.remove(profile);
    }
    else
    {
        styles.insert(profile, appearance.toJson());
    }
    profileStylesSetting().setValue(QString::fromUtf8(
        QJsonDocument(styles).toJson(QJsonDocument::Compact)));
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

    AppearanceEditor(QWidget *card, Preview preview, QString profile)
        : QDialog(card)
        , preview_(std::move(preview))
        , profile_(std::move(profile))
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setWindowTitle(u"Card appearance"_s);
        this->resize(464, 525);

        auto *layout = new QVBoxLayout(this);
        auto *description = new QLabel(
            u"Preview your changes here. Save a look for this person or use it across MuggyRino."_s,
            this);
        description->setWordWrap(true);
        layout->addWidget(description);

        auto *scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto *fields = new QWidget(scroll);
        auto *form = new QFormLayout(fields);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        scroll->setWidget(fields);
        layout->addWidget(scroll, 1);

        this->scope_ = new QComboBox(fields);
        this->scope_->setAccessibleName(u"Apply look to"_s);
        this->scope_->addItem(u"All profile cards"_s, QString{});
        if (!this->profile_.isEmpty())
        {
            this->scope_->addItem(u"This person"_s, this->profile_);
            this->scope_->setCurrentIndex(1);
        }
        form->addRow(u"Apply look to"_s, this->scope_);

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

        this->avatarSize_ = new QSpinBox(this);
        this->avatarSize_->setAccessibleName(u"Avatar size"_s);
        this->avatarSize_->setRange(MIN_AVATAR_SIZE, MAX_AVATAR_SIZE);
        this->avatarSize_->setSuffix(u" px"_s);
        form->addRow(u"Avatar size"_s, this->avatarSize_);
        this->badgeSize_ = new QSpinBox(this);
        this->badgeSize_->setAccessibleName(u"Profile badge size"_s);
        this->badgeSize_->setRange(MIN_BADGE_SIZE, MAX_BADGE_SIZE);
        this->badgeSize_->setSuffix(u"%"_s);
        form->addRow(u"Profile badge size"_s, this->badgeSize_);
        this->boldName_ = new QCheckBox(u"Bold username"_s, this);
        form->addRow(this->boldName_);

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
        reset->setToolTip(u"Preview the inherited look or original defaults"_s);
        reset->setAutoDefault(false);
        auto *tools = new FlowLayout(FlowLayout::Options{0, 8, 6});
        auto *copy = new QPushButton(u"Copy look"_s, this);
        auto *paste = new QPushButton(u"Paste look"_s, this);
        copy->setAutoDefault(false);
        paste->setAutoDefault(false);
        tools->addWidget(reset);
        tools->addWidget(copy);
        tools->addWidget(paste);
        layout->addLayout(tools);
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
        connect(this->avatarSize_, &QSpinBox::valueChanged, this, changed);
        connect(this->badgeSize_, &QSpinBox::valueChanged, this, changed);
        connect(this->boldName_, &QCheckBox::toggled, this, changed);
        connect(this->scope_, &QComboBox::currentIndexChanged, this, [this] {
            this->populate(getUsercardAppearance(this->scopeKey()));
        });
        connect(reset, &QPushButton::clicked, this, [this] {
            this->populate(this->scopeKey().isEmpty() ? UsercardAppearance{}
                                                      : getUsercardAppearance());
        });
        connect(copy, &QPushButton::clicked, this, [this] {
            if (const auto appearance = this->readControls())
            {
                QGuiApplication::clipboard()->setText(
                    QStringView(LOOK_PREFIX).toString() + appearance->toJson());
                this->status_->setText(u"Look copied. It contains appearance settings only."_s);
            }
        });
        connect(paste, &QPushButton::clicked, this, [this] {
            const auto text = QGuiApplication::clipboard()->text().trimmed();
            const auto prefix = QStringView(LOOK_PREFIX);
            if (text.size() <= 2048 && text.startsWith(prefix))
            {
                const auto data = text.sliced(prefix.size());
                if (QJsonDocument::fromJson(data.toUtf8()).isObject())
                {
                    this->populate(UsercardAppearance::fromJson(data));
                    this->status_->setText(u"Look ready to preview. Save to keep it."_s);
                    return;
                }
            }
            this->status_->setText(u"Copy a MuggyRino card look, then paste it here."_s);
        });
        connect(buttons, &QDialogButtonBox::accepted, this, [this] {
            const auto appearance = this->readControls();
            if (!appearance || !getSettings()->isSaveEnabled())
            {
                return;
            }
            const auto key = this->scopeKey();
            if (!key.isEmpty() && !profileStyles().contains(key) &&
                profileStyles().size() >= MAX_PROFILE_STYLES)
            {
                this->status_->setText(u"This profile has room for 1,000 individual looks. Reset one to inherit your all-card look."_s);
                return;
            }
            saveLook(key, *appearance);
            getSettings()->requestSave();
            this->accept();
        });
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(this, &QDialog::finished, card, [preview = this->preview_] {
            preview(std::nullopt);
        });
        this->populate(getUsercardAppearance(this->scopeKey()));
    }

private:
    QString scopeKey() const
    {
        return this->scope_->currentData().toString();
    }

    void populate(const UsercardAppearance &appearance)
    {
        const QSignalBlocker themeBlock(this->useThemeFont_);
        const QSignalBlocker fontBlock(this->family_);
        const QSignalBlocker nameSizeBlock(this->usernameSize_);
        const QSignalBlocker detailSizeBlock(this->detailSize_);
        const QSignalBlocker avatarBlock(this->avatarSize_);
        const QSignalBlocker badgeBlock(this->badgeSize_);
        const QSignalBlocker boldBlock(this->boldName_);
        this->useThemeFont_->setChecked(appearance.family.isEmpty());
        this->family_->setCurrentFont(appearance.family.isEmpty()
                                          ? this->parentWidget()->font()
                                          : QFont(appearance.family));
        this->usernameSize_->setValue(appearance.usernameSize);
        this->detailSize_->setCurrentIndex(
            this->detailSize_->findData(appearance.detailSize));
        this->avatarSize_->setValue(appearance.avatarSize);
        this->badgeSize_->setValue(appearance.badgeSize);
        this->boldName_->setChecked(appearance.boldName);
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
        result.avatarSize = this->avatarSize_->value();
        result.badgeSize = this->badgeSize_->value();
        result.boldName = this->boldName_->isChecked();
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
    QString profile_;
    QComboBox *scope_{};
    QCheckBox *useThemeFont_{};
    QFontComboBox *family_{};
    QSpinBox *usernameSize_{};
    QComboBox *detailSize_{};
    QSpinBox *avatarSize_{};
    QSpinBox *badgeSize_{};
    QCheckBox *boldName_{};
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
    appearance.avatarSize =
        std::clamp(object.value("avatarSize").toInt(appearance.avatarSize),
                   MIN_AVATAR_SIZE, MAX_AVATAR_SIZE);
    appearance.badgeSize =
        std::clamp(object.value("badgeSize").toInt(appearance.badgeSize),
                   MIN_BADGE_SIZE, MAX_BADGE_SIZE);
    appearance.boldName = object.value("boldName").toBool(appearance.boldName);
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
                       {"detailSize", this->detailSize},
                       {"avatarSize", this->avatarSize},
                       {"badgeSize", this->badgeSize},
                       {"boldName", this->boldName}};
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

UsercardAppearance getUsercardAppearance(const QString &profile)
{
    if (!profile.isEmpty())
    {
        const auto custom = profileStyles().value(profile).toString();
        if (!custom.isEmpty())
        {
            return UsercardAppearance::fromJson(custom);
        }
    }
    return UsercardAppearance::fromJson(appearanceSetting().getValue());
}

void connectUsercardAppearanceChanges(pajlada::Signals::SignalHolder &holder,
                                      std::function<void()> callback)
{
    appearanceSetting().connect(callback, holder, false);
    profileStylesSetting().connect(std::move(callback), holder, false);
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
    std::function<void(std::optional<UsercardAppearance>)> preview,
    const QString &profile)
{
    auto *editor = new AppearanceEditor(card, std::move(preview), profile);
    editor->open();
    return editor;
}

}  // namespace chatterino
