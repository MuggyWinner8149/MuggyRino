// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/MuggyRinoUpdateDialog.hpp"

#include "Application.hpp"
#include "common/Version.hpp"
#include "singletons/MuggyRinoUpdater.hpp"
#include "singletons/WindowManager.hpp"
#include "util/Clipboard.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitInput.hpp"
#include "widgets/Window.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QDesktopServices>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace chatterino {
namespace {

using PackageStatus = MuggyRinoUpdater::PackageStatus;

QString downloadInstructions(const QUrl &url)
{
    if (url.path().endsWith(QLatin1StringView(".dmg")))
    {
        return QStringLiteral("Open the disk image, then quit MuggyRino. "
                              "Drag the app into Applications and choose Replace. "
                              "Reopen MuggyRino from Applications.");
    }
    if (url.path().endsWith(QLatin1StringView(".exe")))
    {
        return QStringLiteral("Run the downloaded setup and follow the steps "
                              "to close and reopen MuggyRino.");
    }
    if (url.path().endsWith(QLatin1StringView(".zip")))
    {
        return QStringLiteral("Quit MuggyRino and back up its portable folder. "
                              "Copy the contents of the MuggyRino folder in "
                              "the ZIP into your existing portable folder. "
                              "When prompted, replace the app files.");
    }
    return QStringLiteral("Download the AppImage, make it executable, and "
                          "open it after closing MuggyRino.");
}

bool hasComposerDraft()
{
    for (auto *window : getApp()->getWindows()->windows())
    {
        for (auto *split : window->findChildren<Split *>())
        {
            if (!split->getInput().getInputText().isEmpty())
            {
                return true;
            }
        }
    }
    return false;
}

class UpdateWindow final : public QDialog
{
public:
    UpdateWindow(QWidget *parent, MuggyRinoUpdater &updater, bool preview = false)
        : QDialog(parent)
        , updater_(updater)
        , preview_(preview)
    {
        this->setWindowTitle(QStringLiteral("MuggyRino updates"));
        this->setAttribute(Qt::WA_DeleteOnClose);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 14);
        layout->setSpacing(10);

        auto *content = new QScrollArea(this);
        content->setFrameShape(QFrame::NoFrame);
        content->setWidgetResizable(true);
        content->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        content->setMinimumHeight(100);
        auto *details = new QWidget(content);
        auto *detailsLayout = new QVBoxLayout(details);
        detailsLayout->setContentsMargins(0, 0, 0, 0);
        detailsLayout->setSpacing(10);
        content->setWidget(details);
        layout->addWidget(content, 1);

        this->heading_ = new QLabel(details);
        auto headingFont = this->heading_->font();
        headingFont.setBold(true);
        if (headingFont.pointSize() > 0)
        {
            headingFont.setPointSize(headingFont.pointSize() + 5);
        }
        this->heading_->setFont(headingFont);
        this->heading_->setTextFormat(Qt::PlainText);
        this->heading_->setWordWrap(true);
        detailsLayout->addWidget(this->heading_);

        this->installed_ = new QLabel(QStringLiteral("Installed version %1")
                                          .arg(Version::instance().version()),
                                      details);
        this->installed_->setWordWrap(true);
        detailsLayout->addWidget(this->installed_);

        this->status_ = new QLabel(details);
        this->status_->setTextFormat(Qt::PlainText);
        this->status_->setWordWrap(true);
        detailsLayout->addWidget(this->status_);

        this->notes_ = new QPlainTextEdit(details);
        this->notes_->setAccessibleName(QStringLiteral("Release notes"));
        this->notes_->setReadOnly(true);
        const int noteLineHeight = this->notes_->fontMetrics().lineSpacing();
        this->notes_->setMinimumHeight(noteLineHeight * 3);
        this->notes_->setMaximumHeight(noteLineHeight * 7);
        this->notes_->setMinimumWidth(0);
        detailsLayout->addWidget(this->notes_);
        detailsLayout->addStretch(1);

        this->progress_ = new QProgressBar(this);
        this->progress_->setAccessibleName(
            QStringLiteral("Update download progress"));
        layout->addWidget(this->progress_);

        this->primary_ = new QPushButton(this);
        this->primary_->setAutoDefault(false);
        this->primary_->setMinimumHeight(this->primary_->fontMetrics().height() +
                                         14);
        layout->addWidget(this->primary_);

