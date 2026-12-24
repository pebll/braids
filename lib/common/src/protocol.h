// protocol.h
//
// Copyright (c) 2020-2026 Kristofer Berggren
// All rights reserved.
//
// nchat is distributed under the MIT license, see LICENSE for details.

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

class RequestMessage;
class ServiceMessage;

// Protocol interface
enum ProtocolFeature
{
  FeatureNone = 0,
  FeatureAutoGetChatsOnLogin = (1 << 0),
  FeatureTypingTimeout = (1 << 1),
  FeatureEditMessagesWithinTwoDays = (1 << 2),
  FeatureEditMessagesWithinFifteenMins = (1 << 3),
  FeatureLimitedReactions = (1 << 4),
  FeatureMarkReadEveryView = (1 << 5),
  FeatureAutoGetContactsOnLogin = (1 << 6),
  FeaturePinChat = (1 << 7),
  FeatureArchiveChat = (1 << 8),
  FeaturePinMessage = (1 << 9),
  FeaturePresenceRequiresOnline = (1 << 10),
  FeatureEditMessagesAnytime = (1 << 11), // braids extension
  FeatureAvatars = (1 << 12), // braids extension: handles GetAvatarRequest
  FeatureDescriptions = (1 << 13), // braids extension: handles GetDescriptionRequest
  FeatureJoinChat = (1 << 14), // braids extension: handles JoinChatRequest
  FeatureCreateGroup = (1 << 15), // braids extension: handles CreateGroupRequest
  FeaturePolls = (1 << 16), // braids extension: sends polls (ChatMessage.poll), handles VotePollRequest
  FeatureEditMembers = (1 << 17), // braids extension: handles EditMembersRequest, fills NewGroupMembersNotify.canAdd/canRemove
  FeatureReplyPrivately = (1 << 18), // braids extension: sends ChatMessage.quotedChatId (a reply quoting another chat's message)
  FeatureDeviceSecurity = (1 << 19), // braids extension: handles DeviceSecurityRequest, sends DeviceSecurityNotify
  FeatureSetDescription = (1 << 20), // braids extension: handles SetDescriptionRequest
  FeatureMuteChat = (1 << 21), // braids extension: handles MuteChatRequest (the messenger's own setting)
  FeatureMarkUnread = (1 << 22), // braids extension: handles MarkUnreadRequest, sends UpdateMarkedUnreadNotify
};

// Interactive authentication (account setup and re-login), braids extension.
// Protocols do not talk to the terminal directly; they describe each step as an
// AuthPrompt and pass it to the AuthHandler of the protocol instance (or, when
// none is set, to the terminal fallback in AuthUtil, lib/ncutil).
enum AuthStep
{
  AuthStepInput = 0, // ask the user for a value (blocking)
  AuthStepQr = 1,    // show qr code with payload in data (non-blocking)
  AuthStepInfo = 2,  // show informational text, e.g. a pairing code in data (non-blocking)
  AuthStepError = 3, // show an error message (non-blocking)
};

// Well-known AuthPrompt fields
static const std::string s_AuthFieldPhone = "phone";
static const std::string s_AuthFieldCode = "code";
static const std::string s_AuthFieldPassword = "password";
static const std::string s_AuthFieldUserId = "userId";
static const std::string s_AuthFieldHomeserver = "homeserver";
static const std::string s_AuthFieldRecoveryKey = "recoveryKey";
static const std::string s_AuthFieldFirstName = "firstName";
static const std::string s_AuthFieldLastName = "lastName";
static const std::string s_AuthFieldPasskeyResponse = "passkeyResponse";
static const std::string s_AuthFieldConfirm = "confirm";

struct AuthPrompt
{
  AuthStep step = AuthStepInput;
  std::string field;       // input: one of s_AuthField*
  std::string message;     // human readable label, instructions or error text
  std::string data;        // qr payload, pairing code, or default value for input
  bool isSecret = false;   // input must be masked and never logged
  bool isOptional = false; // input may be left empty (skip)
};

class AuthHandler
{
public:
  virtual ~AuthHandler() { }

  // Ask the user for input; blocks until it is available. Returns false if the
  // user cancelled the authentication.
  virtual bool Input(const AuthPrompt& p_Prompt, std::string& p_Value) = 0;

  // Show a non-blocking step (qr, info, error).
  virtual void Show(const AuthPrompt& p_Prompt) = 0;

