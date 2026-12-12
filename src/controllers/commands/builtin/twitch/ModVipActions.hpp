#pragma once

#include <QString>

#include <functional>
#include <memory>
#include <optional>

namespace chatterino {

class Channel;
class TwitchChannel;
struct CommandContext;

namespace commands {

enum class ModVipAction {
    AddModerator,
    RemoveModerator,
    AddVIP,
    RemoveVIP,
    AddLeadModerator,
    RemoveLeadModerator,
    AddEditor,
    RemoveEditor,
};

struct UsercardRoleStatus {
    std::optional<bool> moderator;
    std::optional<bool> vip;
    std::optional<bool> leadModerator;
};

void loadUsercardRoleStatus(const std::shared_ptr<Channel> &channel,
                            const QString &targetUserId,
                            const QString &actorUserId,
                            const QString &expectedRoomId,
                            std::function<void(UsercardRoleStatus)> onComplete);

bool tryRunModVipActionWithLeadModGql(const CommandContext &ctx,
                                      const QString &target,
                                      ModVipAction action);

bool isCurrentTwitchRoleActor(const TwitchChannel &channel,
                              const QString &expectedActorId,
                              const QString &expectedRoomId);

// The caller has shown the selected account, Twitch room and verified target
// before dispatching this action. Never resolve a different saved account.
void runUsercardRoleAction(const std::shared_ptr<Channel> &channel,
                           ModVipAction action, const QString &targetLogin,
                           const QString &targetUserId,
                           const QString &actorUserId,
                           const QString &expectedRoomId,
                           std::function<void()> onSuccess,
                           std::function<void(const QString &)> onFailure);

QString addLeadModerator(const CommandContext &ctx);

QString removeLeadModerator(const CommandContext &ctx);

QString addEditor(const CommandContext &ctx);

QString removeEditor(const CommandContext &ctx);

}  // namespace commands
}  // namespace chatterino
