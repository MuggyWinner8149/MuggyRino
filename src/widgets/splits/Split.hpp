// SPDX-FileCopyrightText: 2016 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/Aliases.hpp"
#include "common/Channel.hpp"
#include "common/ChatAppearance.hpp"
#include "common/ChatReadingPosition.hpp"
#include "util/SavedMessages.hpp"
#include "widgets/BaseWidget.hpp"
#include "widgets/splits/SplitCommon.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QFont>
#include <QPointer>
#include <QSet>
#include <QShortcut>
#include <QShowEvent>
#include <QString>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <memory>
#include <optional>
#include <string>

class QFrame;
class QToolButton;

namespace chatterino {

class ChannelView;
class SplitHeader;
class PinnedMessageBanner;
class AutoModReviewBar;
class RecordedChatView;
class PollBanner;
class PredictionBanner;
class SplitInput;
class SplitContainer;
class SplitOverlay;
class SelectChannelDialog;
class OverlayWindow;
class TwitchChannel;
class Label;

// Each ChatWidget consists of three sub-elements that handle their own part of
// the chat widget: ChatWidgetHeader
//   - Responsible for rendering which channel the ChatWidget is in, and the
//   menu in the top-left of
//     the chat widget
// ChatWidgetView
//   - Responsible for rendering all chat messages, and the scrollbar
// ChatWidgetInput
//   - Responsible for rendering and handling user text input
//
// Each sub-element has a reference to the parent Chat Widget
class Split : public BaseWidget
{
    friend class SplitInput;

    Q_OBJECT

public:
    explicit Split(QWidget *parent);

    ~Split() override;

    pajlada::Signals::NoArgSignal channelChanged;
    pajlada::Signals::NoArgSignal focused;
    pajlada::Signals::NoArgSignal focusLost;

    ChannelView &getChannelView();
    SplitInput &getInput();
    bool hasVisibleBanner() const;
    std::optional<ChatReadingPosition> readingPosition();
    void setReadingPosition(std::optional<ChatReadingPosition> position);
    bool resumeReading();

    IndirectChannel getIndirectChannel();
    ChannelPtr getChannel() const;
    ChannelPtr getSelectedChannel() const;
    void setChannel(IndirectChannel newChannel);

    bool canCustomizeChat() const;
    QString roomPresetKey() const;
    const ChatAppearance &chatAppearance() const;
    void setChatAppearance(ChatAppearance appearance);
    ChatAppearance appearanceAtScope(ChatAppearanceScope scope) const;
    const ChatAppearance &effectiveChatAppearance() const;
    void setAppearanceAtScope(ChatAppearanceScope scope,
                             ChatAppearance appearance,
                             bool rememberUndo = true);
    bool canUndoChatAppearance() const;
    void undoChatAppearance();
    QString appearanceSource(int ChatAppearance::*field) const;
    void toggleReadingView();
    bool readingViewEnabled() const;
    void featureMessageForMe(SavedMessage message);

    void setFilters(const QList<QUuid> ids);
    QList<QUuid> getFilters() const;

    void setModerationMode(bool value);
    bool getModerationMode() const;
    void setAutoModChannelFilter(QString channel);
    QString getAutoModChannelFilter() const;

    std::optional<bool> checkSpellingOverride() const;
    void setCheckSpellingOverride(std::optional<bool> override);

    void insertTextToInput(const QString &text);

    void showChangeChannelPopup(const char *dialogTitle, bool empty,
                                std::function<void(bool)> callback,
                                ChannelPtr activitySource = {});
    void updateGifEmotes();
    void updateLastReadMessage();
    void setIsTopRightSplit(bool value);
    void scheduleDeferredTwitchRefresh(bool interactive = false);
    void refreshSelectedYouTube();

    void drag();

    bool isInContainer() const;

    void setContainer(SplitContainer *container);

    void setInputReply(const MessagePtr &reply, std::weak_ptr<Channel> channel);

    // This is called on window focus lost
    void unpause();

    OverlayWindow *overlayWindow();

    static pajlada::Signals::Signal<Qt::KeyboardModifiers>
        modifierStatusChanged;
    static Qt::KeyboardModifiers modifierStatus;

    enum class Action {
        RefreshTab,
        ResetMouseStatus,
        AppendNewSplit,
        Delete,

        SelectSplitLeft,
        SelectSplitRight,
        SelectSplitAbove,
        SelectSplitBelow,
    };

    pajlada::Signals::Signal<Action> actionRequested;
    pajlada::Signals::Signal<ChannelPtr> openSplitRequested;

    pajlada::Signals::Signal<SplitDirection, Split *> insertSplitRequested;

protected:
    void paintEvent(QPaintEvent *event) override;
    void themeChangedEvent() override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void enterEvent(QEnterEvent * /*event*/) override;
    void leaveEvent(QEvent *event) override;

    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    bool openRecordedChat(std::optional<ChatReadingPosition> resume = {});
    void closeRecordedChat();
    SplitHeader *ensureHeader();
    AutoModReviewBar *ensureAutoModReviewBar();
    SplitOverlay *ensureOverlay();
    SplitInput *ensureInput();
    void applyScaleToLazyChild(BaseWidget *widget) const;
    void updateChatAppearance();
    qreal chatControlIconScale() const;
    void updateChatControlIcons();
    void initializeInputConnections();
    void setSendWaitStatus(QString text);
    void channelNameUpdated(const QString &newChannelName);
    void handleModifiers(Qt::KeyboardModifiers modifiers);
    void updateInputPlaceholder();
    void addShortcuts() override;

