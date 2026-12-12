// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QDate>
#include <QDialog>
#include <QString>

#include <vector>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace chatterino {

class LocalChatHistoryDialog final : public QDialog
{
public:
    LocalChatHistoryDialog(QString channel, QString profileLogDirectory,
                           QWidget *parent, const QDate &requestedDate = {});

private:
    QString channelDirectory() const;
    void refreshDates(const QDate &requestedDate = {});
    void resetPage();
    void loadPage(qint64 end);
    void clearPage(const QString &status);

    QString fileStem_;
    QString profileLogDirectory_;
    QComboBox *dates_;
    QPlainTextEdit *messages_;
    QLabel *status_;
    QPushButton *earlier_;
    QPushButton *newer_;
    qint64 pageStart_ = 0;
    qint64 pageEnd_ = 0;
    std::vector<qint64> forward_;
};

}  // namespace chatterino
