// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/MuggyRinoReleaseCheck.hpp"

#include "singletons/MuggyRinoUpdater.hpp"
#include "util/MuggyRinoAttestationCheck.hpp"

#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace chatterino {
namespace {

class ReleaseCheck final : public QDialog
{
public:
    explicit ReleaseCheck(QWidget *parent)
        : QDialog(parent)
        , repository_(muggyRinoReleaseRepository().isEmpty()
                          ? QStringLiteral("MuggyWinner8149/MuggyRino")
                          : muggyRinoReleaseRepository())
    {
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setWindowTitle(QStringLiteral("Verify MuggyRino installer"));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 14);
        layout->setSpacing(10);

        auto *heading = this->label(QStringLiteral("Check an installer’s origin"));
        auto font = heading->font();
        font.setBold(true);
        font.setPointSizeF(font.pointSizeF() + 4);
        heading->setFont(font);
        layout->addWidget(heading);
        layout->addWidget(this->label(QStringLiteral(
            "Choose a downloaded MuggyRino package to check it against a signed GitHub release build record.")));

        this->choose_ = new QPushButton(QStringLiteral("Choose installer…"), this);
        this->choose_->setAutoDefault(false);
        layout->addWidget(this->choose_);

        this->file_ = this->label({});
        this->file_->hide();
        this->file_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(this->file_);
        this->status_ = this->label({});
        this->status_->setObjectName(QStringLiteral("installerVerificationStatus"));
        layout->addWidget(this->status_);

        this->progress_ = new QProgressBar(this);
        this->progress_->setRange(0, 0);
        this->progress_->setAccessibleName(QStringLiteral("Checking the signed build record"));
        this->progress_->hide();
        layout->addWidget(this->progress_);

        this->installCli_ = new QPushButton(QStringLiteral("Get GitHub CLI…"), this);
        this->installCli_->setAutoDefault(false);
        layout->addWidget(this->installCli_);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        buttons->button(QDialogButtonBox::Close)->setDefault(true);
        layout->addWidget(buttons);

        QObject::connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        QObject::connect(this->installCli_, &QPushButton::clicked, this, [] {
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://cli.github.com/")));
        });
        QObject::connect(this->choose_, &QPushButton::clicked, this, [this] {
            this->chooseInstaller();
        });

        const bool available = MuggyRinoAttestationCheck::verifierAvailable();
        this->installCli_->setVisible(!available);
        this->status_->setText(
            available ? QStringLiteral("Ready to verify a package.")
                      : QStringLiteral("Install GitHub CLI to check signed build records, then choose the installer here."));
        this->resize(460, this->sizeHint().height());
    }

private:
    QLabel *label(const QString &text)
    {
        auto *item = new QLabel(text, this);
        item->setTextFormat(Qt::PlainText);
        item->setWordWrap(true);
        item->setMinimumWidth(0);
        return item;
    }

    void setBusy(bool busy)
    {
        this->choose_->setEnabled(!busy);
        this->progress_->setVisible(busy);
    }

    void chooseInstaller()
    {
        if (!MuggyRinoAttestationCheck::verifierAvailable())
        {
            this->installCli_->show();
            this->status_->setText(QStringLiteral(
                "Install GitHub CLI first, then choose the installer again."));
            return;
        }
        this->installCli_->hide();
        const auto selected = QFileDialog::getOpenFileName(
            this, QStringLiteral("Choose MuggyRino installer"),
            QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),
            QStringLiteral("MuggyRino packages (*.dmg *.exe *.zip *.AppImage);;All files (*)"));
        if (selected.isEmpty())
        {
            return;
        }
        const QFileInfo file(selected);
        const auto path = file.canonicalFilePath();
        if (path.isEmpty() || !file.isFile() || !file.isReadable())
        {
            this->status_->setText(QStringLiteral("Choose a readable package file."));
            return;
        }
        this->file_->setText(file.fileName());
        this->file_->show();
        this->status_->setText(QStringLiteral("Checking the signed build record…"));
        this->setBusy(true);
        this->checker_.start(path, this->repository_, {},
                             [this](MuggyRinoAttestationCheck::Result result) {
            this->setBusy(false);
            this->status_->setText(
                result.outcome == MuggyRinoAttestationCheck::Outcome::Verified
                    ? QStringLiteral("Verified · This installer matches the signed MuggyRino %1 release build.")
                          .arg(result.version)
                    : result.message);
        });
    }

    const QString repository_;
    MuggyRinoAttestationCheck checker_;
    QLabel *file_ = nullptr;
    QLabel *status_ = nullptr;
    QProgressBar *progress_ = nullptr;
    QPushButton *choose_ = nullptr;
    QPushButton *installCli_ = nullptr;
};

}  // namespace

void showMuggyRinoReleaseCheck(QWidget *parent)
{
    auto *window = new ReleaseCheck(parent);
    window->open();
}

}  // namespace chatterino
