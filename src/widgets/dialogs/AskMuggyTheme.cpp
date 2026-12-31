// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/AskMuggyTheme.hpp"

#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/ThemeCustomization.hpp"
#include "util/Expected.hpp"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImageReader>
#include <QJsonDocument>
#include <QLabel>
#include <QPushButton>
#include <QSaveFile>
#include <QtConcurrent>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <array>

namespace chatterino {
namespace {

using namespace Qt::StringLiterals;

QColor mix(const QColor &base, const QColor &accent, int strength)
{
    return QColor(
        (base.red() * (100 - strength) + accent.red() * strength) / 100,
        (base.green() * (100 - strength) + accent.green() * strength) / 100,
        (base.blue() * (100 - strength) + accent.blue() * strength) / 100);
}

ExpectedStr<ThemeCustomizationProfile> paletteFor(const QString &path)
{
    const QFileInfo file(path);
    if (!file.isFile() || file.size() > 16 * 1024 * 1024)
    {
        return makeUnexpected(u"Choose a local image under 16 MB."_s);
    }

    QImageReader reader(path);
    reader.setDecideFormatFromContent(true);
    const auto format = reader.format();
    if (format != "png" && format != "jpeg" && format != "jpg" &&
        format != "webp")
    {
        return makeUnexpected(u"Choose a PNG, JPEG, or WebP image."_s);
    }
    const auto size = reader.size();
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0 ||
        qint64(size.width()) * size.height() > 16 * 1024 * 1024)
    {
        return makeUnexpected(
            u"This image has too many pixels. Choose a smaller copy."_s);
    }
    reader.setScaledSize(
        size.scaled(48, 48, Qt::KeepAspectRatio).expandedTo({1, 1}));
    const auto image = reader.read();
    if (image.isNull())
    {
        return makeUnexpected(u"Could not open the image. Try another file."_s);
    }

    struct Bin {
        int weight{};
        int red{};
        int green{};
        int blue{};
        int count{};
    };
    std::array<Bin, 12> hues{};
    for (int y = 0; y < image.height(); ++y)
    {
        for (int x = 0; x < image.width(); ++x)
        {
            const auto color = image.pixelColor(x, y);
            if (color.alpha() < 150 || color.hsvHue() < 0 ||
                color.hsvSaturation() < 44 || color.value() < 52)
            {
                continue;
            }
            auto &bin = hues.at(static_cast<size_t>(color.hsvHue() / 30));
            bin.weight += color.hsvSaturation();
            bin.red += color.red();
            bin.green += color.green();
            bin.blue += color.blue();
            ++bin.count;
        }
    }

    ThemeCustomizationProfile profile;
    profile.name = file.completeBaseName().trimmed().left(36) + u" palette"_s;
    const auto &best = *std::ranges::max_element(hues, {}, &Bin::weight);
    const auto picked =
        best.count > 0 ? QColor(best.red / best.count, best.green / best.count,
                                best.blue / best.count)
                       : profile.accent;
    profile.background = mix(QColor(u"#14161c"_s), picked, 9);
    profile.chatBackground = mix(QColor(u"#181b22"_s), picked, 7);
    profile.surface = mix(QColor(u"#232733"_s), picked, 11);
    profile.raisedSurface = mix(QColor(u"#303642"_s), picked, 13);
    profile.accent = picked;
    for (int i = 0; i < 8 && colorContrastRatio(profile.accent,
                                                profile.chatBackground) < 4.5;
         ++i)
    {
        profile.accent = mix(profile.accent, QColor(Qt::white), 16);
    }
    profile.text = QColor(u"#f1f3fa"_s);
    profile.chatText = profile.text;
    profile.mutedText = QColor(u"#b7c0d0"_s);
    return profile;
}

}  // namespace

