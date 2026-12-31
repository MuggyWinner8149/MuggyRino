// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/StorageReviewDialog.hpp"

#include "Application.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "util/StorageReview.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace chatterino {
namespace {

class StorageReviewDialog final : public QDialog
{
public:
    explicit StorageReviewDialog(QWidget *parent)
        : QDialog(parent)
        , retention_(QDir(getApp()->getPaths().miscDirectory)
                         .filePath(QStringLiteral("log-retention.ini")),
                     QSettings::IniFormat)
    {
        this->setWindowTitle(tr("Storage and cleanup"));
        this->resize(480, 310);
        auto *layout = new QVBoxLayout(this);
        auto *form = new QFormLayout;
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        this->cacheSize_ = new QLabel(this);
        this->logSize_ = new QLabel(this);
        form->addRow(tr("Emotes and media cache"), this->cacheSize_);
        form->addRow(tr("Chat logs"), this->logSize_);

        this->cache_ = new QCheckBox(tr("Include temporary cache files"), this);
        form->addRow(this->cache_);
        this->channel_ = new QComboBox(this);
        this->channel_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        this->channel_->setMinimumContentsLength(16);
        form->addRow(tr("Channel log retention"), this->channel_);
        this->days_ = new QSpinBox(this);
        this->days_->setRange(0, 3650);
        this->days_->setSpecialValueText(tr("Keep all"));
        this->days_->setSuffix(tr(" days"));
        form->addRow(tr("Keep daily logs for"), this->days_);
        layout->addLayout(form);

        auto *explanation = new QLabel(
            tr("Retention is saved per channel. Review and confirm a cleanup to "
               "remove older daily logs. Saved messages keep their text."), this);
        explanation->setWordWrap(true);
        layout->addWidget(explanation);
        this->status_ = new QLabel(this);
        this->status_->setWordWrap(true);
        this->status_->setAccessibleName(tr("Cleanup preview"));
        layout->addWidget(this->status_);
        layout->addStretch(1);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        auto *refresh = buttons->addButton(tr("Refresh"), QDialogButtonBox::ActionRole);
        this->review_ = buttons->addButton(tr("Review cleanup…"), QDialogButtonBox::ActionRole);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(refresh, &QPushButton::clicked, this, [this] { this->refresh(); });
        connect(this->review_, &QPushButton::clicked, this, [this] { this->confirm(); });
        connect(this->cache_, &QCheckBox::toggled, this, [this] { this->updatePreview(); });
        connect(this->channel_, &QComboBox::currentIndexChanged, this, [this] {
            const QSignalBlocker blocked(this->days_);
            this->days_->setValue(this->retention_.value(this->retentionKey(), 0).toInt());
            this->updatePreview();
        });
        connect(this->days_, &QSpinBox::valueChanged, this, [this](int days) {
            if (this->channel_->currentIndex() >= 0)
            {
                this->retention_.setValue(this->retentionKey(), days);
            }
            this->updatePreview();
        });
        connect(&this->scanner_, &QFutureWatcher<storage::Overview>::finished, this,
                [this] { this->applyScan(); });
        connect(&this->cleanup_,
                &QFutureWatcher<storage::CleanupResult>::finished, this,
                [this] {
                    const auto result = this->cleanup_.result();
                    this->lastCleanup_ = tr("Removed %1 of %2 reviewed files.")
                                             .arg(result.removed)
                                             .arg(this->selectedCount_);
                    this->refresh();
                    if (!result.retainedPaths.isEmpty())
                    {
                        QMessageBox saved(
                            QMessageBox::Information,
                            tr("Files kept during cleanup"),
                            tr("Some files changed during cleanup. MuggyRino "
                               "saved them at the locations below."),
                            QMessageBox::Ok, this);
                        saved.setTextFormat(Qt::PlainText);
                        saved.setDetailedText(result.retainedPaths.join(u'\n'));
                        saved.exec();
                    }
                });
        this->refresh();
    }

private:
    QString retentionKey() const
    {
        if (this->channel_->currentIndex() < 0)
        {
            return {};
        }
        return QString::fromLatin1(
            this->channel_->currentData().toString().toUtf8().toHex());
    }

