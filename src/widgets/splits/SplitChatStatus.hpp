// SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/BaseWidget.hpp"

#include <pajlada/signals/signalholder.hpp>

#include <array>
#include <cstdint>
#include <memory>

class QLabel;
class QMenu;
class QPushButton;

namespace chatterino {

class Channel;
class Split;
class TwitchChannel;

class SplitChatStatus final : public BaseWidget
{
public:
    explicit SplitChatStatus(Split &split);

    void setChannel(const std::shared_ptr<Channel> &channel);
    void addToMenu(QMenu &parent);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void themeChangedEvent() override;

private:
    enum class Notice { History, Badges, Recovery, None };

    void refresh();
    void present(Notice notice, std::uint64_t revision, const QString &text,
                 const QString &action, const QString &actionDescription,
                 bool busy = false);
    void viewRecoveredMessages();
    void updateLabel();

    Split &split_;
    std::weak_ptr<TwitchChannel> channel_;
    pajlada::Signals::SignalHolder settingsConnections_;
    pajlada::Signals::SignalHolder channelConnections_;
    QLabel *label_;
    QPushButton *action_;
    QString statusText_;
    Notice notice_ = Notice::None;
    std::uint64_t noticeRevision_ = 0;
    std::array<std::uint64_t, 3> dismissedRevisions_{};
};

}  // namespace chatterino