        this->retrySigned_ = new QPushButton(QStringLiteral("Retry signed check"), this);
        this->retrySigned_->setAutoDefault(false);
        layout->addWidget(this->retrySigned_, 0, Qt::AlignLeft);
        QObject::connect(this->retrySigned_, &QPushButton::clicked, this, [this] {
            this->actionError_.clear();
            this->updater_.retrySignedCheck();
        });

        auto *actions = new QFormLayout;
        actions->setRowWrapPolicy(QFormLayout::WrapLongRows);
        actions->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        actions->setLabelAlignment(Qt::AlignLeft);
        actions->setContentsMargins(0, 0, 0, 0);
        this->secondary_ = new QPushButton(this);
        this->secondary_->setAutoDefault(false);
        this->close_ = new QPushButton(QStringLiteral("Close"), this);
        this->close_->setDefault(true);
        auto *closeRow = new QHBoxLayout;
        closeRow->addStretch();
        closeRow->addWidget(this->close_);
        actions->addRow(this->secondary_, closeRow);
        layout->addLayout(actions);

        QObject::connect(this->close_, &QPushButton::clicked, this,
                         &QDialog::reject);
        QObject::connect(this->secondary_, &QPushButton::clicked, this, [this] {
            this->actionError_.clear();
            if (this->preview_ ||
                this->updater_.packageStatus() == PackageStatus::VerificationFailed)
            {
                this->showVerificationDetails();
                return;
            }
            if (this->updater_.hasActivePackage())
            {
                this->updater_.cancelPackage();
            }
            else
            {
                this->updater_.check();
            }
        });
        QObject::connect(this->primary_, &QPushButton::clicked, this, [this] {
            this->performUpdateAction();
        });
        if (!this->preview_)
        {
            this->connections_.managedConnect(this->updater_.changed, [this] {
                this->refresh();
            });
        }
        this->refresh();
        this->resize(450, this->preferredHeight());
    }

private:
    int preferredHeight() const
    {
        if (!this->preview_ && this->updater_.isMacPreview() &&
            this->updater_.packageStatus() == PackageStatus::Ready)
        {
            return 295;
        }
        if (!this->preview_ && this->updater_.canRetrySignedCheck())
        {
            return 280;
        }
        if (this->preview_ || this->updater_.hasActivePackage() ||
            this->updater_.packageStatus() == PackageStatus::VerificationFailed)
        {
            return 225;
        }
        return this->updater_.availableVersion().isEmpty() ? 190 : 330;
    }