  // True once the user cancelled; protocols waiting for something else than
  // input (e.g. a qr scan) poll it to abort the setup.
  virtual bool IsCancelled() const { return false; }
};

class Protocol
{
public:
  Protocol()
  {
  }

  virtual ~Protocol()
  {
  }

  virtual std::string GetProfileId() const = 0;
  virtual std::string GetProfileDisplayName() const = 0;
  virtual bool HasFeature(ProtocolFeature p_ProtocolFeature) const = 0;
  virtual bool IsGroupChat(const std::string& p_ChatId) const = 0;
  virtual std::string GetSelfId() const = 0;

  virtual bool SetupProfile(const std::string& p_ProfilesDir, std::string& p_ProfileId) = 0;
  virtual bool LoadProfile(const std::string& p_ProfilesDir, const std::string& p_ProfileId) = 0;
  virtual bool CloseProfile() = 0;

  virtual bool Login() = 0;
  virtual bool Logout() = 0;

  // braids extension: ends this device's session at the messenger (the linked
  // device disappears from the phone / session list), for account removal.
  // Blocking with a timeout, best effort; called before Logout().
  virtual bool Unlink()
  {
    return false;
  }

  virtual void SendRequest(std::shared_ptr<RequestMessage> p_Request) = 0;
  virtual void SetMessageHandler(const std::function<void(std::shared_ptr<ServiceMessage>)>& p_MessageHandler) = 0;

  // Set before SetupProfile() / Login(); used for setup and for prompts at runtime.
  void SetAuthHandler(std::shared_ptr<AuthHandler> p_AuthHandler)
  {
    m_AuthHandler = p_AuthHandler;
  }

  std::shared_ptr<AuthHandler> GetAuthHandler() const
  {
    return m_AuthHandler;
  }

protected:
  std::shared_ptr<AuthHandler> m_AuthHandler;
};

// Request and notify message types
enum MessageType
{
  UnknownType = 0,
  // Request messages
  RequestMessageType,
  GetContactsRequestType,
  GetChatsRequestType,
  GetStatusRequestType,
  GetMessageRequestType,
  GetMessagesRequestType,
  SendMessageRequestType,
  EditMessageRequestType,
  DeferNotifyRequestType,
  DeferGetChatDetailsRequestType,
  DeferGetUserDetailsRequestType,
  DownloadFileRequestType,
  DeferDownloadFileRequestType,
  MarkMessageReadRequestType,
  DeleteMessageRequestType,
  DeleteChatRequestType,
  ArchiveChatRequestType,
  PinChatRequestType,
  PinMessageRequestType,
  SendTypingRequestType,
  SetStatusRequestType,
  CreateChatRequestType,
  SetCurrentChatRequestType,
  DeferGetSponsoredMessagesRequestType,
  GetAvailableReactionsRequestType,
  SendReactionRequestType,
  GetUnreadReactionsRequestType,
  ReinitRequestType,
  FindMessageRequestType,
  GetGroupMembersRequestType,
  GetAvatarRequestType, // braids extension
  GetDescriptionRequestType, // braids extension
  JoinChatRequestType, // braids extension
  CreateGroupRequestType, // braids extension
  ReconnectRequestType, // braids extension
  VotePollRequestType, // braids extension
  EditMembersRequestType, // braids extension
  DeviceSecurityRequestType, // braids extension
  SetDescriptionRequestType, // braids extension
  MuteChatRequestType, // braids extension
  MarkUnreadRequestType, // braids extension
  // Service messages
  ServiceMessageType,
  NewContactsNotifyType,
  NewChatsNotifyType,
  NewMessagesNotifyType,
  SendMessageNotifyType,
  ConnectNotifyType,
  MarkMessageReadNotifyType,
  DeleteMessageNotifyType,
  SendTypingNotifyType,
  SetStatusNotifyType,
  CreateChatNotifyType,
  ReceiveTypingNotifyType,
  ReceiveStatusNotifyType,
  NewMessageStatusNotifyType,
  NewMessageIsPinnedNotifyType,
  NewMessageFileNotifyType,
  DeleteChatNotifyType,
  UpdateMuteNotifyType,
  ProtocolUiControlNotifyType,
  RequestAppExitNotifyType,
  NewMessageReactionsNotifyType,
  AvailableReactionsNotifyType,
  FindMessageNotifyType,
  UpdatePinNotifyType,
  NewGroupMembersNotifyType,
  UpdateArchivedNotifyType,
  MoveChatNotifyType,
  NewAvatarNotifyType, // braids extension
  NewDescriptionNotifyType, // braids extension
  JoinChatNotifyType, // braids extension
  CreateGroupNotifyType, // braids extension
  NewPollNotifyType, // braids extension
  EditMembersNotifyType, // braids extension
  DeviceSecurityNotifyType, // braids extension
  SetDescriptionNotifyType, // braids extension
  UpdateMarkedUnreadNotifyType, // braids extension
  PinMessageFailedNotifyType, // braids extension
};

