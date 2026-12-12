#include "controllers/commands/builtin/twitch/ModVipActions.hpp"

#include "Application.hpp"
#include "common/Args.hpp"
#include "common/Channel.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/commands/CommandContext.hpp"
#include "providers/moltorino/MoltorinoAuth.hpp"
#include "providers/twitch/api/Helix.hpp"
#include "providers/twitch/api/TwitchGql.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "util/PostToThread.hpp"
#include "util/Twitch.hpp"

#include <QDateTime>

#include <functional>
#include <optional>
#include <type_traits>
#include <utility>

namespace chatterino::commands {
namespace {

QString selectedRoleActorId()
{
    auto *app = tryGetApp();
    if (app == nullptr || isAppAboutToQuit())
    {
        return {};
    }
    auto *accountController = app->getAccounts();
    if (accountController == nullptr || app->getArgs().safeMode)
    {
        return {};
    }
    const auto current = accountController->twitch.getCurrent();
    return current && !current->isAnon() ? current->getUserId() : QString{};
}

MoltorinoAuthToken selectedRoleToken(const QString &actorId)
{
    if (actorId.isEmpty() || selectedRoleActorId() != actorId)
    {
        return {};
    }
    auto token = MoltorinoAuth::resolveSelectedUserToken();
    return token.userId == actorId && !token.legacy ? std::move(token)
                                                    : MoltorinoAuthToken{};
}

bool isTwitchRoleUserId(const QString &id)
{
    if (id.isEmpty() || id.size() > 20 || id.front() == u'0')
    {
        return false;
    }
    for (const QChar digit : id)
    {
        if (digit < u'0' || digit > u'9')
        {
            return false;
        }
    }
    return true;
}

struct ModVipActionInfo {
    QString authAction;
    QString failurePrefix;
};

ModVipActionInfo actionInfo(ModVipAction action)
{
    switch (action)
    {
        case ModVipAction::AddModerator:
            return {
                "adding moderators",
                "Failed to add channel moderator - ",
            };

        case ModVipAction::RemoveModerator:
            return {
                "removing moderators",
                "Failed to remove channel moderator - ",
            };

        case ModVipAction::AddVIP:
            return {
                "adding VIP",
                "Failed to add VIP - ",
            };

        case ModVipAction::RemoveVIP:
            return {
                "removing VIP",
                "Failed to remove VIP - ",
            };

        case ModVipAction::AddLeadModerator:
            return {
                "adding lead moderator",
                "Failed to add lead moderator - ",
            };

        case ModVipAction::RemoveLeadModerator:
            return {
                "removing lead moderator",
                "Failed to remove lead moderator - ",
            };

        case ModVipAction::AddEditor:
            return {
                "adding editor",
                "Failed to add editor - ",
            };

        case ModVipAction::RemoveEditor:
            return {
                "removing editor",
                "Failed to remove editor - ",
            };
    }

    return {};
}

QString permissionMessage()
{
    return QStringLiteral(
        "This action needs the broadcaster or a confirmed lead moderator.");
}

QString broadcasterPermissionMessage()
{
    return QStringLiteral("This action needs the broadcaster account.");
}

QString normalizeGqlRoleError(ModVipAction action, const QString &target,
                              const QString &error)
{
    const auto info = actionInfo(action);
    const auto normalized =
        MoltorinoAuth::normalizeAuthError(info.authAction, error);
    const auto upper = normalized.toUpper();
    const auto lower = normalized.toLower();

    if (lower.contains("permission") || lower.contains("not authorized") ||
        lower.contains("not_authorized") || lower.contains("unauthorized") ||
        lower.contains("forbidden"))
    {
        if (action == ModVipAction::AddLeadModerator ||
            action == ModVipAction::RemoveLeadModerator ||
            action == ModVipAction::AddEditor ||
            action == ModVipAction::RemoveEditor)
        {
            return broadcasterPermissionMessage();
        }

        return permissionMessage();
    }

    switch (action)
    {
        case ModVipAction::AddModerator:
            if (upper.contains("ALREADY") && upper.contains("MOD"))
            {
                return QString("%1 is already a moderator of this channel.")
                    .arg(target);
            }
            if (upper.contains("VIP"))
            {
                return QString("%1 is currently a VIP, \"/unvip\" them and "
                               "retry this command.")
                    .arg(target);
            }
            break;

        case ModVipAction::RemoveModerator:
            if ((upper.contains("NOT") || upper.contains("MISSING")) &&
                upper.contains("MOD"))
            {
                return QString("%1 is not a moderator of this channel.")
                    .arg(target);
            }
            break;

        case ModVipAction::AddVIP:
            if (upper.contains("ALREADY") && upper.contains("VIP"))
            {
                return QString("%1 is already a VIP of this channel.")
                    .arg(target);
            }
            if (upper.contains("MODERATOR") || upper.contains("TARGET_IS_MOD"))
            {
                return QString("%1 is currently a moderator. Remove moderator "
                               "status before adding VIP.")
                    .arg(target);
            }
            break;

        case ModVipAction::RemoveVIP:
            if ((upper.contains("NOT") || upper.contains("MISSING")) &&
                upper.contains("VIP"))
            {
                return QString("%1 is not a VIP of this channel.").arg(target);
            }
            break;

        case ModVipAction::AddLeadModerator:
            if (upper.contains("ALREADY") || upper.contains("ROLE_ASSIGNED"))
            {
                return QString(
                           "%1 is already a lead moderator of this channel.")
                    .arg(target);
            }
            break;

        case ModVipAction::RemoveLeadModerator:
            if (upper.contains("UNASSIGNED") ||
                upper.contains("NOT_ASSIGNED") ||
                ((upper.contains("NOT") || upper.contains("MISSING")) &&
                 (upper.contains("LEAD") || upper.contains("ROLE") ||
                  upper.contains("MOD"))))
            {
                return QString("%1 is not a lead moderator of this channel.")
                    .arg(target);
            }
            break;

        case ModVipAction::AddEditor:
            if ((upper.contains("ALREADY") || upper.contains("EXISTS")) &&
                upper.contains("EDITOR"))
            {
                return QString("%1 is already an editor of this channel.")
                    .arg(target);
            }
            break;

        case ModVipAction::RemoveEditor:
            if ((upper.contains("NOT") || upper.contains("MISSING") ||
                 upper.contains("DOES_NOT_EXIST")) &&
                upper.contains("EDITOR"))
            {
                return QString("%1 is not an editor of this channel.")
                    .arg(target);
            }
            break;
    }

    return normalized;
}

void runGqlRoleMutation(ModVipAction action, const QString &channelId,
                        const QString &target, const QString &token,
                        std::function<void()> successCallback,
                        std::function<void(const QString &)> failureCallback)
{
    switch (action)
    {
        case ModVipAction::AddModerator:
            TwitchGql::modUser(channelId, target, token,
                               std::move(successCallback),
                               std::move(failureCallback));
            return;

        case ModVipAction::RemoveModerator:
            TwitchGql::unmodUser(channelId, target, token,
                                 std::move(successCallback),
                                 std::move(failureCallback));
            return;

        case ModVipAction::AddVIP:
            TwitchGql::grantVIP(channelId, target, token,
                                std::move(successCallback),
                                std::move(failureCallback));
            return;

        case ModVipAction::RemoveVIP:
            TwitchGql::revokeVIP(channelId, target, token,
                                 std::move(successCallback),
                                 std::move(failureCallback));
            return;

        case ModVipAction::AddLeadModerator:
            TwitchGql::assignLeadModerator(channelId, target, token,
                                           std::move(successCallback),
                                           std::move(failureCallback));
            return;

        case ModVipAction::RemoveLeadModerator:
            TwitchGql::unassignLeadModerator(channelId, target, token,
                                             std::move(successCallback),
                                             std::move(failureCallback));
            return;

        case ModVipAction::AddEditor:
            TwitchGql::addEditorUser(channelId, target, token,
                                     std::move(successCallback),
                                     std::move(failureCallback));
            return;

        case ModVipAction::RemoveEditor:
            TwitchGql::removeEditorUser(channelId, target, token,
                                        std::move(successCallback),
                                        std::move(failureCallback));
            return;
    }
}

QString successMessage(ModVipAction action, const QString &target)
{
    switch (action)
    {
        case ModVipAction::AddModerator:
            return QString("Added %1 as moderator.").arg(target);
        case ModVipAction::RemoveModerator:
            return QString("Removed moderator from %1.").arg(target);
        case ModVipAction::AddVIP:
            return QString("Added %1 as VIP.").arg(target);
        case ModVipAction::RemoveVIP:
            return QString("Removed VIP from %1.").arg(target);
        case ModVipAction::AddLeadModerator:
            return QString("Added %1 as lead moderator.").arg(target);
        case ModVipAction::RemoveLeadModerator:
            return QString("Removed lead moderator from %1.").arg(target);
        case ModVipAction::AddEditor:
            return QString("Added %1 as editor.").arg(target);
        case ModVipAction::RemoveEditor:
            return QString("Removed editor from %1.").arg(target);
    }
    return {};
}

QString usageForAction(ModVipAction action)
{
    switch (action)
    {
        case ModVipAction::AddLeadModerator:
            return QStringLiteral("Usage: \"/leadmod <username>\" - Grant lead "
                                  "moderator status.");
        case ModVipAction::RemoveLeadModerator:
            return QStringLiteral("Usage: \"/unleadmod <username>\" - Revoke "
                                  "lead moderator status.");
        case ModVipAction::AddEditor:
            return QStringLiteral(
                "Usage: \"/editor <username>\" - Add a channel editor.");
        case ModVipAction::RemoveEditor:
            return QStringLiteral(
                "Usage: \"/uneditor <username>\" - Remove a channel editor.");
        default:
            return {};
    }
}

bool actionNeedsTargetUserId(ModVipAction action)
{
    return action == ModVipAction::AddLeadModerator ||
           action == ModVipAction::RemoveLeadModerator;
}

bool isOwnerOnlyRoleAction(ModVipAction action)
{
    return actionNeedsTargetUserId(action) ||
           action == ModVipAction::AddEditor ||
           action == ModVipAction::RemoveEditor;
}

QString roleContextChangedMessage()
{
    return QStringLiteral("The selected Twitch account or channel changed. "
                          "Review the role action again.");
}

bool isCurrentGqlRoleActor(const TwitchChannel &channel, const QString &actorId,
                           const QString &roomId, const QString &token)
{
    return isCurrentTwitchRoleActor(channel, actorId, roomId) &&
           !token.isEmpty() && selectedRoleToken(actorId).token == token;
}

void updateKnownModeratorRole(const ChannelPtr &channel, ModVipAction action,
                              const QString &target)
{
    if (action == ModVipAction::AddModerator ||
        action == ModVipAction::RemoveModerator)
    {
        if (auto *twitch = dynamic_cast<TwitchChannel *>(channel.get()))
        {
            twitch->setKnownModeratorStatus(
                target, action == ModVipAction::AddModerator,
                QDateTime::currentDateTimeUtc());
        }
    }
}

template <typename Error>
QString helixRoleError(Error error, const QString &message,
                       const QString &target)
{
    if constexpr (std::is_same_v<Error, HelixAddChannelModeratorError>)
    {
        if (error == Error::TargetAlreadyModded)
        {
            return QStringLiteral("%1 is already a moderator of this channel.")
                .arg(target);
        }
        if (error == Error::TargetIsVIP)
        {
            return QStringLiteral(
                       "%1 is a VIP. Remove VIP before adding moderator.")
                .arg(target);
        }
    }
    if constexpr (std::is_same_v<Error, HelixRemoveChannelModeratorError>)
    {
        if (error == Error::TargetNotModded)
        {
            return QStringLiteral("%1 is not a moderator of this channel.")
                .arg(target);
        }
    }
    switch (error)
    {
        case Error::UserMissingScope:
            return QStringLiteral("Twitch is missing the required permission. "
                                  "Sign in to this account again.");
        case Error::UserNotAuthorized:
            return broadcasterPermissionMessage();
        case Error::Ratelimited:
            return QStringLiteral(
                "Twitch is rate limiting role changes. Try again shortly.");
        case Error::Forwarded:
            if (!message.isEmpty())
            {
                return message;
            }
            break;
        default:
            break;
    }
    return QStringLiteral("Twitch could not complete this role change.");
}

void runHelixRoleMutation(ModVipAction action, const QString &roomId,
                          const QString &targetId, const QString &targetLogin,
                          const std::function<void()> &onSuccess,
                          const std::function<void(const QString &)> &onFailure)
{
    const auto failure = [onFailure, targetLogin](auto error,
                                                  const QString &message) {
        onFailure(helixRoleError(error, message, targetLogin));
    };
    switch (action)
    {
        case ModVipAction::AddModerator:
            getHelix()->addChannelModerator(roomId, targetId, onSuccess,
                                            failure);
            return;
        case ModVipAction::RemoveModerator:
            getHelix()->removeChannelModerator(roomId, targetId, onSuccess,
                                               failure);
            return;
        case ModVipAction::AddVIP:
            getHelix()->addChannelVIP(roomId, targetId, onSuccess, failure);
            return;
        case ModVipAction::RemoveVIP:
            getHelix()->removeChannelVIP(roomId, targetId, onSuccess, failure);
            return;
        default:
            onFailure(broadcasterPermissionMessage());
    }
}

void addRoleFailureMessage(const ChannelPtr &channel, ModVipAction action,
                           const QString &target, const QString &error)
{
    runInGuiThread([channel, action, target, error] {
        if (channel != nullptr)
        {
            const auto info = actionInfo(action);
            channel->addSystemMessage(
                info.failurePrefix +
                normalizeGqlRoleError(action, target, error));
        }
    });
}

void runElevatedRoleMutation(const ChannelPtr &channel, ModVipAction action,
                             const QString &channelId,
                             const QString &targetValue,
                             const QString &targetDisplay, const QString &token)
{
    runGqlRoleMutation(
        action, channelId, targetValue, token,
        [channel, action, targetValue, targetDisplay] {
            runInGuiThread([channel, action, targetValue,
                            message = successMessage(action, targetDisplay)] {
                if (channel != nullptr && !message.isEmpty())
                {
                    updateKnownModeratorRole(channel, action, targetValue);
                    channel->addSystemMessage(message);
                }
            });
        },
        [channel, action, targetDisplay](const QString &error) {
            addRoleFailureMessage(channel, action, targetDisplay, error);
        });
}

QString runElevatedRoleCommand(const CommandContext &ctx, ModVipAction action)
{
    if (ctx.channel == nullptr)
    {
        return "";
    }

    if (ctx.twitchChannel == nullptr)
    {
        ctx.channel->addSystemMessage(
            "This role command only works in Twitch channels.");
        return "";
    }

    if (ctx.words.size() < 2)
    {
        ctx.channel->addSystemMessage(usageForAction(action));
        return "";
    }

    const auto channelId = ctx.twitchChannel->roomId();
    if (channelId.isEmpty())
    {
        ctx.channel->addSystemMessage(
            "Channel ID is still loading. Try again in a moment.");
        return "";
    }

    const auto actorId = selectedRoleActorId();
    if (!isCurrentTwitchRoleActor(*ctx.twitchChannel, actorId, channelId) ||
        actorId != channelId)
    {
        ctx.channel->addSystemMessage(broadcasterPermissionMessage());
        return "";
    }

    const auto channelName = ctx.twitchChannel->getName();
    const auto auth = selectedRoleToken(actorId);
    if (!auth.hasToken())
    {
        ctx.channel->addSystemMessage("Save the selected broadcaster account "
                                      "in Authentication settings.");
        return "";
    }

    auto target = ctx.words.at(1).trimmed();
    stripChannelName(target);
    if (target.isEmpty())
    {
        ctx.channel->addSystemMessage(usageForAction(action));
        return "";
    }

    auto [targetLogin, targetUserId] = parseUserNameOrID(target);
    if (targetLogin.isEmpty() && targetUserId.isEmpty())
    {
        ctx.channel->addSystemMessage(usageForAction(action));
        return "";
    }
    if (!targetUserId.isEmpty() && !isTwitchRoleUserId(targetUserId))
    {
        ctx.channel->addSystemMessage("Invalid Twitch user ID.");
        return "";
    }
    if (!targetLogin.isEmpty())
    {
        targetLogin = targetLogin.trimmed().toLower();
        if (!twitchUserNameRegexp().match(targetLogin).hasMatch())
        {
            ctx.channel->addSystemMessage(
                QString("Invalid Twitch username: %1").arg(targetLogin));
            return "";
        }
    }

    if (actionNeedsTargetUserId(action))
    {
        if (!targetUserId.isEmpty())
        {
            if (targetUserId == channelId)
            {
                ctx.channel->addSystemMessage(
                    "The broadcaster already owns the channel.");
                return "";
            }

            runElevatedRoleMutation(ctx.channel, action, channelId,
                                    targetUserId, targetUserId, auth.token);
            return "";
        }

        TwitchGql::getUserByLogin(
            targetLogin, auth.token,
            [channel{ctx.channel}, action, channelId, actorId, targetLogin,
             token = auth.token](std::optional<GqlUser> user) {
                runInGuiThread([channel, action, channelId, actorId,
                                targetLogin, token, user = std::move(user)] {
                    const auto *twitch =
                        dynamic_cast<TwitchChannel *>(channel.get());
                    if (!twitch || !isCurrentGqlRoleActor(*twitch, actorId,
                                                          channelId, token))
                    {
                        channel->addSystemMessage(roleContextChangedMessage());
                        return;
                    }
                    if (!user || !isTwitchRoleUserId(user->id))
                    {
                        channel->addSystemMessage(
                            QString("Could not look up user: %1.")
                                .arg(targetLogin));
                        return;
                    }
                    if (user->id == channelId)
                    {
                        channel->addSystemMessage(
                            "The broadcaster already owns the channel.");
                        return;
                    }
                    const auto display = user->displayName.isEmpty()
                                             ? user->login
                                             : user->displayName;
                    runElevatedRoleMutation(channel, action, channelId,
                                            user->id, display, token);
                });
            },
            [channel{ctx.channel}, action, targetLogin](const QString &error) {
                addRoleFailureMessage(channel, action, targetLogin, error);
            });
        return "";
    }

    if (targetLogin.isEmpty())
    {
        ctx.channel->addSystemMessage("This command needs a Twitch username.");
        return "";
    }

    if (targetLogin.compare(channelName, Qt::CaseInsensitive) == 0)
    {
        ctx.channel->addSystemMessage(
            "The broadcaster already owns the channel.");
        return "";
    }

    runElevatedRoleMutation(ctx.channel, action, channelId, targetLogin,
                            targetLogin, auth.token);
    return "";
}

}  // namespace

bool isCurrentTwitchRoleActor(const TwitchChannel &channel,
                              const QString &expectedActorId,
                              const QString &expectedRoomId)
{
    return isTwitchRoleUserId(expectedActorId) &&
           isTwitchRoleUserId(expectedRoomId) &&
           !channel.isReadingAnonymously() &&
           channel.roomId() == expectedRoomId &&
           selectedRoleActorId() == expectedActorId;
}

void loadUsercardRoleStatus(const ChannelPtr &channel,
                            const QString &targetUserId,
                            const QString &actorUserId,
                            const QString &expectedRoomId,
                            std::function<void(UsercardRoleStatus)> onComplete)
{
    runInGuiThread([channel, targetUserId, actorUserId, expectedRoomId,
                    onComplete = std::move(onComplete)]() mutable {
        const auto twitch = std::dynamic_pointer_cast<TwitchChannel>(channel);
        if (!twitch || actorUserId != expectedRoomId ||
            !isCurrentTwitchRoleActor(*twitch, actorUserId, expectedRoomId) ||
            !isTwitchRoleUserId(targetUserId) || targetUserId == expectedRoomId)
        {
            // Twitch restricts the membership endpoints to the broadcaster.
            onComplete({});
            return;
        }

        const auto actor = getApp()->getAccounts()->twitch.getCurrent();
        const auto token = actor->getOAuthToken();
        const auto clientId = actor->getOAuthClient();
        if (token.isEmpty() || clientId.isEmpty())
        {
            onComplete({});
            return;
        }

        struct Request {
            UsercardRoleStatus status;
            int pending = 2;
        };
        const auto request = std::make_shared<Request>();
        const auto complete = [request, twitch, actor, token, clientId,
                               actorUserId, expectedRoomId,
                               onComplete = std::move(onComplete)](
                                  std::optional<bool> UsercardRoleStatus::*field,
                                  std::optional<bool> value) {
            runInGuiThread([=] {
                request->status.*field = value;
                if (--request->pending != 0)
                {
                    return;
                }
                if (!isCurrentTwitchRoleActor(*twitch, actorUserId,
                                              expectedRoomId) ||
                    getApp()->getAccounts()->twitch.getCurrent() != actor ||
                    actor->getOAuthToken() != token ||
                    actor->getOAuthClient() != clientId)
                {
                    onComplete({});
                    return;
                }
                auto &status = request->status;
                if (status.moderator == true && status.vip == true)
                {
                    // Two separate reads can straddle a role change. Twitch
                    // does not assign both roles to the same person in a room.
                    onComplete({});
                    return;
                }
                // Get Moderators covers everyone allowed to moderate but does
                // not distinguish a lead moderator from a regular moderator.
                if (status.moderator == false)
                {
                    status.leadModerator = false;
                }
                onComplete(status);
            });
        };
        getHelix()->getChannelRoleAssignment(
            HelixChannelRole::Moderator, expectedRoomId, targetUserId,
            [complete](auto value) {
                complete(&UsercardRoleStatus::moderator, value);
            });
        getHelix()->getChannelRoleAssignment(
            HelixChannelRole::VIP, expectedRoomId, targetUserId,
            [complete](auto value) { complete(&UsercardRoleStatus::vip, value); });
    });
}

void runUsercardRoleAction(const ChannelPtr &channel, ModVipAction action,
                           const QString &targetLogin,
                           const QString &targetUserId,
                           const QString &actorUserId,
                           const QString &expectedRoomId,
                           std::function<void()> onSuccess,
                           std::function<void(const QString &)> onFailure)
{
    const auto twitch = std::dynamic_pointer_cast<TwitchChannel>(channel);
    if (!twitch ||
        !isCurrentTwitchRoleActor(*twitch, actorUserId, expectedRoomId))
    {
        onFailure(roleContextChangedMessage());
        return;
    }
    const auto login = targetLogin.trimmed().toLower();
    if (!twitchUserLoginRegexp().match(login).hasMatch() ||
        !isTwitchRoleUserId(targetUserId) || targetUserId == actorUserId ||
        targetUserId == expectedRoomId)
    {
        onFailure(QStringLiteral("Choose a verified Twitch user other than "
                                 "yourself or the channel owner."));
        return;
    }

    const auto success = [channel, action, login,
                          onSuccess = std::move(onSuccess)] {
        runInGuiThread([channel, action, login, onSuccess] {
            updateKnownModeratorRole(channel, action, login);
            onSuccess();
        });
    };
    const auto failure = [onFailure =
                              std::move(onFailure)](const QString &message) {
        runInGuiThread([onFailure, message] {
            onFailure(message);
        });
    };
    const bool isOwner = actorUserId == expectedRoomId;
    const bool isOwnerOnly = isOwnerOnlyRoleAction(action);
    if (isOwner && !isOwnerOnly)
    {
        runHelixRoleMutation(action, expectedRoomId, targetUserId, login,
                             success, failure);
        return;
    }
    if (!isOwner && isOwnerOnly)
    {
        failure(broadcasterPermissionMessage());
        return;
    }

    const auto auth = selectedRoleToken(actorUserId);
    if (!auth.hasToken())
    {
        failure(QStringLiteral("Save the selected Twitch account under "
                               "Authentication to change this role."));
        return;
    }

    const auto gqlFailure = [action, login, failure](const QString &error) {
        failure(normalizeGqlRoleError(action, login, error));
    };
    const auto isCurrent = [twitch, actorUserId, expectedRoomId,
                            token = auth.token] {
        return isCurrentGqlRoleActor(*twitch, actorUserId, expectedRoomId,
                                     token);
    };
    const auto dispatch = [isCurrent, action, expectedRoomId,
                           token = auth.token, success, failure,
                           gqlFailure](const QString &value) {
        if (!isCurrent())
        {
            failure(roleContextChangedMessage());
            return;
        }
        runGqlRoleMutation(action, expectedRoomId, value, token, success,
                           gqlFailure);
    };

    if (actionNeedsTargetUserId(action))
    {
        dispatch(targetUserId);
        return;
    }

    // Some existing Twitch web operations accept a login rather than an ID.
    // Check that the reviewed login still resolves to the reviewed user first.
    const auto verifyTarget = [isCurrent, login, targetUserId,
                               token = auth.token, dispatch, failure,
                               gqlFailure] {
        if (!isCurrent())
        {
            failure(roleContextChangedMessage());
            return;
        }
        TwitchGql::getUserByLogin(
            login, token,
            [login, targetUserId, dispatch,
             failure](std::optional<GqlUser> user) {
                runInGuiThread([login, targetUserId, dispatch, failure,
                                user = std::move(user)] {
                    if (!user || user->id != targetUserId ||
                        user->login.compare(login, Qt::CaseInsensitive) != 0)
                    {
                        failure(
                            QStringLiteral("This Twitch login no longer "
                                           "identifies the reviewed account."));
                        return;
                    }
                    dispatch(login);
                });
            },
            gqlFailure);
    };
    if (isOwner)
    {
        verifyTarget();
        return;
    }

    TwitchGql::getChannelSelfData(
        twitch->getName(), expectedRoomId, auth.token,
        [verifyTarget, failure](GqlChannelSelfData data) {
            runInGuiThread([data, verifyTarget, failure] {
                if (!data.isLeadModerator)
                {
                    failure(permissionMessage());
                    return;
                }
                verifyTarget();
            });
        },
        gqlFailure);
}

bool tryRunModVipActionWithLeadModGql(const CommandContext &ctx,
                                      const QString &target,
                                      ModVipAction action)
{
    if (ctx.channel == nullptr || ctx.twitchChannel == nullptr)
    {
        return false;
    }

    const auto roomId = ctx.twitchChannel->roomId();
    if (roomId.isEmpty())
    {
        ctx.channel->addSystemMessage(
            "Channel ID is still loading. Try again in a moment.");
        return true;
    }

    const auto actorId = selectedRoleActorId();
    if (!isCurrentTwitchRoleActor(*ctx.twitchChannel, actorId, roomId))
    {
        ctx.channel->addSystemMessage(permissionMessage());
        return true;
    }
    if (actorId == roomId)
    {
        return false;
    }

    const auto login = target.trimmed().toLower();
    if (!twitchUserLoginRegexp().match(login).hasMatch())
    {
        ctx.channel->addSystemMessage(
            QStringLiteral("Enter a valid Twitch username."));
        return true;
    }

    const auto auth = selectedRoleToken(actorId);
    if (!auth.hasToken())
    {
        ctx.channel->addSystemMessage("A lead moderator must save the selected "
                                      "Twitch account under Authentication.");
        return true;
    }

    TwitchGql::getChannelSelfData(
        ctx.twitchChannel->getName(), roomId, auth.token,
        [channel = ctx.channel, action, login, actorId, roomId,
         token = auth.token](GqlChannelSelfData data) {
            runInGuiThread(
                [channel, action, login, actorId, roomId, token, data] {
                    const auto *twitch =
                        dynamic_cast<TwitchChannel *>(channel.get());
                    if (!twitch ||
                        !isCurrentGqlRoleActor(*twitch, actorId, roomId, token))
                    {
                        channel->addSystemMessage(roleContextChangedMessage());
                        return;
                    }
                    if (!data.isLeadModerator)
                    {
                        channel->addSystemMessage(permissionMessage());
                        return;
                    }
                    runElevatedRoleMutation(channel, action, roomId, login,
                                            login, token);
                });
        },
        [channel = ctx.channel, action, login](const QString &error) {
            addRoleFailureMessage(channel, action, login, error);
        });

    return true;
}

QString addLeadModerator(const CommandContext &ctx)
{
    return runElevatedRoleCommand(ctx, ModVipAction::AddLeadModerator);
}

QString removeLeadModerator(const CommandContext &ctx)
{
    return runElevatedRoleCommand(ctx, ModVipAction::RemoveLeadModerator);
}

QString addEditor(const CommandContext &ctx)
{
    return runElevatedRoleCommand(ctx, ModVipAction::AddEditor);
}

QString removeEditor(const CommandContext &ctx)
{
    return runElevatedRoleCommand(ctx, ModVipAction::RemoveEditor);
}

}  // namespace chatterino::commands