    void refresh()
    {
        const auto version = this->preview_ ? QString{} : this->updater_.availableVersion();
        const auto download = this->preview_ ? QUrl{} : this->updater_.downloadUrl();
        const auto stage = this->preview_ ? PackageStatus::VerificationFailed
                                          : this->updater_.packageStatus();
        const bool blocked = stage == PackageStatus::VerificationFailed;
        const auto compact = !this->preview_ && this->updater_.hasActivePackage();
        const bool ready = stage == PackageStatus::Ready;
        const bool macPreviewReady = ready && this->updater_.isMacPreview();
        const bool downloading = stage == PackageStatus::Downloading;
        const bool verifying = stage == PackageStatus::Verifying;
        const bool paused = stage == PackageStatus::VerificationPaused;
        const bool installPaused = stage == PackageStatus::InstallPaused;
        const bool restarting = stage == PackageStatus::Restarting;
        const bool needsRelaunch = stage == PackageStatus::NeedsRelaunch;
        QString heading = QStringLiteral("MuggyRino updates");
        QString status = this->updater_.statusSummary();
        if (blocked)
        {
            heading = this->preview_ ? QStringLiteral("Update blocked · Preview")
                                     : QStringLiteral("Update blocked");
            status = QStringLiteral("This download failed verification.");
            if (!version.isEmpty())
            {
                status += QStringLiteral("\nTarget version %1").arg(version);
            }
        }
        else if (ready)
        {
            heading = QStringLiteral("MuggyRino %1 is ready").arg(version);
            status = this->updater_.canRestartToApply()
                         ? QStringLiteral("MuggyRino will save your layout, "
                                          "close, and reopen with the update.")
                         : downloadInstructions(download);
            if (this->updater_.isMacPreview())
            {
                status += QStringLiteral(
                    "\n\nCheck Settings → About for version %1. "
                    "This preview has no Apple notarization.").arg(version);
            }
            const auto signedCheck = this->updater_.signedCheckMessage();
            if (!signedCheck.isEmpty())
            {
                status = signedCheck + QStringLiteral("\n\n") + status;
            }
        }
        else if (downloading)
        {
            heading = QStringLiteral("Downloading MuggyRino %1")
                          .arg(version);
            status = QStringLiteral("Hide this window to keep using chat. "
                                    "Quitting MuggyRino stops the download.");
        }
        else if (verifying)
        {
            heading = QStringLiteral("Checking MuggyRino %1").arg(version);
            status = QStringLiteral("The download checksum matched. Checking the signed build record…");
        }
        else if (paused)
        {
            heading = QStringLiteral("Verification paused · MuggyRino %1")
                          .arg(version);
        }
        else if (installPaused)
        {
            heading =
                QStringLiteral("Couldn’t install MuggyRino %1").arg(version);
        }
        else if (restarting)
        {
            heading = QStringLiteral("Restarting MuggyRino");
            status = QStringLiteral("MuggyRino will reopen after it closes.");
        }
        else if (needsRelaunch)
        {
            heading = QStringLiteral("MuggyRino %1 is installed").arg(version);
        }
        else if (!version.isEmpty())
        {
            heading = QStringLiteral("MuggyRino %1 is available").arg(version);
            if (!download.isEmpty() && !this->updater_.canDownloadPackage())
            {
                status += u'\n' + downloadInstructions(download);
            }
        }
        else if (this->updater_.isChecking())
        {
            heading = QStringLiteral("Checking for updates");
        }
        if (!blocked && !this->updater_.packageMessage().isEmpty())
        {
            status = this->updater_.packageMessage();
        }
        if (!this->actionError_.isEmpty())
        {
            status = this->actionError_;
        }
        this->heading_->setText(heading);
        this->status_->setText(status);

        const auto notes = this->preview_ ? QString{} : this->updater_.releaseNotes();
        const bool notesChanged = this->displayedNotes_ != notes;
        if (notesChanged)
        {
            this->displayedNotes_ = notes;
            this->notes_->setPlainText(notes);
        }
        this->installed_->setVisible(!compact);
        this->notes_->setVisible(!blocked && !compact && !notes.isEmpty());
        this->progress_->setRange(0, verifying ? 0 : 100);
        if (!verifying)
        {
            this->progress_->setValue(this->updater_.downloadPercent());
        }
        this->progress_->setVisible(downloading || verifying);

        this->primary_->setText(this->primaryLabel(download, stage));
        this->primary_->setVisible(
            blocked || (!downloading && !verifying && !restarting && !needsRelaunch &&
                        !this->updater_.releasePage().isEmpty()));
        const bool retrySigned = !this->preview_ && this->updater_.canRetrySignedCheck();
        this->retrySigned_->setVisible(retrySigned && !paused);
        this->primary_->setEnabled(this->preview_ || !this->updater_.isChecking());
        this->secondary_->setText(
            blocked       ? QStringLiteral("Details")
            : downloading ? QStringLiteral("Cancel download")
            : (ready || verifying || paused || installPaused)
                ? QStringLiteral("Discard download")
                : QStringLiteral("Check for updates"));
        this->secondary_->setVisible(blocked || (!restarting && !needsRelaunch &&
                                                this->updater_.isConfigured()));
        this->secondary_->setEnabled(this->preview_ || !this->updater_.isChecking());
        this->close_->setText((downloading || verifying) ? QStringLiteral("Hide")
                              : version.isEmpty() ? QStringLiteral("Close")
                                                  : QStringLiteral("Later"));
        if (this->isVisible() &&
            (compact != this->compact_ || blocked != this->blocked_ ||
             macPreviewReady != this->macPreviewReady_ ||
             retrySigned != this->showedRetrySigned_ ||
             (!blocked && !compact && notesChanged && this->height() < 330)))
        {
            this->resize(this->width(), this->preferredHeight());
        }
        this->compact_ = compact;
        this->blocked_ = blocked;
        this->macPreviewReady_ = macPreviewReady;
        this->showedRetrySigned_ = retrySigned;
    }

    QString primaryLabel(const QUrl &download, PackageStatus stage) const
    {
        if (stage == PackageStatus::VerificationFailed)
        {
            return QStringLiteral("Retry download");
        }
        if (stage == PackageStatus::VerificationPaused)
        {
            return QStringLiteral("Retry verification");
        }
        if (stage == PackageStatus::InstallPaused)
        {
            return QStringLiteral("Retry install");
        }
        if (stage == PackageStatus::Ready)
        {
            if (this->updater_.canRestartToApply())
            {
                return QStringLiteral("Restart now");
            }
            const auto path = download.path();
            if (path.endsWith(QLatin1StringView(".dmg")))
            {
                return QStringLiteral("Open disk image");
            }
            if (path.endsWith(QLatin1StringView(".exe")))
            {
                return QStringLiteral("Open setup");
            }
            return QStringLiteral("Show download");
        }
        if (download.isEmpty())
        {
            return QStringLiteral("View release");
        }
        if (stage == PackageStatus::Failed)
        {
            return QStringLiteral("Retry download");
        }
        return this->updater_.isMacPreview() ? QStringLiteral("Download preview")
                                            : QStringLiteral("Download update");
    }