struct ContactInfo
{
  std::string id;
  std::string name;
  std::string phone; // without leading '+' prefix (added by UI layer)
  bool isSelf = false;
  bool isAlias = false; // only used by wmchat
};

struct ChatInfo
{
  std::string id;
  bool isUnread = false;
  bool isUnreadMention = false; // only required for tgchat
  bool isMuted = false;
  bool isPinned = false;
  bool isArchived = false;
  bool isInvite = false; // braids extension: invited, not joined yet (Matrix)
  int64_t lastMessageTime = -1;
};

enum FileStatus
{
  FileStatusNone = -1,
  FileStatusNotDownloaded = 0,
  FileStatusDownloaded = 1,
  FileStatusDownloading = 2,
  FileStatusDownloadFailed = 3,
};

struct FileInfo
{
  FileStatus fileStatus = FileStatusNone;
  std::string fileId;
  std::string filePath;
  std::string fileType;
};

// ensure CacheUtil and Serialization are up-to-date after modifying Reactions
static const std::string s_ReactionsSelfId = "You";
struct Reactions
{
  bool needConsolidationWithCache = false; // true = need consolidation with cache before usage
  bool updateCountBasedOnSender = false; // true = need to update emojiCount based on senderEmoji
  bool replaceCount = false; // true = replace emoji counts
  bool replaceSenders = false; // true = senderEmojis is the complete list, replacing the cached one (braids extension)
  std::map<std::string, std::string> senderEmojis;
  std::map<std::string, size_t> emojiCounts;

  bool operator==(const Reactions& p_Other) const
  {
    if (senderEmojis != p_Other.senderEmojis) return false;

    if (emojiCounts != p_Other.emojiCounts) return false;

    return true;
  }

  bool operator!=(const Reactions& p_Other) const
  {
    return (*this == p_Other);
  }
};

struct ChatMessage
{
  std::string id;
  std::string senderId;
  std::string text;
  std::string quotedId;
  std::string quotedText;
  std::string quotedSender;
  std::string quotedChatId; // braids extension: the quoted message is in this other chat (reply privately)
  std::string fileInfo;
  std::string link; // only required for tgchat, sponsored msg, not db cached
  std::map<std::string, std::string> mentions; // displayName -> userId, not db cached
  Reactions reactions;
  int64_t timeSent = -1;
  bool isOutgoing = true;
  bool isRead = false;
  bool isEdited = false;
  bool isDeleted = false;
  bool isPinned = false;
  bool hasMention = false; // only required for tgchat, not db cached
  // braids extension: a poll, as JSON (empty: not a poll). Received:
  //   {"question", "options": [{"id", "text"}], "multiple", "closed", "anonymous"}
  //   plus, where the server counts the votes, "counts": {optionId: n},
  //   "own": [optionId], "total": n; else the votes come as NewPollNotify.
  // Sent (SendMessageRequest): {"question", "options": [{"text"}], "multiple"}
  std::string poll;
  std::string pollVotes; // set by braidsd only: {voterId: [optionId]}, db cached
};

enum DownloadFileAction
{
  DownloadFileActionNone = 0,
  DownloadFileActionOpen = 1,
  DownloadFileActionSave = 2,
};

// Request messages
class RequestMessage
{
public:
  virtual ~RequestMessage() { }
  virtual MessageType GetMessageType() const { return RequestMessageType; }
};

class GetContactsRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return GetContactsRequestType; }
};

class GetChatsRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return GetChatsRequestType; }
  std::unordered_set<std::string> chatIds; // optionally fetch only specified chats
};

class GetStatusRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return GetStatusRequestType; }
  std::string userId;
};

class GetMessageRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return GetMessageRequestType; }
  std::string chatId;
  std::string msgId;
  bool cached = true; // try cache before fetch
};

class GetMessagesRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return GetMessagesRequestType; }
  std::string chatId;
  std::string fromMsgId;
  int32_t limit;
};

class SendMessageRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return SendMessageRequestType; }
  std::string chatId;
  ChatMessage chatMessage;
  bool isVoice = false; // braids: send the (Ogg/Opus) audio file as a voice note
};

class EditMessageRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return EditMessageRequestType; }
  std::string chatId;
  std::string msgId;
  ChatMessage chatMessage;
};

class MarkMessageReadRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return MarkMessageReadRequestType; }
  std::string chatId;
  std::string senderId; // only required for wmchat
  std::string msgId;
  bool readAllReactions = false;
};

class DeleteMessageRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return DeleteMessageRequestType; }
  std::string chatId;
  std::string senderId; // only required for wmchat
  std::string msgId;
};

class DeleteChatRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return DeleteChatRequestType; }
  std::string chatId;
};

class ArchiveChatRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return ArchiveChatRequestType; }
  std::string chatId;
  bool isArchived = false;
};

class PinChatRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return PinChatRequestType; }
  std::string chatId;
  bool isPinned = false;
};

// braids extension: mutes a chat in the messenger, answered by an
// UpdateMuteNotify once done
class MuteChatRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return MuteChatRequestType; }
  std::string chatId;
  bool isMuted = false;
};

// braids extension: sets or clears the messenger's "marked as unread"
class MarkUnreadRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return MarkUnreadRequestType; }
  std::string chatId;
  bool isUnread = false;
};

class PinMessageRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return PinMessageRequestType; }
  std::string chatId;
  std::string senderId; // only required for wmchat
  std::string msgId;
  bool isPinned = false;
};

class SendTypingRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return SendTypingRequestType; }
  std::string chatId;
  bool isTyping = false;
};

class SetStatusRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return SetStatusRequestType; }
  bool isOnline = false;
};

class CreateChatRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return CreateChatRequestType; }
  std::string userId;
};

class DeferNotifyRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return DeferNotifyRequestType; }
  std::shared_ptr<ServiceMessage> serviceMessage;
};

class DeferGetChatDetailsRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return DeferGetChatDetailsRequestType; }
  std::vector<std::string> chatIds;
  bool isGetTypeOnly = false;
};

class DeferGetUserDetailsRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return DeferGetUserDetailsRequestType; }
  std::vector<std::string> userIds;
};

class DownloadFileRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return DownloadFileRequestType; }
  std::string chatId;
  std::string msgId;
  std::string fileId;
  DownloadFileAction downloadFileAction = DownloadFileActionNone;
};

class DeferDownloadFileRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return DeferDownloadFileRequestType; }
  std::string chatId;
  std::string msgId;
  std::string fileId;
  std::string downloadId;
  DownloadFileAction downloadFileAction = DownloadFileActionNone;
};

class SetCurrentChatRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return SetCurrentChatRequestType; }
  std::string chatId;
};

class DeferGetSponsoredMessagesRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return DeferGetSponsoredMessagesRequestType; }
  std::string chatId;
};

class GetAvailableReactionsRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return GetAvailableReactionsRequestType; }
  std::string chatId;
  std::string msgId;
};

class SendReactionRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return SendReactionRequestType; }
  std::string chatId;
  std::string senderId; // only required for wmchat
  std::string msgId;
  std::string emoji;
  std::string prevEmoji; // only required for tgchat, to clear reaction
};

class GetUnreadReactionsRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return GetUnreadReactionsRequestType; }
  std::string chatId;
};

class ReinitRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return ReinitRequestType; }
};

// braids extension: drop the connection and connect again now, e.g. after
// the computer woke up or the network came back (a connection that died
// meanwhile is otherwise noticed only by a keep-alive timeout)
class ReconnectRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return ReconnectRequestType; }
};

// braids extension: vote in a poll (msgId); optionIds empty retracts the
// vote. The texts and the poll's sender are given for protocols that need them
// (WhatsApp).
class VotePollRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return VotePollRequestType; }
  std::string chatId;
  std::string msgId;
  std::string pollSenderId;
  bool pollIsOutgoing = false;
  std::vector<std::string> optionIds;
  std::vector<std::string> optionTexts; // of optionIds
};

class FindMessageRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return FindMessageRequestType; }
  std::string chatId;
  std::string fromMsgId;
  std::string lastMsgId;
  std::string findText;
  std::string findMsgId;
  bool findPinned = false;
};

class GetGroupMembersRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return GetGroupMembersRequestType; }
  std::string chatId;
};

// Profile picture of a user or chat (for a one-to-one chat the other user's),
// answered with NewAvatarNotify. Protocols cache the image under their
// profile dir and may answer from there. With full the picture in the best
// resolution the protocol has (for the picture viewer), answered with a
// NewAvatarNotify with full set; else a small one for the avatar circles.
class GetAvatarRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return GetAvatarRequestType; }
  std::string id; // user id or chat id
  bool full = false;
};

// Description of a group or a user's bio ("about"; for a one-to-one chat the
// other user's), answered with NewDescriptionNotify.
class GetDescriptionRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return GetDescriptionRequestType; }
  std::string id; // user id or chat id
};

// Join a group / channel / room by invite link, public name or address
// (protocol specific, e.g. https://t.me/+abc, @name, https://chat.whatsapp.com/abc,
// #room:server), answered with JoinChatNotify. The chat itself arrives as for
// any new chat (NewChatsNotify).
class JoinChatRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return JoinChatRequestType; }
  std::string link;
};

// A new group with the given members (user ids as in contacts), braids
// extension. Answered with CreateGroupNotify.
class CreateGroupRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return CreateGroupRequestType; }
  std::string name;
  std::vector<std::string> userIds;
};

// Add members to a group (Matrix: invite) or remove them (Matrix: kick),
// braids extension. Answered with EditMembersNotify; on success the protocol
// also sends the new member list (NewGroupMembersNotify).
class EditMembersRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return EditMembersRequestType; }
  std::string chatId;
  std::vector<std::string> userIds;
  bool remove = false;
};

// Device verification and the recovery key (Matrix), braids extension
// (FeatureDeviceSecurity). Actions: "verify" starts a verification with the
// own other devices; "accept", "confirm" (the emojis match), "mismatch" and
// "cancel" act on the verification txnId; "recoveryKey" asks for the
// recovery key now; "askRecovery" with value "1" or "0" turns the recovery
// key prompt at start on or off. Progress comes as DeviceSecurityNotify.
class DeviceSecurityRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return DeviceSecurityRequestType; }
  std::string action;
  std::string txnId;
  std::string value;
};

// Change a group's description (Matrix: the room topic), braids extension.
// Answered with SetDescriptionNotify.
class SetDescriptionRequest : public RequestMessage
{
public:
  virtual MessageType GetMessageType() const { return SetDescriptionRequestType; }
  std::string chatId;
  std::string description; // empty: none
};

// Service messages
class ServiceMessage
{
public:
  explicit ServiceMessage(const std::string& p_ProfileId)
    : profileId(p_ProfileId) { }
  virtual ~ServiceMessage() { }
  virtual MessageType GetMessageType() const { return ServiceMessageType; }
  std::string profileId;
};

class NewContactsNotify : public ServiceMessage
{
public:
  explicit NewContactsNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return NewContactsNotifyType; }
  bool fullSync = false;
  std::vector<ContactInfo> contactInfos;
};

class NewChatsNotify : public ServiceMessage
{
public:
  explicit NewChatsNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return NewChatsNotifyType; }
  bool success = false;
  std::vector<ChatInfo> chatInfos;
};

class NewMessagesNotify : public ServiceMessage
{
public:
  explicit NewMessagesNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return NewMessagesNotifyType; }
  bool success = false;
  std::string chatId;
  std::vector<ChatMessage> chatMessages;
  std::string fromMsgId;
  bool cached = false;
  bool sequence = false;
};

class SendMessageNotify : public ServiceMessage
{
public:
  explicit SendMessageNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return SendMessageNotifyType; }
  bool success = false;
  std::string chatId;
  ChatMessage chatMessage;
};

class ConnectNotify : public ServiceMessage
{
public:
  explicit ConnectNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return ConnectNotifyType; }
  bool success = false;
};

class MarkMessageReadNotify : public ServiceMessage
{
public:
  explicit MarkMessageReadNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return MarkMessageReadNotifyType; }
  bool success = false;
  std::string chatId;
  std::string msgId;
};