void showAskMuggyTheme(QWidget *parent)
{
    const auto path = QFileDialog::getOpenFileName(
        parent, u"Choose a theme reference image"_s, {},
        u"Images (*.png *.jpg *.jpeg *.webp)"_s);
    if (path.isEmpty())
    {
        return;
    }

    auto *dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(u"Theme from image"_s);
    auto *layout = new QVBoxLayout(dialog);
    auto *status =
        new QLabel(u"Reading colors from the image locally…"_s, dialog);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *preview = new QLabel(dialog);
    preview->setWordWrap(true);
    preview->setMinimumHeight(95);
    layout->addWidget(preview);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    auto *apply = buttons->addButton(u"Save and apply theme"_s,
                                     QDialogButtonBox::ActionRole);
    auto *undo = buttons->addButton(u"Restore previous theme"_s,
                                    QDialogButtonBox::ActionRole);
    apply->setEnabled(false);
    undo->setEnabled(false);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog,
                     &QDialog::close);

    auto *watcher =
        new QFutureWatcher<ExpectedStr<ThemeCustomizationProfile>>(dialog);
    QObject::connect(
        watcher,
        &QFutureWatcher<ExpectedStr<ThemeCustomizationProfile>>::finished,
        dialog, [watcher, dialog, status, preview, apply, undo] {
            auto palette = watcher->result();
            if (!palette)
            {
                status->setText(palette.error());
                return;
            }
            const auto background = palette->chatBackground.name();
            const auto foreground = palette->chatText.name();
            const auto accent = palette->accent.name();
            preview->setText(
                u"<p style='background-color:%1;color:%2;padding:10px'><b style='color:%3'>viewer</b> That color works in chat.<br>Background %1 · Text %2 · Accent %3</p>"_s
                    .arg(background, foreground, accent));
            status->setText(
                u"Review the palette before applying it to your app."_s);
            apply->setEnabled(getSettings()->isSaveEnabled());
            QObject::connect(
                apply, &QPushButton::clicked, dialog,
                [dialog, status, palette = *palette, apply, undo] {
                    const auto directory =
                        QFileInfo(getTheme()->themesDirectory());
                    if (!getSettings()->isSaveEnabled() ||
                        directory.isSymLink() || !directory.isDir())
                    {
                        status->setText(
                            u"This profile cannot save a custom theme."_s);
                        return;
                    }
                    const auto key =
                        u"ask-muggy-palette-"_s +
                        QUuid::createUuid().toString(QUuid::Id128) + u".json"_s;
                    QSaveFile file(
                        QDir(directory.canonicalFilePath()).filePath(key));
                    file.setDirectWriteFallback(false);
                    const auto theme =
                        QJsonDocument(buildCustomizedTheme(palette))
                            .toJson(QJsonDocument::Indented);
                    if (!file.open(QIODevice::WriteOnly) ||
                        file.write(theme) != theme.size() || !file.commit())
                    {
                        status->setText(
                            u"Could not save the palette. Your current theme is still selected."_s);
                        return;
                    }

                    auto *themes = getTheme();
                    const auto previous = themes->themeName.getValue();
                    themes->reloadAvailableThemes();
                    themes->selectTheme(key);
                    getSettings()->requestSave();
                    apply->setEnabled(false);
                    undo->setEnabled(true);
                    status->setText(u"Saved and applied the image palette."_s);
                    QObject::connect(
                        undo, &QPushButton::clicked, dialog,
                        [status, undo, key, previous] {
                            auto *themes = getTheme();
                            if (themes->themeName.getValue() != key)
                            {
                                status->setText(
                                    u"The theme changed after applying this palette. The newer choice was kept."_s);
                                return;
                            }
                            themes->selectTheme(previous);
                            getSettings()->requestSave();
                            undo->setEnabled(false);
                            status->setText(
                                u"Restored the previous theme. The palette is still available in Customization."_s);
                        });
                });
        });
    watcher->setFuture(QtConcurrent::run(paletteFor, path));
    dialog->resize(410, 265);
    dialog->show();
}

}  // namespace chatterino