    void refresh()
    {
        if (this->scanner_.isRunning() || this->cleanup_.isRunning())
        {
            return;
        }
        this->busy_ = true;
        this->status_->setText(tr("Checking storage…"));
        this->updatePreview();
        const auto &paths = getApp()->getPaths();
        const auto logOverride = getSettings()->logPath.getValue();
        this->scanCachePath_ = paths.cacheDirectory();
        this->scanLogPath_ = logOverride.isEmpty() ? paths.messageLogDirectory
                                                   : logOverride;
        this->scanner_.setFuture(QtConcurrent::run(storage::inspect,
                                                  this->scanCachePath_,
                                                  this->scanLogPath_));
    }

    void applyScan()
    {
        this->overview_ = this->scanner_.result();
        this->busy_ = false;
        const auto selected = this->channel_->currentData().toString();
        {
            const QSignalBlocker blocked(this->channel_);
            this->channel_->clear();
            for (const auto &item : this->overview_.channels)
            {
                this->channel_->addItem(item.label, item.key);
            }
        }
        this->channel_->setCurrentIndex(this->channel_->findData(selected));
        if (this->channel_->currentIndex() < 0)
        {
            this->channel_->setPlaceholderText(tr("Select a channel"));
        }
        this->cacheSize_->setText(
            QLocale().formattedDataSize(storage::totalBytes(this->overview_.cacheFiles)));
        this->logSize_->setText(QLocale().formattedDataSize(this->overview_.chatLogsBytes));
        this->updatePreview();
    }

    storage::ReviewedFiles selection() const
    {
        auto files = this->cache_->isChecked() ? this->overview_.cacheFiles
                                               : storage::ReviewedFiles{};
        const auto index = this->channel_->currentIndex();
        if (index >= 0)
        {
            files.append(storage::olderDailyLogs(this->overview_.channels.at(static_cast<size_t>(index)),
                                                 this->days_->value(),
                                                 QDate::currentDate()));
        }
        return files;
    }

    void updatePreview()
    {
        this->cache_->setEnabled(!this->busy_);
        this->channel_->setEnabled(!this->busy_ && !this->overview_.channels.empty());
        this->days_->setEnabled(!this->busy_ && this->channel_->currentIndex() >= 0);
        this->review_->setEnabled(false);
        if (this->busy_)
        {
            return;
        }
        const auto files = this->selection();
        this->review_->setEnabled(!files.empty());
        const auto preview = files.empty()
                                 ? tr("Select cache files or a channel retention period to preview cleanup.")
                                 : tr("%1 in %2 files available to clear.")
                                       .arg(QLocale().formattedDataSize(storage::totalBytes(files)))
                                       .arg(files.size());
        this->status_->setText(this->lastCleanup_.isEmpty()
                                   ? preview
                                   : this->lastCleanup_ + u' ' + preview);
    }

    void confirm()
    {
        const auto files = this->selection();
        const auto &paths = getApp()->getPaths();
        const auto logOverride = getSettings()->logPath.getValue();
        if (this->scanCachePath_ != paths.cacheDirectory() ||
            this->scanLogPath_ != (logOverride.isEmpty() ? paths.messageLogDirectory : logOverride))
        {
            this->refresh();
            return;
        }
        if (files.isEmpty() ||
            QMessageBox::question(this, tr("Clear reviewed files"),
                                  tr("Remove %1 in %2 reviewed files?")
                                      .arg(QLocale().formattedDataSize(storage::totalBytes(files)))
                                      .arg(files.size())) != QMessageBox::Yes)
        {
            return;
        }

        this->selectedCount_ = files.size();
        this->busy_ = true;
        this->status_->setText(tr("Clearing reviewed files…"));
        this->updatePreview();
        this->cleanup_.setFuture(QtConcurrent::run(storage::removeUnchanged, files));
    }

    QSettings retention_;
    QFutureWatcher<storage::Overview> scanner_;
    QFutureWatcher<storage::CleanupResult> cleanup_;
    storage::Overview overview_;
    QString scanCachePath_;
    QString scanLogPath_;
    QString lastCleanup_;
    qsizetype selectedCount_ = 0;
    bool busy_ = false;
    QLabel *cacheSize_{};
    QLabel *logSize_{};
    QLabel *status_{};
    QComboBox *channel_{};
    QSpinBox *days_{};
    QCheckBox *cache_{};
    QPushButton *review_{};
};

}  // namespace

void showStorageReview(QWidget *parent)
{
    StorageReviewDialog dialog(parent);
    dialog.exec();
}

}  // namespace chatterino