class DeleteMessageNotify : public ServiceMessage
{
public:
  explicit DeleteMessageNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return DeleteMessageNotifyType; }
  bool success = false;
  std::string chatId;
  std::string msgId;
  bool isOutgoing = false; // true if local user issued the deletion
};

class SendTypingNotify : public ServiceMessage
{
public:
  explicit SendTypingNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return SendTypingNotifyType; }
  bool success = false;
  std::string chatId;
  bool isTyping;
};

class SetStatusNotify : public ServiceMessage
{
public:
  explicit SetStatusNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return SetStatusNotifyType; }
  bool success = false;
  bool isOnline;
};

class CreateChatNotify : public ServiceMessage
{
public:
  explicit CreateChatNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return CreateChatNotifyType; }
  bool success = false;
  ChatInfo chatInfo;
};

class ReceiveTypingNotify : public ServiceMessage
{
public:
  explicit ReceiveTypingNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return ReceiveTypingNotifyType; }
  std::string chatId;
  std::string userId;
  bool isTyping = false;
};

enum TimeSeen
{
  TimeSeenNone = -1, // away, offline, seen recently
  TimeSeenReserved = 0, // not used
  TimeSeenLastMonth = 1, // seen last month
  TimeSeenLastWeek = 2, // seen last week
};

class ReceiveStatusNotify : public ServiceMessage
{
public:
  explicit ReceiveStatusNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return ReceiveStatusNotifyType; }
  std::string userId;
  bool isOnline = false;
  int64_t timeSeen = -1;
};

class NewMessageStatusNotify : public ServiceMessage
{
public:
  explicit NewMessageStatusNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return NewMessageStatusNotifyType; }
  std::string chatId;
  std::string msgId;
  bool isRead = false;
};

class NewMessageIsPinnedNotify : public ServiceMessage
{
public:
  explicit NewMessageIsPinnedNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return NewMessageIsPinnedNotifyType; }
  std::string chatId;
  std::string msgId;
  bool isPinned = false;
  int64_t pinnedUntil = 0; // braids extension: end of the pin (unix ms), 0 if it has none
};

// braids extension: a PinMessageRequest failed; error is a message for the user
class PinMessageFailedNotify : public ServiceMessage
{
public:
  explicit PinMessageFailedNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return PinMessageFailedNotifyType; }
  std::string chatId;
  std::string msgId;
  std::string error;
};

class NewMessageFileNotify : public ServiceMessage
{
public:
  explicit NewMessageFileNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return NewMessageFileNotifyType; }
  std::string chatId;
  std::string msgId;
  std::string fileInfo;
  DownloadFileAction downloadFileAction;
};

class DeleteChatNotify : public ServiceMessage
{
public:
  explicit DeleteChatNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return DeleteChatNotifyType; }
  bool success = false;
  std::string chatId;
};

class MoveChatNotify : public ServiceMessage
{
public:
  explicit MoveChatNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return MoveChatNotifyType; }
  std::string chatId;
  std::string newChatId;
};

// Avatar of a user or chat: a local image file, empty if there is none. Sent
// for GetAvatarRequest and when the protocol learns of a change.
class NewAvatarNotify : public ServiceMessage
{
public:
  explicit NewAvatarNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return NewAvatarNotifyType; }
  std::string id;
  std::string filePath;
  bool full = false; // answers a GetAvatarRequest with full
};

class JoinChatNotify : public ServiceMessage
{
public:
  explicit JoinChatNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return JoinChatNotifyType; }
  std::string link;
  bool success = false;
  std::string chatId; // the joined chat, empty: asked to join, an admin has to approve
  std::string error; // why not, for the user
};

class CreateGroupNotify : public ServiceMessage
{
public:
  explicit CreateGroupNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return CreateGroupNotifyType; }
  std::string name;
  bool success = false;
  std::string chatId; // the new group
  std::string error; // why not, for the user
};

// braids extension: a poll changed. With poll set, it replaces the message's
// poll (counted by the server); else a vote: voterId chose optionIds (empty:
// retracted), applied to the poll's "votes". closed: the poll was ended.
class NewPollNotify : public ServiceMessage
{
public:
  explicit NewPollNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return NewPollNotifyType; }
  std::string chatId;
  std::string msgId;
  std::string poll;
  std::string voterId;
  std::vector<std::string> optionIds;
  bool closed = false;
  std::string addOption; // JSON {"id", "text"}: an option added to the poll
};

