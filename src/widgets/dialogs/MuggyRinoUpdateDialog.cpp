// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "Application.hpp"
#include "common/Version.hpp"
#include "singletons/MuggyRinoUpdater.hpp"
#include "singletons/WindowManager.hpp"
#include "util/MuggyRinoAppImageUpdate.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitInput.hpp"
#include "widgets/Window.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace chatterino {
namespace {

QString downloadInstructions(const QUrl &url)
{
    if (url.path().endsWith(QLatin1StringView(".dmg")))
    {
        return QStringLiteral("Open the downloaded disk image, quit MuggyRino, "
                              "and replace the app in Applications. Then open "
                              "MuggyRino again.");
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
    UpdateWindow(QWidget *parent, MuggyRinoUpdater &updater)
        : QDialog(parent)
        , updater_(updater)
        , installer_(new MuggyRinoAppImageUpdate(this))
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

        auto *installed = new QLabel(QStringLiteral("Installed version %1")
                                         .arg(Version::instance().version()),
                                     details);
        installed->setWordWrap(true);
        detailsLayout->addWidget(installed);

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
        layout->addWidget(this->primary_, 0, Qt::AlignRight);

        auto *actions = new QFormLayout;
        actions->setRowWrapPolicy(QFormLayout::WrapLongRows);
        actions->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        actions->setLabelAlignment(Qt::AlignLeft);
        actions->setContentsMargins(0, 0, 0, 0);
        this->check_ =
            new QPushButton(QStringLiteral("Check for updates"), this);
        this->check_->setAutoDefault(false);
        this->close_ = new QPushButton(QStringLiteral("Close"), this);
        this->close_->setDefault(true);
        auto *closeRow = new QHBoxLayout;
        closeRow->addStretch();
        closeRow->addWidget(this->close_);
        actions->addRow(this->check_, closeRow);
        layout->addLayout(actions);

        QObject::connect(this->close_, &QPushButton::clicked, this,
                         &QDialog::reject);
        QObject::connect(this->check_, &QPushButton::clicked, this, [this] {
            this->actionError_.clear();
            this->updater_.check();
        });
        QObject::connect(this->primary_, &QPushButton::clicked, this, [this] {
            this->performUpdateAction();
        });
        this->connections_.managedConnect(this->updater_.changed, [this] {
            this->refresh();
        });
        this->refresh();
        this->resize(450, this->updater_.availableVersion().isEmpty() ? 190 : 330);
    }

    void reject() override
    {
        if (this->downloading_ &&
            QMessageBox::question(
                this, QStringLiteral("Cancel update download?"),
                QStringLiteral(
                    "You can download the update again at any time."),
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No) != QMessageBox::Yes)
        {
            return;
        }
        this->installer_->cancel();
        QDialog::reject();
    }

private:
    bool canPrepareUpdate() const
    {
        return !this->updater_.downloadSha256().isEmpty() &&
               this->updater_.downloadSize() > 0 &&
               !MuggyRinoAppImageUpdate::installerPath().isEmpty();
    }

    void refresh()
    {
        const auto version = this->updater_.availableVersion();
        const auto download = this->updater_.downloadUrl();
        QString heading = QStringLiteral("MuggyRino updates");
        QString status = this->updater_.statusSummary();
        if (this->ready_)
        {
            heading = QStringLiteral("MuggyRino %1 is ready")
                          .arg(this->preparedVersion_);
            status = QStringLiteral(
                "Restart when you’re ready. MuggyRino will save your layout "
                "and reopen with the update.");
        }
        else if (this->downloading_)
        {
            heading = QStringLiteral("Downloading MuggyRino %1")
                          .arg(this->preparedVersion_);
            status = QStringLiteral(
                "You can keep using chat while the download finishes.");
        }
        else if (!version.isEmpty())
        {
            heading = QStringLiteral("MuggyRino %1 is available").arg(version);
            if (!download.isEmpty() && !this->canPrepareUpdate())
            {
                status += u'\n' + downloadInstructions(download);
            }
        }
        else if (this->updater_.isChecking())
        {
            heading = QStringLiteral("Checking for updates");
        }
        if (!this->actionError_.isEmpty())
        {
            status = this->actionError_;
        }
        this->heading_->setText(heading);
        this->status_->setText(status);

        const auto notes = this->updater_.releaseNotes();
        if (this->displayedNotes_ != notes)
        {
            if (this->isVisible() && this->displayedNotes_.isEmpty() &&
                !notes.isEmpty() && this->height() < 330)
            {
                this->resize(this->width(), 330);
            }
            this->displayedNotes_ = notes;
            this->notes_->setPlainText(notes);
        }
        this->notes_->setVisible(!notes.isEmpty());
        this->progress_->setVisible(this->downloading_);

        this->primary_->setText(
            this->ready_         ? QStringLiteral("Update and restart")
            : download.isEmpty() ? QStringLiteral("View release")
                                 : QStringLiteral("Download update"));
        this->primary_->setVisible(
            !this->downloading_ &&
            (this->ready_ || !this->updater_.releasePage().isEmpty()));
        this->check_->setVisible(this->updater_.isConfigured() &&
                                 !this->ready_);
        this->check_->setEnabled(!this->downloading_ &&
                                 !this->updater_.isChecking());
        this->close_->setText(this->downloading_
                                  ? QStringLiteral("Cancel download")
                              : version.isEmpty() ? QStringLiteral("Close")
                                                  : QStringLiteral("Later"));
    }

    void performUpdateAction()
    {
        this->actionError_.clear();
        if (this->ready_)
        {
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
            if (this->installer_->restart())
            {
                QApplication::quit();
                return;
            }
            this->ready_ = false;
            this->actionError_ = this->installer_->errorString();
        }
        else if (this->canPrepareUpdate())
        {
            this->preparedVersion_ = this->updater_.availableVersion();
            this->progress_->setRange(0, 100);
            this->progress_->setValue(0);
            this->downloading_ = this->installer_->start(
                this->updater_.downloadUrl(), this->updater_.downloadSha256(),
                this->updater_.downloadSize(),
                [this](qint64 bytes, qint64 total) {
                    if (total > 0)
                    {
                        this->progress_->setValue(int(bytes * 100 / total));
                    }
                },
                [this](const QString &error) {
                    this->downloading_ = false;
                    this->ready_ = error.isEmpty();
                    this->actionError_ = error;
                    this->refresh();
                });
            if (!this->downloading_)
            {
                this->actionError_ = this->installer_->errorString();
            }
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

    MuggyRinoUpdater &updater_;
    MuggyRinoAppImageUpdate *installer_;
    QLabel *heading_ = nullptr;
    QLabel *status_ = nullptr;
    QPlainTextEdit *notes_ = nullptr;
    QProgressBar *progress_ = nullptr;
    QPushButton *primary_ = nullptr;
    QPushButton *check_ = nullptr;
    QPushButton *close_ = nullptr;
    QString displayedNotes_;
    QString preparedVersion_;
    QString actionError_;
    bool downloading_ = false;
    bool ready_ = false;
    pajlada::Signals::SignalHolder connections_;
};

}  // namespace

void MuggyRinoUpdater::showDialog(QWidget *parent, bool checkNow)
{
    static QPointer<UpdateWindow> dialog;
    if (!dialog)
    {
        dialog = new UpdateWindow(parent, *this);
    }
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
    if (checkNow)
    {
        this->check();
    }
}

}  // namespace chatterino