    /**
     * @brief Opens a Twitch channel's stream in your default browser's player (opens a formatted link)
     */
    void openChannelInBrowserPlayer(ChannelPtr channel);
    /**
     * @brief Opens a Twitch channel's stream in streamlink (if the stream's live, and streamlink's installed)
     */
    void openChannelInStreamlink(const QString channelName);
    /**
     * @brief Opens a Twitch channel's stream in your custom player (if the stream's live, and the custom player protocol's set)
     */
    void openChannelInCustomPlayer(QString channelName);
    /**
     * @brief Opens a Twitch channel's chat in a new tab
     */
    void joinChannelInNewTab(const ChannelPtr &channel);

    /**
     * @brief Refresh moderation mode layouts/buttons
     *
     * Should be called after after the moderation mode is changed or
     * moderation actions have been changed
     **/
    void refreshModerationMode();

    void refreshInputState(const QString &inputText);

    PinnedMessageBanner *ensurePinnedBanner();
    PredictionBanner *ensurePredictionBanner();
    PollBanner *ensurePollBanner();
    void cycleBannerSelection();
    void handleBannerDismissed();
    void updateBannerVisibility();
    void noteBannerStateChanged(TwitchChannel *channel, int bannerId);
    void clearBannerAttention();
    void runDeferredTwitchRefresh();
    void updateChannelConnections();
    void applyAppearanceAtScope(ChatAppearanceScope scope,
                                const ChatAppearance &appearance);
    void updateFeaturedMessage();
    std::shared_ptr<TwitchChannel> getTwitchFeatureChannel() const;
    void updateTwitchFeatureChannel();
    void bindTwitchFeatureChannel(
        const std::shared_ptr<TwitchChannel> &channel);
    void clearTwitchFeatureState();

    IndirectChannel channel_;
    std::string appearanceChannelKey_;
    ChatAppearance chatAppearance_;
    ChatAppearance splitAppearance_;
    ChatAppearance effectiveAppearance_;
    struct AppearanceUndo {
        ChatAppearanceScope scope;
        ChatAppearance before;
        ChatAppearance after;
    };
    std::optional<AppearanceUndo> appearanceUndo_;
    bool readingView_ = false;

    bool moderationMode_{};
    bool isTopRightSplit_{};

    bool isMouseOver_{};
    bool isDragging_{};

    int bannerToggleOverride_{-1};
    int bannerAttentionOverride_{-1};
    QDateTime bannerAttentionUntil_;
    QString lastPinBannerKey_;
    QString lastPredictionBannerKey_;
    QString lastPollBannerKey_;
    bool primingBannerState_{false};

    QVBoxLayout *const vbox_;
    SplitHeader *header_{};
    QFrame *featuredBar_{};
    Label *featuredLabel_{};
    QToolButton *featuredJump_{};
    std::optional<SavedMessage> featuredMessage_;
    PinnedMessageBanner *pinnedBanner_{};
    PredictionBanner *predictionBanner_{};
    PollBanner *pollBanner_{};
    ChannelView *const view_;
    RecordedChatView *recordedChat_ = nullptr;
    std::optional<ChatReadingPosition> savedReadingPosition_;
    QDeadlineTimer recordedChatRetryAfter_;
    AutoModReviewBar *autoModReviewBar_{};
    QString autoModChannelFilter_;
    SplitInput *input_{};
    SplitOverlay *overlay_{};
    bool shortcutsActive_{};
    QString pendingSendWaitStatus_;
    std::optional<bool> checkSpellingOverride_;

    QPointer<OverlayWindow> overlayWindow_;

    QPointer<SelectChannelDialog> selectChannelDialog_;

    pajlada::Signals::Connection channelIDChangedConnection_;
    pajlada::Signals::Connection usermodeChangedConnection_;
    pajlada::Signals::Connection roomModeChangedConnection_;
    pajlada::Signals::ScopedConnection sendWaitConnection_;

    pajlada::Signals::Connection indirectChannelChangedConnection_;

    // This signal-holder is cleared whenever this split changes the underlying channel
    pajlada::Signals::SignalHolder channelSignalHolder_;

    pajlada::Signals::SignalHolder twitchFeatureSignalHolder_;
    std::weak_ptr<TwitchChannel> twitchFeatureChannel_;
    pajlada::Signals::SignalHolder signalHolder_;
    QTimer *deferredTwitchRefreshTimer_{};
    int deferredTwitchRefreshRetries_{};
    bool deferredTwitchRefreshInteractive_{};
    bool deferredTwitchForcePersonalRefresh_{};
    bool deferredTwitchWarningStartupSeen_{};
    QSet<QString> editorAccessProbedChannels_;

public Q_SLOTS:
    void addSibling();
    void deleteFromContainer();
    void changeChannel();
    void explainMoving();
    void explainSplitting();
    void popup(bool keepOnTop = false);
    void showOverlayWindow();
    void clear();
    void openInBrowser();
    void openModViewInBrowser();
    void openWhispersInBrowser();
    void openBrowserPlayer();
    void openInStreamlink();
    void openWithCustomScheme();
    void setFiltersDialog();
    void showSearch(bool singleChannel);
    void openChatterList();
    void openSubPage();
    void reconnect();
};

}  // namespace chatterino

QDebug operator<<(QDebug dbg, const chatterino::Split &split);
QDebug operator<<(QDebug dbg, const chatterino::Split *split);