// braids extension: the answer to EditMembersRequest
class EditMembersNotify : public ServiceMessage
{
public:
  explicit EditMembersNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return EditMembersNotifyType; }
  std::string chatId;
  std::vector<std::string> userIds;
  bool remove = false;
  bool success = false;
  std::string error; // why not, for the user
};

// braids extension (FeatureDeviceSecurity): the device's status (isStatus),
// or the progress of a verification: state "requested" (by another device:
// accept or cancel), "waiting" (for the other device), "emojis" (compare:
// confirm or mismatch), "done", "cancelled" (reason for the user).
class DeviceSecurityNotify : public ServiceMessage
{
public:
  explicit DeviceSecurityNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return DeviceSecurityNotifyType; }
  bool isStatus = false;
  bool verified = false; // this device is verified (cross-signed)
  bool askRecovery = true; // the recovery key prompt at start is on
  std::string txnId;
  std::string state;
  std::string otherDevice; // name of the other device, if known
  std::string emojis; // JSON [[emoji, name], ...] for state "emojis"
  std::string reason;
};

// The answer to SetDescriptionRequest, braids extension. On success braidsd
// takes description as the group's new description.
class SetDescriptionNotify : public ServiceMessage
{
public:
  explicit SetDescriptionNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return SetDescriptionNotifyType; }
  std::string chatId;
  std::string description;
  bool success = false;
  std::string error; // why not, for the user
};

// Group description or user bio, empty if there is none. Sent for
// GetDescriptionRequest and when the protocol learns of a change.
class NewDescriptionNotify : public ServiceMessage
{
public:
  explicit NewDescriptionNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return NewDescriptionNotifyType; }
  std::string id;
  std::string description;
};

class UpdateMuteNotify : public ServiceMessage
{
public:
  explicit UpdateMuteNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return UpdateMuteNotifyType; }
  bool success = false;
  std::string chatId;
  bool isMuted = false;
};

// braids extension: the messenger's "marked as unread" of a chat, set or
// cleared here or on another device
class UpdateMarkedUnreadNotify : public ServiceMessage
{
public:
  explicit UpdateMarkedUnreadNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return UpdateMarkedUnreadNotifyType; }
  std::string chatId;
  bool isMarkedUnread = false;
};

class ProtocolUiControlNotify : public ServiceMessage
{
public:
  explicit ProtocolUiControlNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return ProtocolUiControlNotifyType; }
  bool isTakeControl = false;
};

class RequestAppExitNotify : public ServiceMessage
{
public:
  explicit RequestAppExitNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return RequestAppExitNotifyType; }
};

class NewMessageReactionsNotify : public ServiceMessage
{
public:
  explicit NewMessageReactionsNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return NewMessageReactionsNotifyType; }
  std::string chatId;
  std::string msgId;
  Reactions reactions;
};

class AvailableReactionsNotify : public ServiceMessage
{
public:
  explicit AvailableReactionsNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return AvailableReactionsNotifyType; }
  std::string chatId;
  std::string msgId;
  std::set<std::string> emojis;
};

class FindMessageNotify : public ServiceMessage
{
public:
  explicit FindMessageNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return FindMessageNotifyType; }
  bool success = false;
  std::string chatId;
  std::string msgId;
};

class UpdatePinNotify : public ServiceMessage
{
public:
  explicit UpdatePinNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return UpdatePinNotifyType; }
  bool success = false;
  std::string chatId;
  bool isPinned = false;
  int64_t timePinned = -1;
};

class NewGroupMembersNotify : public ServiceMessage
{
public:
  explicit NewGroupMembersNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return NewGroupMembersNotifyType; }
  std::string chatId;
  std::vector<ContactInfo> contactInfos;
  // braids extension (FeatureEditMembers): whether self may add members, and
  // the members self may remove
  bool canAdd = false;
  std::vector<std::string> canRemove;
};

class UpdateArchivedNotify : public ServiceMessage
{
public:
  explicit UpdateArchivedNotify(const std::string& p_ProfileId)
    : ServiceMessage(p_ProfileId) { }
  virtual MessageType GetMessageType() const { return UpdateArchivedNotifyType; }
  bool success = false;
  std::string chatId;
  bool isArchived = false;
};