    void performUpdateAction()
    {
        if (this->preview_)
        {
            this->actionError_ = QStringLiteral(
                "Preview · Retry would fetch a fresh copy of the update.");
            this->refresh();
            return;
        }
        this->actionError_.clear();
        const auto stage = this->updater_.packageStatus();
        if (stage == PackageStatus::VerificationPaused)
        {
            this->updater_.retrySignedCheck();
            return;
        }
        if (stage == PackageStatus::Ready ||
            stage == PackageStatus::InstallPaused)
        {
            if (stage == PackageStatus::Ready &&
                !this->updater_.canRestartToApply())
            {
                this->updater_.openDownloadedPackage();
                return;
            }
            if (hasComposerDraft() &&
                QMessageBox::question(
                    this, QStringLiteral("Unsent chat drafts"),
                    QStringLiteral("You have unsent chat text. Restarting will "
                                   "clear it. Restart now?"),
                    QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::No) != QMessageBox::Yes)
            {
                return;
            }
            if (this->updater_.restartToApply())
            {
                getApp()->getWindows()->save();
                requestApplicationQuit();
                return;
            }
        }
        else if (this->updater_.canDownloadPackage())
        {
            this->updater_.downloadPackage();
        }
        else
        {
            auto url = this->updater_.downloadUrl();
            if (url.isEmpty())
            {
                url = this->updater_.releasePage();
            }
            if (!QDesktopServices::openUrl(url))
            {
                this->actionError_ =
                    QStringLiteral("MuggyRino could not open your browser.");
            }
        }
        this->refresh();
    }

    void showVerificationDetails()
    {
        const auto detail = this->preview_
            ? QStringLiteral("Sample verification result. The download did not match the release checksum.")
            : this->updater_.packageMessage();
        auto *message = new QMessageBox(QMessageBox::Information,
                                        QStringLiteral("Verification details"),
                                        detail, QMessageBox::Ok, this);
        message->setTextFormat(Qt::PlainText);
        message->setAttribute(Qt::WA_DeleteOnClose);
        if (!this->preview_)
        {
            auto *copy = message->addButton(QStringLiteral("Copy details"),
                                            QMessageBox::ActionRole);
            const auto issue = this->updater_.signedRecordWasRejected()
                                   ? MuggyRinoIssue::SignedRecordBlocked
                                   : MuggyRinoIssue::DownloadBlocked;
            QObject::connect(copy, &QPushButton::clicked, message, [issue] {
                copyMuggyRinoIssueDetails(issue);
            });
        }
        message->open();
    }

    MuggyRinoUpdater &updater_;
    const bool preview_;
    QLabel *heading_ = nullptr;
    QLabel *installed_ = nullptr;
    QLabel *status_ = nullptr;
    QPlainTextEdit *notes_ = nullptr;
    QProgressBar *progress_ = nullptr;
    QPushButton *primary_ = nullptr;
    QPushButton *retrySigned_ = nullptr;
    QPushButton *secondary_ = nullptr;
    QPushButton *close_ = nullptr;
    QString displayedNotes_;
    QString actionError_;
    bool compact_ = false;
    bool blocked_ = false;
    bool macPreviewReady_ = false;
    bool showedRetrySigned_ = false;
    pajlada::Signals::SignalHolder connections_;
};

}  // namespace

void showMuggyRinoBlockedUpdatePreview(QWidget *parent)
{
    auto *preview = new UpdateWindow(parent, MuggyRinoUpdater::instance(), true);
    preview->setWindowTitle(QStringLiteral("Update blocked · Preview"));
    preview->open();
}

void MuggyRinoUpdater::showDialog(QWidget *parent, bool checkNow)
{
    if (!this->dialog_)
    {
        this->dialog_ = new UpdateWindow(parent, *this);
    }
    this->dialog_->show();
    this->dialog_->raise();
    this->dialog_->activateWindow();
    if (checkNow)
    {
        this->check();
    }
}

}  // namespace chatterino
