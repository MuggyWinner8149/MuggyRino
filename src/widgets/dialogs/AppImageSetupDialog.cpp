// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/AppImageSetupDialog.hpp"

#include "util/AppImageLauncher.hpp"

#include <QDialogButtonBox>
#include <QFile>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace chatterino {
namespace {

class InstallerBanner final : public QWidget
{
public:
    explicit InstallerBanner(QWidget *parent)
        : QWidget(parent)
    {
        this->setFixedHeight(112);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        QPainterPath shape;
        shape.addRoundedRect(this->rect(), 12, 12);
        painter.setClipPath(shape);
        painter.fillRect(this->rect(), QColor(18, 22, 32));
        if (!this->banner_.isNull())
        {
            const qreal scale =
                qMax(qreal(this->width()) / this->banner_.width(),
                     qreal(this->height()) / this->banner_.height());
            const QRectF target(
                0, (this->height() - this->banner_.height() * scale) / 2,
                this->banner_.width() * scale, this->banner_.height() * scale);
            painter.drawPixmap(target, this->banner_, this->banner_.rect());
        }
    }

private:
    const QPixmap banner_{QStringLiteral(":/installer/banner.png")};
};

QLabel *plainLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

}  // namespace

AppImageSetupDialog::AppImageSetupDialog(const QString &image,
                                         const QString &dataDirectory,
                                         QWidget *parent)
    : QDialog(parent)
{
    this->setWindowTitle(QStringLiteral("MuggyRino setup"));
    this->setMinimumWidth(315);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 14);
    layout->setSpacing(12);
    layout->addWidget(new InstallerBanner(this));

    auto *heading = plainLabel(QStringLiteral("Set up MuggyRino"), this);
    auto font = heading->font();
    font.setBold(true);
    font.setPointSizeF(qMax(15.0, font.pointSizeF() * 1.35));
    heading->setFont(font);
    layout->addWidget(heading);
    layout->addWidget(plainLabel(
        QStringLiteral(
            "Add MuggyRino to your app menu or continue straight to chat."),
        this));
    layout->addWidget(plainLabel(
        QStringLiteral(
            "The launcher opens this AppImage from its current folder."),
        this));

    auto *status = plainLabel({}, this);
    status->setObjectName(QStringLiteral("appImageSetupStatus"));
    status->hide();
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(this);
    auto *continueButton = buttons->addButton(
        QStringLiteral("Continue to chat"), QDialogButtonBox::RejectRole);
    continueButton->setDefault(true);
    auto *addButton = buttons->addButton(QStringLiteral("Add to app menu"),
                                         QDialogButtonBox::ActionRole);
    addButton->setObjectName(QStringLiteral("addAppImageLauncher"));
    addButton->setAutoDefault(false);
    layout->addWidget(buttons);

    using enum appimage::LauncherStatus;
    const auto launcher = appimage::launcherStatus(image, dataDirectory);
    if (launcher == Moved)
    {
        status->setText(QStringLiteral(
            "The MuggyRino shortcut points to its previous folder."));
        status->show();
        addButton->setText(QStringLiteral("Repair shortcut"));
    }
    else if (launcher == Current)
    {
        status->setText(QStringLiteral("MuggyRino is ready in your app menu."));
        status->show();
        addButton->setEnabled(false);
    }

    connect(continueButton, &QPushButton::clicked, this, &QDialog::accept);
    connect(addButton, &QPushButton::clicked, this,
            [image, dataDirectory, status, addButton, launcher] {
                QFile artwork(QStringLiteral(":/icon.png"));
                const auto icon = artwork.open(QIODevice::ReadOnly)
                                      ? artwork.readAll()
                                      : QByteArray{};
                const auto result = launcher == appimage::LauncherStatus::Moved
                                        ? appimage::repairLauncher(image, dataDirectory)
                                        : appimage::addLauncher(image, dataDirectory, icon);
                switch (result)
                {
                    case appimage::LauncherResult::Added:
                    case appimage::LauncherResult::AlreadyAdded:
                        status->setText(QStringLiteral(
                            "MuggyRino is ready in your app menu."));
                        addButton->setEnabled(false);
                        break;
                    case appimage::LauncherResult::Conflict:
                        status->setText(QStringLiteral(
                            "Another MuggyRino shortcut is already in your app menu. "
                            "You can continue to chat from this copy."));
                        break;
                    case appimage::LauncherResult::Failed:
                        status->setText(QStringLiteral(
                            "Could not add MuggyRino to the app menu. You can "
                            "still continue to chat."));
                        break;
                }
                status->show();
            });
    this->resize(480, this->sizeHint().height());
}

void showAppImageSetup(QWidget *parent)
{
    const auto image = appimage::runningImage();
    if (image.isEmpty())
    {
        return;
    }
    auto *dialog = new AppImageSetupDialog(
        image,
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation),
        parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

}  // namespace chatterino
