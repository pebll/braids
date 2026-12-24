// tgchat.cpp
//
// Copyright (c) 2020-2026 Kristofer Berggren
// All rights reserved.
//
// nchat is distributed under the MIT license, see LICENSE for details.

#include "tgchat.h"

#include <cstdint>
#include <chrono>
#include <cstring>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <limits>
#include <map>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <td/telegram/Client.h>
#include <td/telegram/Log.h>
#include <td/telegram/td_api.h>
#include <td/telegram/td_api.hpp>

#include <sys/stat.h>

#include <td/telegram/Client.h>

#include "appconfig.h"
#include "authutil.h"
#include "apputil.h"
#include "setuputil.h"
#include "cacheutil.h"
#include "config.h"
#include "fileutil.h"
#include "log.h"
#include "messagecache.h"
#include "nlohmann/json.hpp"
#include "protocolutil.h"
#include "qrutil.h"
#include "status.h"
#include "strutil.h"
#include "timeutil.h"

// TDLib's history view (consulted on startup) has the message erased, so the
// modified copy becomes an orphan that's either invisible after restart or
// resurfaces inconsistently during scrollback. Only MessageDeleteErase is
// supported for Telegram for now.
// #define CUSTOM_MESSAGE_DELETE_SUPPORT

// For development testing of sponsored messages only
// #define SIMULATED_SPONSORED_MESSAGES

static const int s_TdlibDate = 20261009;

// braids: length of an Ogg/Opus voice message in seconds: the last page's
// granule position (48 kHz samples) minus the OpusHead pre-skip; 0 if unknown
static int32_t OggOpusDurationSec(const std::string& p_Path)
{
  std::ifstream file(p_Path, std::ios::binary);
  const std::string data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  if ((data.size() < 64) || (data.compare(0, 4, "OggS") != 0)) return 0;

  auto le = [&data](size_t p_Pos, int p_Bytes)
  {
    uint64_t value = 0;
    for (int i = p_Bytes - 1; i >= 0; --i)
    {
      value = (value << 8) | static_cast<uint8_t>(data[p_Pos + i]);
    }
    return value;
  };

  uint64_t preSkip = 0;
  const size_t head = data.find("OpusHead");
  if ((head != std::string::npos) && (head + 12 <= data.size()))
  {
    preSkip = le(head + 10, 2);
  }

  const size_t last = data.rfind("OggS");
  if ((last == std::string::npos) || (last + 14 > data.size())) return 0;

  const uint64_t granule = le(last + 6, 8);
  if (granule <= preSkip) return 0;

  return static_cast<int32_t>((granule - preSkip + 24000) / 48000);
}

namespace detail
{
  template<class... Fs>
  struct overload;

  template<class F>
  struct overload<F>: public F
  {
    explicit overload(F f)
      : F(f)
    {
    }
  };

  template<class F, class... Fs>
  struct overload<F, Fs...>: public overload<F>
    , overload<Fs...>
  {
    overload(F f, Fs... fs)
      : overload<F>(f), overload<Fs...>(fs...)
    {
    }

    using overload<F>::operator();
    using overload<Fs...>::operator();
  };
}

template<class... F>
auto overloaded(F... f)
{
  return detail::overload<F...>(f...);
}


class TgChat::Impl
{
public:
  Impl()
  {
    m_ProfileId = TgChat::GetName();
  }

  virtual ~Impl()
  {
  }

  std::string GetProfileId() const;
  std::string GetProfileDisplayName() const;
  bool HasFeature(ProtocolFeature p_ProtocolFeature) const;
  std::string GetSelfId() const;

  void SetAuthHandler(std::shared_ptr<AuthHandler> p_AuthHandler) { m_AuthHandler = p_AuthHandler; }
  bool SetupProfile(const std::string& p_ProfilesDir, std::string& p_ProfileId);
  bool LoadProfile(const std::string& p_ProfilesDir, const std::string& p_ProfileId);
  bool CloseProfile();

  bool Login();
  bool Logout();
  bool Unlink();

  void Process();

  void SendRequest(std::shared_ptr<RequestMessage> p_RequestMessage);
  void SetMessageHandler(const std::function<void(std::shared_ptr<ServiceMessage>)>& p_MessageHandler);

private:
  std::string m_ProfileId;
  std::shared_ptr<AuthHandler> m_AuthHandler;
  std::string m_ProfileDir;
  std::function<void(std::shared_ptr<ServiceMessage>)> m_MessageHandler;

  bool m_Running = false;
  std::thread m_Thread;
  std::deque<std::shared_ptr<RequestMessage>> m_RequestsQueue;
  std::mutex m_ProcessMutex;
  std::condition_variable m_ProcessCondVar;

private:
  enum ChatType
  {
    ChatPrivate = 0,
    ChatBasicGroup,
    ChatSuperGroup,
    ChatSuperGroupChannel,
    ChatSecret,
  };

  enum AuthInputType
  {
    AuthInputNone = 0,
    AuthInputCode,
    AuthInputPassword,
    AuthInputRegistration,
    AuthInputSessionClosed,
  };

  void StartAuthInput(AuthInputType p_Type);
  void StopAuthInput();
  void AuthInputLoop();

  std::thread m_AuthInputThread;
  std::mutex m_AuthInputMutex;
  std::condition_variable m_AuthInputCondVar;
  AuthInputType m_AuthInputType = AuthInputNone;
  std::uint64_t m_AuthInputQueryId = 0;

private:
  void CallMessageHandler(std::shared_ptr<ServiceMessage> p_ServiceMessage);
  void PerformRequest(std::shared_ptr<RequestMessage> p_RequestMessage);

  using Object = td::td_api::object_ptr<td::td_api::Object>;
  void Init();
  void InitProxy();
  void InitConfig();
  void Cleanup();
  void CleanupConfig();
  void ProcessService();
  void ProcessResponse(td::ClientManager::Response response);
  void ProcessUpdate(td::td_api::object_ptr<td::td_api::Object> update);
  void ProcessStatusUpdate(int64_t p_UserId,
                           td::td_api::object_ptr<td::td_api::UserStatus> p_Status);
  std::function<void(Object)> CreateAuthQueryHandler();
  void OnAuthStateUpdate();
  void SendQuery(td::td_api::object_ptr<td::td_api::Function> f, std::function<void(Object)> handler);
  void CheckAuthError(Object object);
  void CreateChat(Object p_Object);
  std::string GetRandomString(size_t p_Len);
  std::uint64_t GetNextQueryId();
  std::int64_t GetSenderId(td::td_api::object_ptr<td::td_api::MessageSender>&& p_TdMessageSender);
  void ProcessMentionEntities(td::td_api::object_ptr<td::td_api::formattedText>& p_FormattedText);
  struct MentionInfo
  {
    size_t bytePos;          // byte offset of displayName in processed text
    std::string displayName; // name shown in text (first word only for Telegram)
    std::string userId;
  };
  std::string PreprocessMentionText(const std::string& p_Text,
                                    const std::map<std::string, std::string>& p_Mentions,
                                    std::vector<MentionInfo>& p_MentionInfos);
  void AddMentionEntities(td::td_api::object_ptr<td::td_api::formattedText>& p_FormattedText,
                          const std::vector<MentionInfo>& p_MentionInfos);
  std::string GetText(td::td_api::object_ptr<td::td_api::formattedText>&& p_FormattedText);
  std::string TdPollToJson(td::td_api::poll& p_Poll);
  void TdMessageContentConvert(td::td_api::MessageContent& p_TdMessageContent, int64_t p_SenderId,
                               std::string& p_Text, std::string& p_FileInfo);
  void TdMessageConvert(td::td_api::message& p_TdMessage, ChatMessage& p_ChatMessage);
  void GetAvatar(const std::string& p_AvatarId, bool p_Full = false);
  void DownloadAvatar(const std::string& p_AvatarId, td::td_api::object_ptr<td::td_api::file>& p_File, bool p_Full);
  void NotifyAvatar(const std::string& p_AvatarId, const std::string& p_FilePath, bool p_Full);
  void GetDescription(const std::string& p_DescId);
  void JoinChat(const std::string& p_Link);
  void CreateGroup(const std::string& p_Name, const std::vector<std::string>& p_UserIds);
  void GetGroupMembers(const std::string& p_ChatId);
  void EditMembers(const std::string& p_ChatId, const std::vector<std::string>& p_UserIds, bool p_Remove);
  void NotifyJoinChat(const std::string& p_Link, bool p_Success, int64_t p_ChatId, const std::string& p_Error);
  void GetUserDescription(const std::string& p_DescId, int64_t p_UserId);
  void NotifyDescription(const std::string& p_DescId, const std::string& p_Description);
  void DownloadFile(std::string p_ChatId, std::string p_MsgId, std::string p_FileId, std::string p_DownloadId,
                    DownloadFileAction p_DownloadFileAction);
  void RequestSponsoredMessagesIfNeeded();
  void GetSponsoredMessages(const std::string& p_ChatId);
  void ViewSponsoredMessage(const std::string& p_ChatId, const std::string& p_MsgId);
  bool IsSponsoredMessageId(const std::string& p_MsgId);
  bool IsGroup(int64_t p_UserId);
  bool IsSelf(int64_t p_UserId);
  std::string GetContactName(int64_t p_UserId);
  void GetChatHistory(int64_t p_ChatId, int64_t p_FromMsgId, int32_t p_Offset, int32_t p_Limit, bool p_Sequence);
  td::td_api::object_ptr<td::td_api::formattedText> GetFormattedText(const std::string& p_Text);
  td::td_api::object_ptr<td::td_api::inputMessageText> GetMessageText(const std::string& p_Text);
  std::string ConvertMarkdownV2ToV1(const std::string& p_Str);
  void SetProtocolUiControl(bool p_IsTakeControl);
  void ShowReauthRequired(const std::string& p_PhoneNumber);
  std::string GetProfilePhoneNumber();
  void GetMsgReactions(td::td_api::object_ptr<td::td_api::messageInteractionInfo>& p_InteractionInfo,
                       Reactions& p_Reactions);
  void GetReactionsEmojis(td::td_api::object_ptr<td::td_api::availableReactions>& p_AvailableReactions,
                          std::set<std::string>& p_Emojis);
  int64_t GetDummyUserId(const std::string& p_Name);
  void UpdateLastReadOutboxMessage(int64_t p_ChatId, int64_t p_LastReadMsgId);
  void UpdateLastReadInboxMessage(int64_t p_ChatId, int64_t p_LastReadMsgId);

private:
  std::thread m_ServiceThread;
  std::string m_SetupPhoneNumber;
  Config m_Config;
  std::unique_ptr<td::ClientManager> m_ClientManager;
  std::int32_t m_ClientId = 0;
  std::map<std::uint64_t, std::function<void(Object)>> m_Handlers;
  std::mutex m_HandlersMutex;
  td::td_api::object_ptr<td::td_api::AuthorizationState> m_AuthorizationState;
  bool m_IsSetup = false;
  bool m_IsReinit = false;
  bool m_Authorized = false;
  bool m_WasAuthorized = false;
  std::int64_t m_SelfUserId = 0;
  std::uint64_t m_AuthQueryId = 0;
  std::uint64_t m_CurrentQueryId = 0;
  std::mutex m_CurrentQueryIdMutex;
  std::map<int64_t, int64_t> m_LastReadInboxMessage;
  std::map<int64_t, int64_t> m_LastReadOutboxMessage;
  std::map<int64_t, std::set<int64_t>> m_UnreadInboxMessages;
  std::map<int64_t, std::set<int64_t>> m_UnreadOutboxMessages;
  std::map<int64_t, ContactInfo> m_ContactInfos;
  std::map<int64_t, ChatType> m_ChatTypes;
  int64_t m_CurrentChat = 0;
  const char m_SponsoredMessageMsgIdPrefix = '+';
  std::map<std::string, std::set<std::string>> m_SponsoredMessageIds;
  int m_ProfileDirVersion = 0;
  bool m_WasOnline = false;
  std::mutex m_Mutex;
  size_t m_GetUserDetailsCurrent = 0;
  size_t m_GetUserDetailsTotal = 0;
  static const int s_CacheDirVersion = 2;
};

// Public interface
extern "C" TgChat* CreateTgChat()
{
  return new TgChat();
}

TgChat::TgChat()
  : m_Impl(std::make_unique<Impl>())
{
}

TgChat::~TgChat()
{
}

std::string TgChat::GetProfileId() const
{
  return m_Impl->GetProfileId();
}

std::string TgChat::GetProfileDisplayName() const
{
  return m_Impl->GetProfileDisplayName();
}

bool TgChat::HasFeature(ProtocolFeature p_ProtocolFeature) const
{
  return m_Impl->HasFeature(p_ProtocolFeature);
}

bool TgChat::IsGroupChat(const std::string& p_ChatId) const
{
  int64_t chatId = StrUtil::NumFromHex<int64_t>(p_ChatId);
  return (chatId < 0);
}

std::string TgChat::GetSelfId() const
{
  return m_Impl->GetSelfId();
}

bool TgChat::SetupProfile(const std::string& p_ProfilesDir, std::string& p_ProfileId)
{
  m_Impl->SetAuthHandler(m_AuthHandler);
  return m_Impl->SetupProfile(p_ProfilesDir, p_ProfileId);
}

bool TgChat::LoadProfile(const std::string& p_ProfilesDir, const std::string& p_ProfileId)
{
  m_Impl->SetAuthHandler(m_AuthHandler);
  return m_Impl->LoadProfile(p_ProfilesDir, p_ProfileId);
}

bool TgChat::CloseProfile()
{
  return m_Impl->CloseProfile();
}

bool TgChat::Login()
{
  m_Impl->SetAuthHandler(m_AuthHandler);
  return m_Impl->Login();
}

bool TgChat::Logout()
{
  return m_Impl->Logout();
}

bool TgChat::Unlink()
{
  return m_Impl->Unlink();
}

void TgChat::Process()
{
  m_Impl->Process();
}

void TgChat::SendRequest(std::shared_ptr<RequestMessage> p_RequestMessage)
{
  m_Impl->SendRequest(p_RequestMessage);
}

void TgChat::SetMessageHandler(const std::function<void(std::shared_ptr<ServiceMessage>)>& p_MessageHandler)
{
  m_Impl->SetMessageHandler(p_MessageHandler);
}

// Implementation
std::string TgChat::Impl::GetProfileId() const
{
  return m_ProfileId;
}

std::string TgChat::Impl::GetProfileDisplayName() const
{
  std::string profileDisplayName = m_Config.Get("profile_display_name");
  return profileDisplayName;
}

bool TgChat::Impl::HasFeature(ProtocolFeature p_ProtocolFeature) const
{
  static int customFeatures =
    FeatureTypingTimeout |
    FeatureEditMessagesWithinTwoDays |
    FeatureLimitedReactions |
    FeatureMarkReadEveryView |
    FeatureAutoGetContactsOnLogin |
    FeaturePinChat |
    FeatureArchiveChat |
    FeaturePinMessage |
    FeatureAvatars |
    FeatureDescriptions |
    FeatureJoinChat | FeatureCreateGroup | FeaturePolls | FeatureSetDescription |
    FeatureEditMembers | FeatureMuteChat | FeatureMarkUnread;
  return (p_ProtocolFeature & customFeatures);
}

std::string TgChat::Impl::GetSelfId() const
{
  return StrUtil::NumToHex(m_SelfUserId);
}

bool TgChat::Impl::SetupProfile(const std::string& p_ProfilesDir, std::string& p_ProfileId)
{
  if (!AuthUtil::InputPhoneNumber(m_AuthHandler, m_SetupPhoneNumber)) return false;

  m_ProfileId = m_ProfileId + "_" + m_SetupPhoneNumber;
  m_ProfileDir = p_ProfilesDir + "/" + m_ProfileId;

  FileUtil::RmDir(m_ProfileDir);
  FileUtil::MkDir(m_ProfileDir);

  MessageCache::AddProfile(m_ProfileId, true /*p_CheckSequence*/, s_CacheDirVersion, true /*p_IsSetup*/,
                           true /*p_AllowReadOnly*/);

  p_ProfileId = m_ProfileId;
  m_IsSetup = true;
  m_Running = true;

  InitConfig();
  Init();

  ProcessService();
  StopAuthInput();

  Cleanup();
  CleanupConfig();

  bool rv = m_IsSetup && m_Authorized;
  if (rv)
  {
    m_IsSetup = false;
  }
  else
  {
    FileUtil::RmDir(m_ProfileDir);
  }

  return rv;
}

bool TgChat::Impl::LoadProfile(const std::string& p_ProfilesDir, const std::string& p_ProfileId)
{
  LOG_INFO("load telegram profile");

  m_ProfileDir = p_ProfilesDir + "/" + p_ProfileId;
  m_ProfileId = p_ProfileId;
  MessageCache::AddProfile(m_ProfileId, true /*p_CheckSequence*/, s_CacheDirVersion, false /*p_IsSetup*/,
                           true /*p_AllowReadOnly*/);

  m_ProfileDirVersion = FileUtil::GetDirVersion(m_ProfileDir);
  if (s_TdlibDate < m_ProfileDirVersion)
  {
    std::string versionWarning =
      "downgrading braids without clean setup is not supported.\n"
      "consider removing and adding the account again if issues are encountered.";
    LOG_WARNING("tdlib downgrade from %d:\n%s", m_ProfileDirVersion, versionWarning.c_str());
    std::cerr << "warning: " << versionWarning << "\n";
  }
  else if (s_TdlibDate > m_ProfileDirVersion)
  {
    LOG_INFO("tdlib upgrade from %d", m_ProfileDirVersion);
  }

  InitConfig();

  return true;
}

bool TgChat::Impl::CloseProfile()
{
  if ((s_TdlibDate != m_ProfileDirVersion) && m_WasOnline)
  {
    LOG_INFO("update profile to %d", s_TdlibDate);
    FileUtil::SetDirVersion(m_ProfileDir, s_TdlibDate);
  }

  CleanupConfig();

  m_ProfileDir = "";
  m_ProfileId = "";

  return true;
}

bool TgChat::Impl::Login()
{
  if (!m_Running)
  {
    m_Running = true;
    m_Thread = std::thread(&TgChat::Impl::Process, this);

    Init();
    m_ServiceThread = std::thread(&TgChat::Impl::ProcessService, this);
  }

  return true;
}

// Terminates this session at Telegram (it leaves Settings -> Devices); waits
// up to 15 s for the answer.
bool TgChat::Impl::Unlink()
{
  if (!m_Running) return false;

  auto done = std::make_shared<std::promise<bool>>();
  std::future<bool> result = done->get_future();
  SendQuery(td::td_api::make_object<td::td_api::logOut>(), [done](Object object)
  {
    done->set_value(object && (object->get_id() == td::td_api::ok::ID));
  });

  if (result.wait_for(std::chrono::seconds(15)) != std::future_status::ready)
  {
    LOG_WARNING("unlink timeout");
    return false;
  }

  const bool ok = result.get();
  LOG_DEBUG("unlink %s", ok ? "ok" : "failed");
  return ok;
}

bool TgChat::Impl::Logout()
{
  Status::Clear(m_ProfileId, Status::FlagOnline);
  Status::Clear(m_ProfileId, Status::FlagConnecting);

  if (m_Running)
  {
    std::unique_lock<std::mutex> lock(m_ProcessMutex);
    m_Running = false;
    m_ProcessCondVar.notify_one();
  }

  StopAuthInput();

  if (m_Thread.joinable())
  {
    m_Thread.join();
  }

  if (m_ServiceThread.joinable())
  {
    m_ServiceThread.join();
  }

  Cleanup();

  return true;
}

void TgChat::Impl::Process()
{
  while (m_Running)
  {
    std::shared_ptr<RequestMessage> requestMessage;

    {
      std::unique_lock<std::mutex> lock(m_ProcessMutex);
      while (m_RequestsQueue.empty() && m_Running)
      {
        m_ProcessCondVar.wait(lock);
      }

      if (!m_Running)
      {
        break;
      }

      if (!m_MessageHandler)
      {
        LOG_DEBUG("postpone request handling");
        m_ProcessCondVar.wait(lock);
        continue;
      }

      requestMessage = m_RequestsQueue.front();
      m_RequestsQueue.pop_front();
    }

    PerformRequest(requestMessage);
  }
}

void TgChat::Impl::SendRequest(std::shared_ptr<RequestMessage> p_RequestMessage)
{
  std::unique_lock<std::mutex> lock(m_ProcessMutex);
  m_RequestsQueue.push_back(p_RequestMessage);
  m_ProcessCondVar.notify_one();
}

void TgChat::Impl::SetMessageHandler(const std::function<void(std::shared_ptr<ServiceMessage>)>& p_MessageHandler)
{
  m_MessageHandler = p_MessageHandler;
}

void TgChat::Impl::CallMessageHandler(std::shared_ptr<ServiceMessage> p_ServiceMessage)
{
  MessageCache::AddFromServiceMessage(m_ProfileId, p_ServiceMessage);

  if (!m_MessageHandler)
  {
    LOG_DEBUG("message handler not set");
    return;
  }

  m_MessageHandler(p_ServiceMessage);
}

void TgChat::Impl::PerformRequest(std::shared_ptr<RequestMessage> p_RequestMessage)
{
  // *INDENT-OFF*
  switch (p_RequestMessage->GetMessageType())
  {
    case GetContactsRequestType:
      {
        LOG_DEBUG("Get contacts");
        Status::Set(m_ProfileId, Status::FlagFetching);

        SendQuery(td::td_api::make_object<td::td_api::getContacts>(),
                  [this](Object object)
        {
          Status::Clear(m_ProfileId, Status::FlagFetching);

          if (object->get_id() == td::td_api::error::ID) return;

          auto users = td::move_tl_object_as<td::td_api::users>(object);
          if (users->user_ids_.size() == 0) return;

          std::vector<std::string> userIds;
          for (auto userId : users->user_ids_)
          {
            std::string userIdStr = StrUtil::NumToHex(userId);
            userIds.push_back(userIdStr);
          }

          std::shared_ptr<DeferGetUserDetailsRequest> deferGetUserDetailsRequest =
            std::make_shared<DeferGetUserDetailsRequest>();
          deferGetUserDetailsRequest->userIds = userIds;
          SendRequest(deferGetUserDetailsRequest);
        });
      }
      break;

    case GetChatsRequestType:
      {
        LOG_DEBUG("Get chats");
        Status::Set(m_ProfileId, Status::FlagFetching);
        std::shared_ptr<GetChatsRequest> getChatsRequest =
          std::static_pointer_cast<GetChatsRequest>(p_RequestMessage);
        int32_t limit = std::numeric_limits<int32_t>::max(); // no limit

        SendQuery(td::td_api::make_object<td::td_api::getChats>(nullptr, limit),
                  [this, getChatsRequest](Object object)
        {
          Status::Clear(m_ProfileId, Status::FlagFetching);

          if (object->get_id() == td::td_api::error::ID) return;

          auto chats = td::move_tl_object_as<td::td_api::chats>(object);
          if (chats->chat_ids_.size() == 0) return;

          const bool noFilter = getChatsRequest->chatIds.empty();
          std::vector<std::string> chatIds;
          std::vector<ChatInfo> chatInfos;
          for (auto chatId : chats->chat_ids_)
          {
            std::string chatIdStr = StrUtil::NumToHex(chatId);
            if (noFilter || getChatsRequest->chatIds.count(chatIdStr))
            {
              chatIds.push_back(chatIdStr);
            }
          }

          std::shared_ptr<DeferGetChatDetailsRequest> deferGetChatDetailsRequest =
            std::make_shared<DeferGetChatDetailsRequest>();
          deferGetChatDetailsRequest->chatIds = chatIds;
          SendRequest(deferGetChatDetailsRequest);
        });
      }
      break;

    case GetStatusRequestType:
      {
        LOG_DEBUG("Get status");

        std::shared_ptr<GetStatusRequest> getStatusRequest =
          std::static_pointer_cast<GetStatusRequest>(p_RequestMessage);

        std::int64_t userId = StrUtil::NumFromHex<int64_t>(getStatusRequest->userId);

        if (IsGroup(userId) || IsSelf(userId)) return;

        Status::Set(m_ProfileId, Status::FlagFetching);

        auto get_user = td::td_api::make_object<td::td_api::getUser>();
        get_user->user_id_ = userId;
        SendQuery(std::move(get_user),
                  [this](Object object)
        {
          Status::Clear(m_ProfileId, Status::FlagFetching);

          if (object->get_id() == td::td_api::error::ID) return;

          auto tuser = td::move_tl_object_as<td::td_api::user>(object);

          if (!tuser) return;

          ProcessStatusUpdate(tuser->id_, std::move(tuser->status_));
        });
      }
      break;

    case DeferGetChatDetailsRequestType:
      {
        LOG_DEBUG("Get chat details");

        std::shared_ptr<DeferGetChatDetailsRequest> deferGetChatDetailsRequest =
          std::static_pointer_cast<DeferGetChatDetailsRequest>(p_RequestMessage);

        const bool isGetTypeOnly = deferGetChatDetailsRequest->isGetTypeOnly;
        const std::vector<std::string>& chatIds = deferGetChatDetailsRequest->chatIds;
        for (auto& chatId : chatIds)
        {
          Status::Set(m_ProfileId, Status::FlagFetching);
          std::int64_t chatIdNum = StrUtil::NumFromHex<int64_t>(chatId);

          auto get_chat = td::td_api::make_object<td::td_api::getChat>();
          get_chat->chat_id_ = chatIdNum;
          SendQuery(std::move(get_chat),
                    [this, chatId, isGetTypeOnly](Object object)
          {
            Status::Clear(m_ProfileId, Status::FlagFetching);

            if (object->get_id() == td::td_api::error::ID)
            {
              LOG_WARNING("get chat details failed %s", chatId.c_str());
              return;
            }

            auto tchat = td::move_tl_object_as<td::td_api::chat>(object);

            if (!tchat) return;

            if (tchat->type_->get_id() == td::td_api::chatTypePrivate::ID)
            {
              m_ChatTypes[tchat->id_] = ChatPrivate;
            }
            else if (tchat->type_->get_id() == td::td_api::chatTypeSupergroup::ID)
            {
              auto typeSupergroup =
                td::move_tl_object_as<td::td_api::chatTypeSupergroup>(tchat->type_);
              if (typeSupergroup->is_channel_)
              {
                m_ChatTypes[tchat->id_] = ChatSuperGroupChannel;
              }
              else
              {
                m_ChatTypes[tchat->id_] = ChatSuperGroup;
              }
            }
            else if (tchat->type_->get_id() == td::td_api::chatTypeBasicGroup::ID)
            {
              m_ChatTypes[tchat->id_] = ChatBasicGroup;
            }
            else if (tchat->type_->get_id() == td::td_api::chatTypeSecret::ID)
            {
              m_ChatTypes[tchat->id_] = ChatSecret;
            }
            else
            {
              LOG_WARNING("unknown chat type %d", tchat->type_->get_id());
            }

            if (isGetTypeOnly) return;

            ChatInfo chatInfo;
            chatInfo.id = StrUtil::NumToHex(tchat->id_);
            chatInfo.isUnread = (tchat->unread_count_ > 0);
            chatInfo.isUnreadMention = (tchat->unread_mention_count_ > 0);
            chatInfo.isMuted = (tchat->notification_settings_->mute_for_ > 0);
            int64_t lastMessageTimeSec =
              (tchat->last_message_ != nullptr) ? tchat->last_message_->date_ : 0;
            int64_t lastMessageHash =
              (tchat->last_message_ != nullptr) ? (std::hash<std::string>{ } (StrUtil::NumToHex(tchat->last_message_->id_)) % 256) : 0;

            bool isPinned = false;
            bool isArchived = false;
            int64_t lastMessageTime = (lastMessageTimeSec * 1000) + lastMessageHash;
            for (auto& position : tchat->positions_)
            {
              auto chatList = td::move_tl_object_as<td::td_api::ChatList>(position->list_);
              if (chatList && (chatList->get_id() == td::td_api::chatListMain::ID))
              {
                isPinned = position->is_pinned_;
                if (isPinned)
                {
                  lastMessageTime = position->order_;
                }
              }
              else if (chatList && (chatList->get_id() == td::td_api::chatListArchive::ID))
              {
                isArchived = true;
              }
            }

            chatInfo.isPinned = isPinned;
            chatInfo.isArchived = isArchived;
            chatInfo.lastMessageTime = lastMessageTime;

            std::vector<ChatInfo> chatInfos;
            chatInfos.push_back(chatInfo);

            std::shared_ptr<NewChatsNotify> newChatsNotify =
              std::make_shared<NewChatsNotify>(m_ProfileId);
            newChatsNotify->success = true;
            newChatsNotify->chatInfos = chatInfos;
            CallMessageHandler(newChatsNotify);

            // cleared marks arrive as updates (updateChatIsMarkedAsUnread)
            if (tchat->is_marked_as_unread_)
            {
              std::shared_ptr<UpdateMarkedUnreadNotify> markedUnreadNotify =
                std::make_shared<UpdateMarkedUnreadNotify>(m_ProfileId);
              markedUnreadNotify->chatId = chatInfo.id;
              markedUnreadNotify->isMarkedUnread = true;
              CallMessageHandler(markedUnreadNotify);
            }

            UpdateLastReadOutboxMessage(tchat->id_, tchat->last_read_outbox_message_id_);
            UpdateLastReadInboxMessage(tchat->id_, tchat->last_read_inbox_message_id_);
          });
        }
      }
      break;

    case DeferGetUserDetailsRequestType:
      {
        LOG_DEBUG("Get user details");

        std::shared_ptr<DeferGetUserDetailsRequest> deferGetUserDetailsRequest =
          std::static_pointer_cast<DeferGetUserDetailsRequest>(p_RequestMessage);
        const std::vector<std::string>& userIds = deferGetUserDetailsRequest->userIds;

        {
          std::unique_lock<std::mutex> lock(m_Mutex);
          m_GetUserDetailsCurrent = 0;
          m_GetUserDetailsTotal = userIds.size();
        }

        Status::Set(m_ProfileId, Status::FlagFetching);

        for (auto& userId : userIds)
        {
          std::int64_t userIdNum = StrUtil::NumFromHex<int64_t>(userId);
          auto get_user = td::td_api::make_object<td::td_api::getUser>();
          get_user->user_id_ = userIdNum;
          SendQuery(std::move(get_user),
                    [this](Object object)
          {
            if (object->get_id() != td::td_api::error::ID)
            {
              auto tuser = td::move_tl_object_as<td::td_api::user>(object);
              if (tuser)
              {
                const int64_t contactId = tuser->id_;
                ContactInfo contactInfo;
                contactInfo.id = StrUtil::NumToHex(contactId);
                contactInfo.name =
                  tuser->first_name_ + (tuser->last_name_.empty() ? "" : " " + tuser->last_name_);
                contactInfo.phone = tuser->phone_number_;
                contactInfo.isSelf = IsSelf(contactId);

                std::unique_lock<std::mutex> lock(m_Mutex);
                m_ContactInfos[contactId] = contactInfo;
                lock.unlock();
              }
            }

            std::unique_lock<std::mutex> lock(m_Mutex);
            std::vector<ContactInfo> contactInfos;
            ++m_GetUserDetailsCurrent;
            if (m_GetUserDetailsCurrent == m_GetUserDetailsTotal)
            {
              // Last request, consolidate info
              m_GetUserDetailsCurrent = 0;
              m_GetUserDetailsTotal = 0;

              for (const auto& contactInfo : m_ContactInfos)
              {
                contactInfos.push_back(contactInfo.second);
              }

              Status::Clear(m_ProfileId, Status::FlagFetching);
            }

            lock.unlock();

            if (!contactInfos.empty())
            {
              std::shared_ptr<NewContactsNotify> newContactsNotify =
                std::make_shared<NewContactsNotify>(m_ProfileId);
              newContactsNotify->fullSync = true;
              newContactsNotify->contactInfos = contactInfos;
              CallMessageHandler(newContactsNotify);
            }
          });
        }
      }
      break;

    case GetMessageRequestType:
      {
        LOG_DEBUG("Get message");
        std::shared_ptr<GetMessageRequest> getMessageRequest =
          std::static_pointer_cast<GetMessageRequest>(p_RequestMessage);

        if (getMessageRequest->cached)
        {
          if (MessageCache::FetchOneMessage(m_ProfileId, getMessageRequest->chatId,
                                            getMessageRequest->msgId, false /*p_Sync*/))
          {
            return;
          }
        }

        int64_t chatId = StrUtil::NumFromHex<int64_t>(getMessageRequest->chatId);
        int64_t fromMsgId = StrUtil::NumFromHex<int64_t>(getMessageRequest->msgId);
        int32_t offset = -1; // to get fromMsgId itself
        int32_t limit = 1;
        bool sequence = false; // out-of-sequence single message
        GetChatHistory(chatId, fromMsgId, offset, limit, sequence);
      }
      break;

    case GetMessagesRequestType:
      {
        LOG_DEBUG("Get messages");
        std::shared_ptr<GetMessagesRequest> getMessagesRequest =
          std::static_pointer_cast<GetMessagesRequest>(p_RequestMessage);

        if (!getMessagesRequest->fromMsgId.empty() ||
            (getMessagesRequest->limit == std::numeric_limits<int>::max()))
        {
          if (MessageCache::FetchMessagesFrom(m_ProfileId, getMessagesRequest->chatId,
                                              getMessagesRequest->fromMsgId,
                                              getMessagesRequest->limit, false /* p_Sync */))
          {
            return;
          }
        }

        int64_t chatId = StrUtil::NumFromHex<int64_t>(getMessagesRequest->chatId);
        int64_t fromMsgId = StrUtil::NumFromHex<int64_t>(getMessagesRequest->fromMsgId);
        int32_t offset = 0;
        int32_t limit = getMessagesRequest->limit;
        bool sequence = true; // in-sequence history request
        GetChatHistory(chatId, fromMsgId, offset, limit, sequence);
      }
      break;

    case VotePollRequestType:
      {
        std::shared_ptr<VotePollRequest> votePollRequest = std::static_pointer_cast<VotePollRequest>(p_RequestMessage);
        auto set_poll_answer = td::td_api::make_object<td::td_api::setPollAnswer>();
        set_poll_answer->chat_id_ = StrUtil::NumFromHex<int64_t>(votePollRequest->chatId);
        set_poll_answer->message_id_ = StrUtil::NumFromHex<int64_t>(votePollRequest->msgId);
        for (const auto& optionId : votePollRequest->optionIds)
        {
          set_poll_answer->option_ids_.push_back(static_cast<int32_t>(StrUtil::ToInteger(optionId)));
        }

        // the new counts come with updateMessageContent
        SendQuery(std::move(set_poll_answer), [](Object object)
        {
          if (object->get_id() == td::td_api::error::ID)
          {
            LOG_WARNING("vote failed");
          }
        });
      }
      break;

    case SendMessageRequestType:
      {
        LOG_DEBUG("Send message");
        Status::Set(m_ProfileId, Status::FlagSending);
        std::shared_ptr<SendMessageRequest> sendMessageRequest =
          std::static_pointer_cast<SendMessageRequest>(
          p_RequestMessage);

        auto send_message = td::td_api::make_object<td::td_api::sendMessage>();
        send_message->chat_id_ = StrUtil::NumFromHex<int64_t>(sendMessageRequest->chatId);

        if (!sendMessageRequest->chatMessage.quotedId.empty())
        {
          send_message->reply_to_ =
            td::td_api::make_object<td::td_api::inputMessageReplyToMessage>(StrUtil::NumFromHex<int64_t>(sendMessageRequest->chatMessage.quotedId),
                                                                            nullptr /*quote_*/, 0 /*checklist_task_id_*/, "" /*poll_option_id_*/);
        }

        const auto& mentions = sendMessageRequest->chatMessage.mentions;

        // Preprocess mentions in raw text before markdown parsing
        std::vector<MentionInfo> mentionInfos;
        std::string processedText = sendMessageRequest->chatMessage.text;
        if (!mentions.empty())
        {
          processedText = PreprocessMentionText(processedText, mentions, mentionInfos);
        }

        if (!sendMessageRequest->chatMessage.poll.empty())
        {
          // braids: a poll (anonymous, as Telegram's apps default to)
          const nlohmann::json poll = nlohmann::json::parse(sendMessageRequest->chatMessage.poll, nullptr, false);
          auto message_content = td::td_api::make_object<td::td_api::inputMessagePoll>();
          message_content->question_ = td::td_api::make_object<td::td_api::formattedText>();
          message_content->question_->text_ = poll.is_object() ? poll.value("question", "") : "";
          if (poll.is_object() && poll.contains("options") && poll["options"].is_array())
          {
            for (const auto& option : poll["options"])
            {
              auto input_option = td::td_api::make_object<td::td_api::inputPollOption>();
              input_option->text_ = td::td_api::make_object<td::td_api::formattedText>();
              input_option->text_->text_ = option.value("text", "");
              message_content->options_.push_back(std::move(input_option));
            }
          }

          message_content->is_anonymous_ = true;
          message_content->allows_multiple_answers_ = poll.is_object() && poll.value("multiple", false);
          message_content->allows_revoting_ = true;
          message_content->type_ = td::td_api::make_object<td::td_api::inputPollTypeRegular>();
          send_message->input_message_content_ = std::move(message_content);
        }
        else if (sendMessageRequest->chatMessage.fileInfo.empty())
        {
          auto message_content = GetMessageText(processedText);
          if (!mentionInfos.empty())
          {
            AddMentionEntities(message_content->text_, mentionInfos);
          }
          send_message->input_message_content_ = std::move(message_content);
        }
        else
        {
          td::td_api::object_ptr<td::td_api::formattedText> formatted_text;
          if (!processedText.empty())
          {
            formatted_text = GetFormattedText(processedText);
            if (!mentionInfos.empty())
            {
              AddMentionEntities(formatted_text, mentionInfos);
            }
          }

          static const int attachmentSendType = AppConfig::GetNum("attachment_send_type");
          FileInfo fileInfo =
            ProtocolUtil::FileInfoFromHex(sendMessageRequest->chatMessage.fileInfo);
          std::vector<std::string> mimeParts = StrUtil::Split(fileInfo.fileType, '/');
          std::string mimeType = mimeParts.at(0);
          std::string mimeSubType = (mimeParts.size() > 1) ? mimeParts.at(1) : "";

          bool hasText = !processedText.empty();
          bool hasQuote = !sendMessageRequest->chatMessage.quotedId.empty();
          bool isSendAsSpecial = (attachmentSendType >= AttachmentSendAsSticker) && !hasText && !hasQuote;

          if (sendMessageRequest->isVoice)
          {
            // braids: a recorded voice message (Ogg/Opus)
            auto message_content = td::td_api::make_object<td::td_api::inputMessageVoiceNote>();
            message_content->voice_note_ = td::td_api::make_object<td::td_api::inputVoiceNote>();
            message_content->voice_note_->voice_note_ =
              td::td_api::make_object<td::td_api::inputFileLocal>(fileInfo.filePath);
            message_content->voice_note_->duration_ = OggOpusDurationSec(fileInfo.filePath);
            message_content->caption_ = std::move(formatted_text);
            send_message->input_message_content_ = std::move(message_content);
          }
          else if (isSendAsSpecial && (mimeSubType == "webp"))
          {
            auto message_content = td::td_api::make_object<td::td_api::inputMessageSticker>();
            message_content->sticker_ = td::td_api::make_object<td::td_api::inputSticker>();
            message_content->sticker_->sticker_ =
              td::td_api::make_object<td::td_api::inputFileLocal>(fileInfo.filePath);
            send_message->input_message_content_ = std::move(message_content);
          }
          else if (isSendAsSpecial && (mimeSubType == "mp4" || mimeSubType == "x-m4v" || mimeSubType == "gif"))
          {
            auto message_content = td::td_api::make_object<td::td_api::inputMessageAnimation>();
            message_content->animation_ = td::td_api::make_object<td::td_api::inputAnimation>();
            message_content->animation_->animation_ =
              td::td_api::make_object<td::td_api::inputFileLocal>(fileInfo.filePath);
            send_message->input_message_content_ = std::move(message_content);
          }
          else if (attachmentSendType && (mimeType == "audio"))
          {
            auto message_content = td::td_api::make_object<td::td_api::inputMessageAudio>();
            message_content->audio_ = td::td_api::make_object<td::td_api::inputAudio>();
            message_content->audio_->audio_ =
              td::td_api::make_object<td::td_api::inputFileLocal>(fileInfo.filePath);
            message_content->caption_ = std::move(formatted_text);
            send_message->input_message_content_ = std::move(message_content);
          }
          else if (attachmentSendType && (mimeType == "video"))
          {
            auto message_content = td::td_api::make_object<td::td_api::inputMessageVideo>();
            message_content->video_ = td::td_api::make_object<td::td_api::inputVideo>();
            message_content->video_->video_ =
              td::td_api::make_object<td::td_api::inputFileLocal>(fileInfo.filePath);
            message_content->caption_ = std::move(formatted_text);
            send_message->input_message_content_ = std::move(message_content);
          }
          else if (attachmentSendType && (mimeType == "image"))
          {
            auto message_content = td::td_api::make_object<td::td_api::inputMessagePhoto>();
            message_content->photo_ = td::td_api::make_object<td::td_api::inputPhoto>();
            message_content->photo_->photo_ =
              td::td_api::make_object<td::td_api::inputFileLocal>(fileInfo.filePath);
            message_content->caption_ = std::move(formatted_text);
            send_message->input_message_content_ = std::move(message_content);
          }
          else
          {
            auto message_content = td::td_api::make_object<td::td_api::inputMessageDocument>();
            message_content->document_ = td::td_api::make_object<td::td_api::inputDocument>();
            message_content->document_->document_ =
              td::td_api::make_object<td::td_api::inputFileLocal>(fileInfo.filePath);
            message_content->caption_ = std::move(formatted_text);
            send_message->input_message_content_ = std::move(message_content);
          }
        }

        SendQuery(std::move(send_message),
                  [this, sendMessageRequest](Object object)
        {
          Status::Clear(m_ProfileId, Status::FlagSending);

          if (object->get_id() == td::td_api::error::ID) return;

          std::shared_ptr<SendMessageNotify> sendMessageNotify =
            std::make_shared<SendMessageNotify>(m_ProfileId);
          sendMessageNotify->success = true;

          sendMessageNotify->chatId = sendMessageRequest->chatId;
          sendMessageNotify->chatMessage = sendMessageRequest->chatMessage;
          CallMessageHandler(sendMessageNotify);
        });
      }
      break;

    case EditMessageRequestType:
      {
        LOG_DEBUG("Edit message");
        Status::Set(m_ProfileId, Status::FlagSending);
        std::shared_ptr<EditMessageRequest> editMessageRequest =
          std::static_pointer_cast<EditMessageRequest>(p_RequestMessage);

        const auto& editMentions = editMessageRequest->chatMessage.mentions;

        // Preprocess mentions in raw text before markdown parsing
        std::vector<MentionInfo> editMentionInfos;
        std::string editProcessedText = editMessageRequest->chatMessage.text;
        if (!editMentions.empty())
        {
          editProcessedText = PreprocessMentionText(editProcessedText, editMentions, editMentionInfos);
        }

        if (editMessageRequest->chatMessage.fileInfo.empty())
        {
          auto edit_message = td::td_api::make_object<td::td_api::editMessageText>();
          edit_message->chat_id_ = StrUtil::NumFromHex<int64_t>(editMessageRequest->chatId);
          edit_message->message_id_ = StrUtil::NumFromHex<int64_t>(editMessageRequest->msgId);

          auto message_content = GetMessageText(editProcessedText);
          if (!editMentionInfos.empty())
          {
            AddMentionEntities(message_content->text_, editMentionInfos);
          }
          edit_message->input_message_content_ = std::move(message_content);

          SendQuery(std::move(edit_message),
                    [this](Object object)
          {
            Status::Clear(m_ProfileId, Status::FlagSending);

            if (object->get_id() == td::td_api::error::ID)
            {
              auto error = td::move_tl_object_as<td::td_api::error>(object);
              LOG_WARNING("Edit message text error: %s", error->message_.c_str());
            }
          });
        }
        else
        {
          auto edit_message = td::td_api::make_object<td::td_api::editMessageCaption>();
          edit_message->chat_id_ = StrUtil::NumFromHex<int64_t>(editMessageRequest->chatId);
          edit_message->message_id_ = StrUtil::NumFromHex<int64_t>(editMessageRequest->msgId);

          auto message_content = GetFormattedText(editProcessedText);
          if (!editMentionInfos.empty())
          {
            AddMentionEntities(message_content, editMentionInfos);
          }
          edit_message->caption_ = std::move(message_content);

          SendQuery(std::move(edit_message),
                    [this](Object object)
          {
            Status::Clear(m_ProfileId, Status::FlagSending);

            if (object->get_id() == td::td_api::error::ID)
            {
              auto error = td::move_tl_object_as<td::td_api::error>(object);
              LOG_WARNING("Edit message caption error: %s", error->message_.c_str());
            }
          });
        }
      }
      break;

    case DeferNotifyRequestType:
      {
        std::shared_ptr<DeferNotifyRequest> deferNotifyRequest =
          std::static_pointer_cast<DeferNotifyRequest>(p_RequestMessage);
        CallMessageHandler(deferNotifyRequest->serviceMessage);
      }
      break;

    case MarkMessageReadRequestType:
      {
        LOG_DEBUG("Mark message read");
        std::shared_ptr<MarkMessageReadRequest> markMessageReadRequest =
          std::static_pointer_cast<MarkMessageReadRequest>(p_RequestMessage);
        int64_t chatId = StrUtil::NumFromHex<int64_t>(markMessageReadRequest->chatId);

        if (IsSponsoredMessageId(markMessageReadRequest->msgId))
        {
          ViewSponsoredMessage(markMessageReadRequest->chatId, markMessageReadRequest->msgId);
          return;
        }

        if (!markMessageReadRequest->msgId.empty())
        {
          std::vector<std::int64_t> msgIds =
            { StrUtil::NumFromHex<int64_t>(markMessageReadRequest->msgId) };
          auto view_messages = td::td_api::make_object<td::td_api::viewMessages>();
          view_messages->chat_id_ = chatId;
          view_messages->message_ids_ = msgIds;
          view_messages->force_read_ = true;

          SendQuery(std::move(view_messages),
                    [this, markMessageReadRequest](Object object)
          {
            if (object->get_id() == td::td_api::error::ID) return;

            std::shared_ptr<MarkMessageReadNotify> markMessageReadNotify =
              std::make_shared<MarkMessageReadNotify>(m_ProfileId);
            markMessageReadNotify->success = true;
            markMessageReadNotify->chatId = markMessageReadRequest->chatId;
            markMessageReadNotify->msgId = markMessageReadRequest->msgId;
            CallMessageHandler(markMessageReadNotify);
          });
        }

        if (markMessageReadRequest->readAllReactions)
        {
          auto read_all_chat_reactions = td::td_api::make_object<td::td_api::readAllChatReactions>();
          read_all_chat_reactions->chat_id_ = chatId;

          SendQuery(std::move(read_all_chat_reactions),
                    [](Object object)
          {
            if (object->get_id() == td::td_api::error::ID) return;

            LOG_TRACE("Marked reactions read");
          });
        }
      }
      break;

    case DeleteMessageRequestType:
      {
        LOG_DEBUG("Delete message");
        Status::Set(m_ProfileId, Status::FlagUpdating);
        std::shared_ptr<DeleteMessageRequest> deleteMessageRequest =
          std::static_pointer_cast<DeleteMessageRequest>(
          p_RequestMessage);
        int64_t chatId = StrUtil::NumFromHex<int64_t>(deleteMessageRequest->chatId);
        std::vector<std::int64_t> msgIds =
          { StrUtil::NumFromHex<int64_t>(deleteMessageRequest->msgId) };

        auto delete_messages = td::td_api::make_object<td::td_api::deleteMessages>();
        delete_messages->chat_id_ = chatId;
        delete_messages->message_ids_ = msgIds;
        delete_messages->revoke_ = true; // delete for all (if possible)

        SendQuery(std::move(delete_messages),
                  [this, deleteMessageRequest](Object object)
        {
          Status::Clear(m_ProfileId, Status::FlagUpdating);

          std::shared_ptr<DeleteMessageNotify> deleteMessageNotify =
            std::make_shared<DeleteMessageNotify>(m_ProfileId);
          deleteMessageNotify->success = (object->get_id() != td::td_api::error::ID);
          deleteMessageNotify->chatId = deleteMessageRequest->chatId;
          deleteMessageNotify->msgId = deleteMessageRequest->msgId;
          deleteMessageNotify->isOutgoing = true;
          CallMessageHandler(deleteMessageNotify);
        });
      }
      break;

    case DeleteChatRequestType:
      {
        LOG_DEBUG("Delete chat");
        Status::Set(m_ProfileId, Status::FlagUpdating);
        std::shared_ptr<DeleteChatRequest> deleteChatRequest =
          std::static_pointer_cast<DeleteChatRequest>(
          p_RequestMessage);
        int64_t chatId = StrUtil::NumFromHex<int64_t>(deleteChatRequest->chatId);

        auto delete_chat = td::td_api::make_object<td::td_api::deleteChat>();
        delete_chat->chat_id_ = chatId;

        SendQuery(std::move(delete_chat),
                  [this, deleteChatRequest](Object object)
        {
          Status::Clear(m_ProfileId, Status::FlagUpdating);

          if (object->get_id() == td::td_api::error::ID)
          {
            LOG_TRACE("Ignore chat delete error");
          }

          std::shared_ptr<DeleteChatNotify> deleteChatNotify =
            std::make_shared<DeleteChatNotify>(m_ProfileId);
          deleteChatNotify->success = true; // to allow deleting "ghost" chats only existing locally
          deleteChatNotify->chatId = deleteChatRequest->chatId;
          CallMessageHandler(deleteChatNotify);
        });
      }
      break;

    case ArchiveChatRequestType:
      {
        LOG_DEBUG("Archive chat");
        Status::Set(m_ProfileId, Status::FlagUpdating);
        std::shared_ptr<ArchiveChatRequest> archiveChatRequest =
          std::static_pointer_cast<ArchiveChatRequest>(
          p_RequestMessage);
        int64_t chatId = StrUtil::NumFromHex<int64_t>(archiveChatRequest->chatId);
        bool isArchived = archiveChatRequest->isArchived;

        auto add_chat_to_list = td::td_api::make_object<td::td_api::addChatToList>();
        add_chat_to_list->chat_id_ = chatId;
        if (isArchived)
        {
          add_chat_to_list->chat_list_ = td::td_api::make_object<td::td_api::chatListArchive>();
        }
        else
        {
          add_chat_to_list->chat_list_ = td::td_api::make_object<td::td_api::chatListMain>();
        }

        SendQuery(std::move(add_chat_to_list),
                  [this, archiveChatRequest](Object object)
        {
          Status::Clear(m_ProfileId, Status::FlagUpdating);

          if (object->get_id() == td::td_api::error::ID)
          {
            LOG_WARNING("Archive chat error");
          }
        });
      }
      break;

    case PinChatRequestType:
      {
        LOG_DEBUG("Pin chat");
        Status::Set(m_ProfileId, Status::FlagUpdating);
        std::shared_ptr<PinChatRequest> pinChatRequest =
          std::static_pointer_cast<PinChatRequest>(
          p_RequestMessage);
        int64_t chatId = StrUtil::NumFromHex<int64_t>(pinChatRequest->chatId);
        bool isPinned = pinChatRequest->isPinned;

        auto toggle_pin = td::td_api::make_object<td::td_api::toggleChatIsPinned>();
        toggle_pin->chat_id_ = chatId;
        toggle_pin->is_pinned_ = isPinned;
        toggle_pin->chat_list_ = td::td_api::make_object<td::td_api::chatListMain>();

        SendQuery(std::move(toggle_pin),
                  [this, pinChatRequest](Object object)
        {
          Status::Clear(m_ProfileId, Status::FlagUpdating);

          if (object->get_id() == td::td_api::error::ID)
          {
            LOG_WARNING("Pin chat error");
          }
        });
      }
      break;

    case PinMessageRequestType:
      {
        LOG_DEBUG("Pin message");
        Status::Set(m_ProfileId, Status::FlagUpdating);
        std::shared_ptr<PinMessageRequest> pinMessageRequest =
          std::static_pointer_cast<PinMessageRequest>(p_RequestMessage);
        int64_t chatId = StrUtil::NumFromHex<int64_t>(pinMessageRequest->chatId);
        int64_t msgId = StrUtil::NumFromHex<int64_t>(pinMessageRequest->msgId);

        auto onDone = [this, pinMessageRequest](Object object)
        {
          Status::Clear(m_ProfileId, Status::FlagUpdating);

          if (object->get_id() == td::td_api::error::ID)
          {
            auto error = td::move_tl_object_as<td::td_api::error>(object);
            LOG_WARNING("pin message error %d %s", error->code_, error->message_.c_str());
            std::shared_ptr<PinMessageFailedNotify> pinFailedNotify =
              std::make_shared<PinMessageFailedNotify>(m_ProfileId);
            pinFailedNotify->chatId = pinMessageRequest->chatId;
            pinFailedNotify->msgId = pinMessageRequest->msgId;
            pinFailedNotify->error = "Could not change the pinned messages (" + error->message_ + ").";
            CallMessageHandler(pinFailedNotify);
          }
        };

        if (pinMessageRequest->isPinned)
        {
          auto pin_message = td::td_api::make_object<td::td_api::pinChatMessage>();
          pin_message->chat_id_ = chatId;
          pin_message->message_id_ = msgId;
          pin_message->disable_notification_ = false;
          pin_message->only_for_self_ = false;
          SendQuery(std::move(pin_message), onDone);
        }
        else
        {
          auto unpin_message = td::td_api::make_object<td::td_api::unpinChatMessage>();
          unpin_message->chat_id_ = chatId;
          unpin_message->message_id_ = msgId;
          SendQuery(std::move(unpin_message), onDone);
        }
      }
      break;

    case MuteChatRequestType:
      {
        LOG_DEBUG("Mute chat");
        std::shared_ptr<MuteChatRequest> muteChatRequest = std::static_pointer_cast<MuteChatRequest>(p_RequestMessage);
        const int64_t chatId = StrUtil::NumFromHex<int64_t>(muteChatRequest->chatId);
        auto get_chat = td::td_api::make_object<td::td_api::getChat>();
        get_chat->chat_id_ = chatId;
        SendQuery(std::move(get_chat),
                  [this, chatId, muteChatRequest](Object object)
        {
          if (object->get_id() == td::td_api::error::ID)
          {
            LOG_WARNING("mute chat get chat error");
            return;
          }

          // the settings are set as a whole: the others stay as they are
          auto tchat = td::move_tl_object_as<td::td_api::chat>(object);
          auto set_settings = td::td_api::make_object<td::td_api::setChatNotificationSettings>();
          set_settings->chat_id_ = chatId;
          set_settings->notification_settings_ = std::move(tchat->notification_settings_);
          if (!set_settings->notification_settings_) return;

          set_settings->notification_settings_->use_default_mute_for_ = false;
          // more than a year: forever
          set_settings->notification_settings_->mute_for_ =
            muteChatRequest->isMuted ? std::numeric_limits<std::int32_t>::max() : 0;

          SendQuery(std::move(set_settings),
                    [this, muteChatRequest](Object setObject)
          {
            if (setObject->get_id() == td::td_api::error::ID)
            {
              LOG_WARNING("mute chat error");
              return;
            }

            std::shared_ptr<UpdateMuteNotify> updateMuteNotify = std::make_shared<UpdateMuteNotify>(m_ProfileId);
            updateMuteNotify->success = true;
            updateMuteNotify->chatId = muteChatRequest->chatId;
            updateMuteNotify->isMuted = muteChatRequest->isMuted;
            CallMessageHandler(updateMuteNotify);
          });
        });
      }
      break;

    case MarkUnreadRequestType:
      {
        LOG_DEBUG("Mark unread");
        std::shared_ptr<MarkUnreadRequest> markUnreadRequest =
          std::static_pointer_cast<MarkUnreadRequest>(p_RequestMessage);
        auto toggle_unread = td::td_api::make_object<td::td_api::toggleChatIsMarkedAsUnread>();
        toggle_unread->chat_id_ = StrUtil::NumFromHex<int64_t>(markUnreadRequest->chatId);
        toggle_unread->is_marked_as_unread_ = markUnreadRequest->isUnread;
        SendQuery(std::move(toggle_unread),
                  [](Object object)
        {
          if (object->get_id() == td::td_api::error::ID)
          {
            LOG_WARNING("mark unread error");
          }
        });
      }
      break;

    case SendTypingRequestType:
      {
        LOG_DEBUG("Send typing");
        std::shared_ptr<SendTypingRequest> sendTypingRequest =
          std::static_pointer_cast<SendTypingRequest>(
          p_RequestMessage);
        int64_t chatId = StrUtil::NumFromHex<int64_t>(sendTypingRequest->chatId);
        bool isTyping = sendTypingRequest->isTyping;

        auto send_chat_action = td::td_api::make_object<td::td_api::sendChatAction>();
        send_chat_action->chat_id_ = chatId;
        if (isTyping)
        {
          send_chat_action->action_ = td::td_api::make_object<td::td_api::chatActionTyping>();
        }
        else
        {
          send_chat_action->action_ = td::td_api::make_object<td::td_api::chatActionCancel>();
        }

        SendQuery(std::move(send_chat_action),
                  [this, sendTypingRequest](Object object)
        {
          if (object->get_id() == td::td_api::error::ID) return;

          std::shared_ptr<SendTypingNotify> sendTypingNotify =
            std::make_shared<SendTypingNotify>(m_ProfileId);
          sendTypingNotify->success = true;
          sendTypingNotify->chatId = sendTypingRequest->chatId;
          sendTypingNotify->isTyping = sendTypingRequest->isTyping;
          CallMessageHandler(sendTypingNotify);
        });
      }
      break;

    case SetStatusRequestType:
      {
        LOG_TRACE("Set status");
        std::shared_ptr<SetStatusRequest> setStatusRequest =
          std::static_pointer_cast<SetStatusRequest>(p_RequestMessage);
        bool isOnline = setStatusRequest->isOnline;

        auto option_value = td::td_api::make_object<td::td_api::optionValueBoolean>(isOnline);
        auto set_option =
          td::td_api::make_object<td::td_api::setOption>("online", std::move(option_value));
        SendQuery(std::move(set_option),
                  [this, setStatusRequest, isOnline](Object object)
        {
          if (object->get_id() == td::td_api::error::ID) return;

          std::shared_ptr<SetStatusNotify> setStatusNotify =
            std::make_shared<SetStatusNotify>(m_ProfileId);
          setStatusNotify->success = true;
          setStatusNotify->isOnline = setStatusRequest->isOnline;
          CallMessageHandler(setStatusNotify);

          if (isOnline)
          {
            Status::Clear(m_ProfileId, Status::FlagAway);
          }
          else
          {
            Status::Set(m_ProfileId, Status::FlagAway);
          }
        });
      }
      break;

    case CreateChatRequestType:
      {
        Status::Set(m_ProfileId, Status::FlagUpdating);

        std::shared_ptr<CreateChatRequest> createChatRequest =
          std::static_pointer_cast<CreateChatRequest>(p_RequestMessage);

        ChatType chatType = ChatPrivate;
        int64_t rawUserId = StrUtil::NumFromHex<int64_t>(createChatRequest->userId);
        auto typeIt = m_ChatTypes.find(rawUserId);
        if (typeIt != m_ChatTypes.end())
        {
          chatType = typeIt->second;
        }

        if (chatType == ChatPrivate)
        {
          int64_t userId = StrUtil::NumFromHex<int64_t>(createChatRequest->userId);
          LOG_DEBUG("create chat private %s %lld", createChatRequest->userId.c_str(), userId);
          auto createChat = td::td_api::make_object<td::td_api::createPrivateChat>();
          createChat->user_id_ = userId;
          SendQuery(std::move(createChat), [this](Object obj) { CreateChat(std::move(obj)); });
        }
        else if (chatType == ChatBasicGroup)
        {
          std::string userIdStr = createChatRequest->userId.substr(8); // remove "-100" prefix
          int64_t userId = StrUtil::NumFromHex<int64_t>(userIdStr);
          LOG_DEBUG("create chat basic group %s %lld", createChatRequest->userId.c_str(), userId);
          auto createChat = td::td_api::make_object<td::td_api::createBasicGroupChat>();
          createChat->basic_group_id_ = userId;
          SendQuery(std::move(createChat), [this](Object obj) { CreateChat(std::move(obj)); });
        }
        else if ((chatType == ChatSuperGroup) || (chatType == ChatSuperGroupChannel))
        {
          std::string userIdStr = createChatRequest->userId.substr(8); // remove "-100" prefix
          int64_t userId = StrUtil::NumFromHex<int64_t>(userIdStr);
          LOG_DEBUG("create chat super group %s %lld", createChatRequest->userId.c_str(), userId);
          auto createChat = td::td_api::make_object<td::td_api::createSupergroupChat>();
          createChat->supergroup_id_ = userId;
          SendQuery(std::move(createChat), [this](Object obj) { CreateChat(std::move(obj)); });
        }
      }
      break;

    case DownloadFileRequestType:
      {
        std::shared_ptr<DownloadFileRequest> downloadFileRequest =
          std::static_pointer_cast<DownloadFileRequest>(p_RequestMessage);
        std::string chatId = downloadFileRequest->chatId;
        std::string msgId = downloadFileRequest->msgId;
        std::string fileId = downloadFileRequest->fileId;
        DownloadFileAction downloadFileAction = downloadFileRequest->downloadFileAction;

        auto get_remote_file = td::td_api::make_object<td::td_api::getRemoteFile>();
        get_remote_file->remote_file_id_ = fileId;
        get_remote_file->file_type_ = nullptr;
        SendQuery(std::move(get_remote_file),
                  [this, chatId, msgId, fileId, downloadFileAction](Object object)
        {
          if (object->get_id() == td::td_api::error::ID) return;

          if (object->get_id() == td::td_api::file::ID)
          {
            auto file_ = td::move_tl_object_as<td::td_api::file>(object);
            std::string downloadId = StrUtil::NumToHex(file_->id_);

            std::shared_ptr<DeferDownloadFileRequest> deferDownloadFileRequest =
              std::make_shared<DeferDownloadFileRequest>();
            deferDownloadFileRequest->chatId = chatId;
            deferDownloadFileRequest->msgId = msgId;
            deferDownloadFileRequest->fileId = fileId;
            deferDownloadFileRequest->downloadId = downloadId;
            deferDownloadFileRequest->downloadFileAction = downloadFileAction;
            SendRequest(deferDownloadFileRequest);
          }
        });
      }
      break;

    case DeferDownloadFileRequestType:
      {
        std::shared_ptr<DeferDownloadFileRequest> deferDownloadFileRequest =
          std::static_pointer_cast<DeferDownloadFileRequest>(p_RequestMessage);
        std::string chatId = deferDownloadFileRequest->chatId;
        std::string msgId = deferDownloadFileRequest->msgId;
        std::string fileId = deferDownloadFileRequest->fileId;
        std::string downloadId = deferDownloadFileRequest->downloadId;
        DownloadFileAction downloadFileAction = deferDownloadFileRequest->downloadFileAction;
        DownloadFile(chatId, msgId, fileId, downloadId, downloadFileAction);
      }
      break;

    case SetCurrentChatRequestType:
      {
        std::shared_ptr<SetCurrentChatRequest> setCurrentChatRequest =
          std::static_pointer_cast<SetCurrentChatRequest>(p_RequestMessage);
        int64_t chatId = StrUtil::NumFromHex<int64_t>(setCurrentChatRequest->chatId);
        if (chatId != m_CurrentChat)
        {
          if (m_CurrentChat != 0)
          {
            LOG_DEBUG("close chat %lld", chatId);
            auto close_chat = td::td_api::make_object<td::td_api::closeChat>();
            close_chat->chat_id_ = m_CurrentChat;
            SendQuery(std::move(close_chat), [](Object object)
            {
              if (object->get_id() == td::td_api::error::ID)
              {
                LOG_WARNING("close chat failed");
                return;
              }
            });
          }

          if (chatId != 0)
          {
            LOG_DEBUG("open chat %lld", chatId);
            auto open_chat = td::td_api::make_object<td::td_api::openChat>();
            open_chat->chat_id_ = chatId;
            SendQuery(std::move(open_chat), [](Object object)
            {
              if (object->get_id() == td::td_api::error::ID)
              {
                LOG_WARNING("open chat failed");
                return;
              }
            });
          }

          m_CurrentChat = chatId;
          RequestSponsoredMessagesIfNeeded();
        }
      }
      break;

    case DeferGetSponsoredMessagesRequestType:
      {
        std::shared_ptr<DeferGetSponsoredMessagesRequest> deferGetSponsoredMessagesRequest =
          std::static_pointer_cast<DeferGetSponsoredMessagesRequest>(p_RequestMessage);
        std::string chatId = deferGetSponsoredMessagesRequest->chatId;
        GetSponsoredMessages(chatId);
      }
      break;

    case GetAvailableReactionsRequestType:
      {
        LOG_DEBUG("Get available reactions");
        std::shared_ptr<GetAvailableReactionsRequest> getAvailableReactionsRequest =
          std::static_pointer_cast<GetAvailableReactionsRequest>(p_RequestMessage);

        int64_t chatId = StrUtil::NumFromHex<int64_t>(getAvailableReactionsRequest->chatId);
        int64_t msgId = StrUtil::NumFromHex<int64_t>(getAvailableReactionsRequest->msgId);

        auto get_available_reactions = td::td_api::make_object<td::td_api::getMessageAvailableReactions>(chatId, msgId, 8 /*row_size_ 5-25*/);
        SendQuery(std::move(get_available_reactions),
                  [this, getAvailableReactionsRequest](Object object)
        {
          if (object->get_id() == td::td_api::error::ID) return;

          if (object->get_id() == td::td_api::availableReactions::ID)
          {
            std::set<std::string> emojis;
            auto available_reactions_ = td::move_tl_object_as<td::td_api::availableReactions>(object);
            GetReactionsEmojis(available_reactions_, emojis);

            std::shared_ptr<AvailableReactionsNotify> availableReactionsNotify =
              std::make_shared<AvailableReactionsNotify>(m_ProfileId);
            availableReactionsNotify->chatId = getAvailableReactionsRequest->chatId;
            availableReactionsNotify->msgId = getAvailableReactionsRequest->msgId;
            availableReactionsNotify->emojis = emojis;
            CallMessageHandler(availableReactionsNotify);
          }
        });
      }
      break;

    case SendReactionRequestType:
      {
        LOG_DEBUG("Send reaction");
        std::shared_ptr<SendReactionRequest> sendReactionRequest =
          std::static_pointer_cast<SendReactionRequest>(p_RequestMessage);

        int64_t chatId = StrUtil::NumFromHex<int64_t>(sendReactionRequest->chatId);
        int64_t msgId = StrUtil::NumFromHex<int64_t>(sendReactionRequest->msgId);
        std::string emoji = sendReactionRequest->emoji;
        std::string prevEmoji = sendReactionRequest->prevEmoji;

        if (!emoji.empty())
        {
          auto reactionTypeEmoji = td::td_api::make_object<td::td_api::reactionTypeEmoji>(emoji);
          bool is_big = false;
          bool update_recent_reactions = true;
          auto add_message_reaction = td::td_api::make_object<td::td_api::addMessageReaction>(chatId, msgId, std::move(reactionTypeEmoji),
                                                                                              is_big, update_recent_reactions);
          SendQuery(std::move(add_message_reaction),
                    [this, sendReactionRequest, emoji](Object object)
          {
            if (object->get_id() == td::td_api::error::ID)
            {
              LOG_WARNING("add message reaction error");
              return;
            }

            Reactions reactions;
            reactions.needConsolidationWithCache = true;
            reactions.replaceCount = false;
            reactions.senderEmojis[s_ReactionsSelfId] = emoji;

            std::shared_ptr<NewMessageReactionsNotify> newMessageReactionsNotify =
              std::make_shared<NewMessageReactionsNotify>(m_ProfileId);
            newMessageReactionsNotify->chatId = sendReactionRequest->chatId;
            newMessageReactionsNotify->msgId = sendReactionRequest->msgId;
            newMessageReactionsNotify->reactions = reactions;
            CallMessageHandler(newMessageReactionsNotify);

            LOG_TRACE("added reaction");
          });
        }
        else
        {
          auto reactionTypeEmoji = td::td_api::make_object<td::td_api::reactionTypeEmoji>(prevEmoji);
          auto remove_message_reaction = td::td_api::make_object<td::td_api::removeMessageReaction>(chatId, msgId, std::move(reactionTypeEmoji));
          SendQuery(std::move(remove_message_reaction),
                    [this, sendReactionRequest, emoji](Object object)
          {
            if (object->get_id() == td::td_api::error::ID)
            {
              LOG_WARNING("remove message reaction error");
              return;
            }

            Reactions reactions;
            reactions.needConsolidationWithCache = true;
            reactions.replaceCount = false;
            reactions.senderEmojis[s_ReactionsSelfId] = emoji;

            std::shared_ptr<NewMessageReactionsNotify> newMessageReactionsNotify =
              std::make_shared<NewMessageReactionsNotify>(m_ProfileId);
            newMessageReactionsNotify->chatId = sendReactionRequest->chatId;
            newMessageReactionsNotify->msgId = sendReactionRequest->msgId;
            newMessageReactionsNotify->reactions = reactions;
            CallMessageHandler(newMessageReactionsNotify);

            LOG_TRACE("removed reaction");
          });
        }
      }
      break;

    case GetUnreadReactionsRequestType:
      {
        LOG_DEBUG("Get unread reactions");
        std::shared_ptr<GetUnreadReactionsRequest> getUnreadReactionsRequest =
          std::static_pointer_cast<GetUnreadReactionsRequest>(p_RequestMessage);

        int64_t chatId = StrUtil::NumFromHex<int64_t>(getUnreadReactionsRequest->chatId);

        auto search_chat_messages = td::td_api::make_object<td::td_api::searchChatMessages>();
        search_chat_messages->chat_id_ = chatId;
        search_chat_messages->limit_ = 100;
        search_chat_messages->filter_ = td::td_api::make_object<td::td_api::searchMessagesFilterUnreadReaction>();

        SendQuery(std::move(search_chat_messages),
                  [this, chatId](Object object)
        {
          if (object->get_id() == td::td_api::error::ID) return;

          if (object->get_id() == td::td_api::foundChatMessages::ID)
          {
            auto found_chat_messages = td::move_tl_object_as<td::td_api::foundChatMessages>(object);
            auto& messages = found_chat_messages->messages_;

            std::vector<ChatMessage> chatMessages;
            for (auto it = messages.begin(); it != messages.end(); ++it)
            {
              auto message = td::move_tl_object_as<td::td_api::message>(*it);
              ChatMessage chatMessage;
              TdMessageConvert(*message, chatMessage);
              chatMessages.push_back(chatMessage);
            }

            std::shared_ptr<NewMessagesNotify> newMessagesNotify =
              std::make_shared<NewMessagesNotify>(m_ProfileId);
            newMessagesNotify->success = true;
            newMessagesNotify->chatId = StrUtil::NumToHex(chatId);
            newMessagesNotify->chatMessages = chatMessages;
            newMessagesNotify->fromMsgId = "";
            newMessagesNotify->sequence = false;
            CallMessageHandler(newMessagesNotify);
          }
        });
      }
      break;

    case FindMessageRequestType:
      {
        LOG_DEBUG("Find message");
        std::shared_ptr<FindMessageRequest> findMessageRequest =
          std::static_pointer_cast<FindMessageRequest>(p_RequestMessage);

        MessageCache::FindMessage(m_ProfileId,
                                  findMessageRequest->chatId,
                                  findMessageRequest->fromMsgId,
                                  findMessageRequest->lastMsgId,
                                  findMessageRequest->findText,
                                  findMessageRequest->findMsgId,
                                  findMessageRequest->findPinned);
      }
      break;

    case GetAvatarRequestType:
      {
        std::shared_ptr<GetAvatarRequest> getAvatarRequest = std::static_pointer_cast<GetAvatarRequest>(p_RequestMessage);
        GetAvatar(getAvatarRequest->id, getAvatarRequest->full);
      }
      break;

    case GetDescriptionRequestType:
      {
        std::shared_ptr<GetDescriptionRequest> getDescriptionRequest =
          std::static_pointer_cast<GetDescriptionRequest>(p_RequestMessage);
        GetDescription(getDescriptionRequest->id);
      }
      break;

    case CreateGroupRequestType:
      {
        std::shared_ptr<CreateGroupRequest> createGroupRequest =
          std::static_pointer_cast<CreateGroupRequest>(p_RequestMessage);
        CreateGroup(createGroupRequest->name, createGroupRequest->userIds);
      }
      break;

    case ReconnectRequestType:
      {
        // "forces all network connections to reopen" (tdlib docs)
        LOG_DEBUG("reconnect");
        SendQuery(td::td_api::make_object<td::td_api::setNetworkType>(
                    td::td_api::make_object<td::td_api::networkTypeOther>()), [](Object) { });
      }
      break;

    case JoinChatRequestType:
      {
        std::shared_ptr<JoinChatRequest> joinChatRequest = std::static_pointer_cast<JoinChatRequest>(p_RequestMessage);
        JoinChat(joinChatRequest->link);
      }
      break;

    case SetDescriptionRequestType:
      {
        std::shared_ptr<SetDescriptionRequest> setDescriptionRequest =
          std::static_pointer_cast<SetDescriptionRequest>(p_RequestMessage);
        const std::string chatIdStr = setDescriptionRequest->chatId;
        const std::string description = setDescriptionRequest->description;
        int64_t chatId = StrUtil::NumFromHex<int64_t>(chatIdStr);
        auto setDescription = td::td_api::make_object<td::td_api::setChatDescription>(chatId, description);
        SendQuery(std::move(setDescription), [this, chatIdStr, description](Object object)
        {
          std::shared_ptr<SetDescriptionNotify> notify = std::make_shared<SetDescriptionNotify>(m_ProfileId);
          notify->chatId = chatIdStr;
          notify->description = description;
          notify->success = (object->get_id() == td::td_api::ok::ID);
          if (!notify->success)
          {
            std::string message = (object->get_id() == td::td_api::error::ID)
              ? td::move_tl_object_as<td::td_api::error>(object)->message_ : "";
            notify->error = ((message.find("ADMIN") != std::string::npos) || (message.find("rights") != std::string::npos))
              ? "Only group admins can change the description."
              : ("Could not change the description" + (message.empty() ? "." : (": " + message)));
          }

          CallMessageHandler(notify);
        });
      }
      break;

    case GetGroupMembersRequestType:
      {
        std::shared_ptr<GetGroupMembersRequest> getGroupMembersRequest =
          std::static_pointer_cast<GetGroupMembersRequest>(p_RequestMessage);
        GetGroupMembers(getGroupMembersRequest->chatId);
      }
      break;

    case EditMembersRequestType:
      {
        std::shared_ptr<EditMembersRequest> editMembersRequest =
          std::static_pointer_cast<EditMembersRequest>(p_RequestMessage);
        EditMembers(editMembersRequest->chatId, editMembersRequest->userIds, editMembersRequest->remove);
      }
      break;

    default:
      LOG_DEBUG("unknown request message %d", p_RequestMessage->GetMessageType());
      break;
  }
  // *INDENT-ON*
}

void TgChat::Impl::Init()
{
  {
    static std::mutex ctorMutex;
    std::unique_lock<std::mutex> lock(ctorMutex);

    td::Log::set_verbosity_level(Log::GetDebugEnabled() ? 5 : 1);
    const std::string logPath(m_ProfileDir + std::string("/td.log"));
    td::Log::set_file_path(logPath);
    td::Log::set_max_file_size(1024 * 1024);
    m_ClientManager = std::make_unique<td::ClientManager>();
    m_ClientId = m_ClientManager->create_client_id();
  }

  InitProxy();
}

void TgChat::Impl::InitProxy()
{
  SendQuery(td::td_api::make_object<td::td_api::getProxies>(),
            [this](Object proxiesObject)
  {
    if (!proxiesObject) return;

    if (proxiesObject->get_id() == td::td_api::error::ID) return;

    auto proxies = td::move_tl_object_as<td::td_api::addedProxies>(proxiesObject);
    if (!proxies) return;

    for (const td::td_api::object_ptr<td::td_api::addedProxy>& proxy : proxies->proxies_)
    {
      if (proxy)
      {
        const int32_t proxyId = proxy->id_;
        SendQuery(td::td_api::make_object<td::td_api::removeProxy>(proxyId),
                  [proxyId](Object object)
        {
          if (object->get_id() == td::td_api::error::ID) return;

          LOG_TRACE("removed proxy %d", proxyId);
        });
      }
    }

    const std::string proxyHost = AppConfig::GetStr("proxy_host");
    const int proxyPort = AppConfig::GetNum("proxy_port");
    if (!proxyHost.empty() && (proxyPort != 0))
    {
      const std::string proxyUser = AppConfig::GetStr("proxy_user");
      const std::string proxyPass = AppConfig::GetStr("proxy_pass");
      const bool proxyEnable = true;
      auto proxyType = (!proxyUser.empty()) ? td::make_tl_object<td::td_api::proxyTypeSocks5>(proxyUser, proxyPass)
                                            : td::td_api::make_object<td::td_api::proxyTypeSocks5>();
      SendQuery(td::td_api::make_object<td::td_api::addProxy>(
                  td::td_api::make_object<td::td_api::proxy>(proxyHost, proxyPort, std::move(proxyType)), proxyEnable,
                  std::string()),
                [](Object object)
      {
        if (object->get_id() == td::td_api::error::ID)
        {
          auto error = td::move_tl_object_as<td::td_api::error>(object);
          LOG_WARNING("add proxy error \"%s\"", to_string(error).c_str());
          return;
        }

        LOG_TRACE("added proxy");
      });
    }
  });
}

void TgChat::Impl::InitConfig()
{
  const std::map<std::string, std::string> defaultConfig =
  {
    { "profile_display_name", "" },
    { "local_key", "" },
    { "markdown_enabled", "1" },
    { "markdown_version", "1" },
  };
  const std::string configPath(m_ProfileDir + std::string("/telegram.conf"));
  m_Config = Config(configPath, defaultConfig);
}

void TgChat::Impl::Cleanup()
{
  SendQuery(td::td_api::make_object<td::td_api::close>(), { });
  m_ClientManager.reset();
}

void TgChat::Impl::CleanupConfig()
{
  m_Config.Save();
}

void TgChat::Impl::ProcessService()
{
  while (m_Running)
  {
    if (m_IsSetup && AuthUtil::IsCancelled(m_AuthHandler))
    {
      LOG_INFO("setup cancelled");
      m_IsSetup = false;
      m_Running = false;
      break;
    }

    auto response = m_ClientManager->receive(0.1);
    if (response.object)
    {
      ProcessResponse(std::move(response));
    }
  }
}

void TgChat::Impl::ProcessResponse(td::ClientManager::Response response)
{
  if (!response.object) return;

  if (response.request_id == 0) return ProcessUpdate(std::move(response.object));

  std::unique_lock<std::mutex> lock(m_HandlersMutex);
  auto handler = m_Handlers.extract(response.request_id);
  lock.unlock();
  if (!handler.empty())
  {
    std::function<void(Object)> handlerFunction = std::move(handler.mapped());
    handlerFunction(std::move(response.object));
  }
}

void TgChat::Impl::ProcessUpdate(td::td_api::object_ptr<td::td_api::Object> update)
{
  // *INDENT-OFF*
  td::td_api::downcast_call(*update, overloaded(
  [this](td::td_api::updateAuthorizationState& update_authorization_state)
  {
    LOG_TRACE("auth update");

    m_AuthorizationState = std::move(update_authorization_state.authorization_state_);
    OnAuthStateUpdate();
  },
  [this](td::td_api::updateNewChat& update_new_chat)
  {
    LOG_TRACE("new chat update");

    const int64_t contactId = update_new_chat.chat_->id_;
    ContactInfo contactInfo;
    contactInfo.id = StrUtil::NumToHex(contactId);
    contactInfo.name = update_new_chat.chat_->title_;
    contactInfo.phone = m_ContactInfos[contactId].phone;
    contactInfo.isSelf = IsSelf(contactId);
    m_ContactInfos[contactId] = contactInfo;

    std::shared_ptr<NewContactsNotify> newContactsNotify =
      std::make_shared<NewContactsNotify>(m_ProfileId);
    newContactsNotify->contactInfos = std::vector<ContactInfo>({ contactInfo });
    CallMessageHandler(newContactsNotify);
  },
  [this](td::td_api::updateUserFullInfo& update_user_full_info)
  {
    LOG_TRACE("user full info update");

    // the private chat with a user has the user's id
    if (update_user_full_info.user_full_info_)
    {
      auto& bio = update_user_full_info.user_full_info_->bio_;
      NotifyDescription(StrUtil::NumToHex(update_user_full_info.user_id_), bio ? bio->text_ : "");
    }
  },
  [this](td::td_api::updateBasicGroupFullInfo& update_basic_group_full_info)
  {
    LOG_TRACE("basic group full info update");

    // chat id of a basic group: -id
    if (update_basic_group_full_info.basic_group_full_info_)
    {
      NotifyDescription(StrUtil::NumToHex(-update_basic_group_full_info.basic_group_id_),
                        update_basic_group_full_info.basic_group_full_info_->description_);
    }
  },
  [this](td::td_api::updateSupergroupFullInfo& update_supergroup_full_info)
  {
    LOG_TRACE("supergroup full info update");

    // chat id of a supergroup / channel: -1000000000000 - id
    if (update_supergroup_full_info.supergroup_full_info_)
    {
      NotifyDescription(StrUtil::NumToHex(-1000000000000LL - update_supergroup_full_info.supergroup_id_),
                        update_supergroup_full_info.supergroup_full_info_->description_);
    }
  },
  [this](td::td_api::updateChatPhoto& update_chat_photo)
  {
    LOG_TRACE("chat photo update");

    // fetch the new photo (or report its removal)
    GetAvatar(StrUtil::NumToHex(update_chat_photo.chat_id_));
  },
  [this](td::td_api::updateChatTitle& update_chat_title)
  {
    LOG_TRACE("chat title update");

    const int64_t contactId = update_chat_title.chat_id_;
    ContactInfo contactInfo;
    contactInfo.id = StrUtil::NumToHex(contactId);
    contactInfo.name = update_chat_title.title_;
    contactInfo.phone = m_ContactInfos[contactId].phone;
    contactInfo.isSelf = IsSelf(contactId);
    m_ContactInfos[contactId] = contactInfo;

    std::shared_ptr<NewContactsNotify> newContactsNotify =
      std::make_shared<NewContactsNotify>(m_ProfileId);
    newContactsNotify->contactInfos = std::vector<ContactInfo>({ contactInfo });
    CallMessageHandler(newContactsNotify);
  },
  [this](td::td_api::updateUser& update_user)
  {
    LOG_TRACE("user update");

    td::td_api::object_ptr<td::td_api::user> user = std::move(update_user.user_);

    const int64_t contactId = user->id_;
    ContactInfo contactInfo;
    contactInfo.id = StrUtil::NumToHex(contactId);
    contactInfo.name =
      user->first_name_ + (user->last_name_.empty() ? "" : " " + user->last_name_);;
    contactInfo.phone = user->phone_number_;
    contactInfo.isSelf = IsSelf(contactId);
    m_ContactInfos[contactId] = contactInfo;

    std::shared_ptr<NewContactsNotify> newContactsNotify =
      std::make_shared<NewContactsNotify>(m_ProfileId);
    newContactsNotify->contactInfos = std::vector<ContactInfo>({ contactInfo });
    CallMessageHandler(newContactsNotify);
  },
  [this](td::td_api::updateNewMessage& update_new_message)
  {
    LOG_TRACE("new msg update");

    auto message = td::move_tl_object_as<td::td_api::message>(update_new_message.message_);
    ChatMessage chatMessage;
    TdMessageConvert(*message, chatMessage);

    bool isPending = (message->sending_state_ != nullptr);
    if (!isPending) // ignore pending messages as their ids change once sent
    {
      std::vector<ChatMessage> chatMessages;
      chatMessages.push_back(chatMessage);

      std::shared_ptr<NewMessagesNotify> newMessagesNotify =
        std::make_shared<NewMessagesNotify>(m_ProfileId);
      newMessagesNotify->success = true;
      newMessagesNotify->chatId = StrUtil::NumToHex(message->chat_id_);
      newMessagesNotify->chatMessages = chatMessages;
      newMessagesNotify->cached = false;
      newMessagesNotify->sequence = true;
      CallMessageHandler(newMessagesNotify);
    }
  },
  [this](td::td_api::updateMessageSendSucceeded& update_message_send_succeeded)
  {
    LOG_TRACE("msg send update");

    auto message =
      td::move_tl_object_as<td::td_api::message>(update_message_send_succeeded.message_);
    ChatMessage chatMessage;
    TdMessageConvert(*message, chatMessage);

    std::vector<ChatMessage> chatMessages;
    chatMessages.push_back(chatMessage);

    std::shared_ptr<NewMessagesNotify> newMessagesNotify =
      std::make_shared<NewMessagesNotify>(m_ProfileId);
    newMessagesNotify->success = true;
    newMessagesNotify->chatId = StrUtil::NumToHex(message->chat_id_);
    newMessagesNotify->chatMessages = chatMessages;
    newMessagesNotify->cached = false;
    newMessagesNotify->sequence = true;
    CallMessageHandler(newMessagesNotify);
  },
  [this](td::td_api::updateChatAction& user_chat_action)
  {
    LOG_TRACE("user chat action update");

    int64_t chatId = user_chat_action.chat_id_;

    if (user_chat_action.sender_id_->get_id() == td::td_api::messageSenderUser::ID)
    {
      auto& message_sender_user =
        static_cast<const td::td_api::messageSenderUser&>(*user_chat_action.sender_id_);
      int64_t userId = message_sender_user.user_id_;

      bool isTyping = false;

      if (user_chat_action.action_->get_id() == td::td_api::chatActionTyping::ID)
      {
        LOG_TRACE("user %d in chat %d is typing", userId, chatId);
        isTyping = true;
      }
      else
      {
        LOG_TRACE("user %d in chat %d is not typing", userId, chatId);
      }

      std::shared_ptr<ReceiveTypingNotify> receiveTypingNotify =
        std::make_shared<ReceiveTypingNotify>(m_ProfileId);
      receiveTypingNotify->chatId = StrUtil::NumToHex(chatId);
      receiveTypingNotify->userId = StrUtil::NumToHex(userId);
      receiveTypingNotify->isTyping = isTyping;
      CallMessageHandler(receiveTypingNotify);
    }
  },
  [this](td::td_api::updateUserStatus& user_status)
  {
    LOG_TRACE("user status update");

    ProcessStatusUpdate(user_status.user_id_, std::move(user_status.status_));
  },
  [this](td::td_api::updateChatReadOutbox& chat_read_outbox)
  {
    LOG_TRACE("chat read outbox update");

    UpdateLastReadOutboxMessage(chat_read_outbox.chat_id_, chat_read_outbox.last_read_outbox_message_id_);
  },
  [this](td::td_api::updateChatReadInbox& chat_read_inbox)
  {
    LOG_TRACE("chat read inbox update");

    UpdateLastReadInboxMessage(chat_read_inbox.chat_id_, chat_read_inbox.last_read_inbox_message_id_);
  },
  [this](td::td_api::updateDeleteMessages& delete_messages)
  {
    if (!delete_messages.is_permanent_ || delete_messages.from_cache_) return;

    LOG_TRACE("delete messages update");

    std::string chatId = StrUtil::NumToHex(delete_messages.chat_id_);
    std::vector<std::int64_t> msgIds = delete_messages.message_ids_;
    for (const auto& msgId : msgIds)
    {
#ifdef CUSTOM_MESSAGE_DELETE_SUPPORT
      static const int messageDelete = AppConfig::GetNum("message_delete");
#else
      static const int messageDelete = MessageDeleteErase;
#endif

      if ((messageDelete == MessageDeleteReplace) || (messageDelete == MessageDeletePrefix))
      {
        std::vector<ChatMessage> chatMessages;
        if (MessageCache::GetOneMessage(m_ProfileId, chatId, StrUtil::NumToHex(msgId), chatMessages))
        {
          ChatMessage chatMessage = chatMessages.front();
          chatMessage.isRead = true;
          chatMessage.isDeleted = true;

          if (messageDelete == MessageDeleteReplace)
          {
            chatMessage.text = std::string("[This message was deleted]");
            chatMessage.fileInfo.clear();
          }
          else // MessageDeletePrefix
          {
            if (!StrUtil::StartsWith(chatMessage.text, "[This message was deleted]"))
            {
              chatMessage.text = std::string("[This message was deleted]\n") + chatMessage.text;
            }
          }

          std::shared_ptr<NewMessagesNotify> newMessagesNotify =
            std::make_shared<NewMessagesNotify>(m_ProfileId);
          newMessagesNotify->success = true;
          newMessagesNotify->chatId = chatId;
          newMessagesNotify->chatMessages = std::vector<ChatMessage>({ chatMessage });
          newMessagesNotify->cached = false;
          newMessagesNotify->sequence = true;
          CallMessageHandler(newMessagesNotify);
        }
      }
      else // (messageDelete == MessageDeleteErase)
      {
        std::shared_ptr<DeleteMessageNotify> deleteMessageNotify =
          std::make_shared<DeleteMessageNotify>(m_ProfileId);
        deleteMessageNotify->success = true;
        deleteMessageNotify->chatId = chatId;
        deleteMessageNotify->msgId = StrUtil::NumToHex(msgId);
        CallMessageHandler(deleteMessageNotify);
      }
    }
  },
  [this](td::td_api::updateConnectionState& connection_state)
  {
    if (!connection_state.state_) return;

    if (connection_state.state_->get_id() == td::td_api::connectionStateWaitingForNetwork::ID)
    {
      LOG_TRACE("update connectionStateWaitingForNetwork");
    }
    else if (connection_state.state_->get_id() == td::td_api::connectionStateConnectingToProxy::ID)
    {
      LOG_TRACE("update connectionStateConnectingToProxy");
    }
    else if (connection_state.state_->get_id() == td::td_api::connectionStateConnecting::ID)
    {
      LOG_TRACE("update connectionStateConnecting");
      Status::Clear(m_ProfileId, Status::FlagOnline);
    }
    else if (connection_state.state_->get_id() == td::td_api::connectionStateUpdating::ID)
    {
      LOG_TRACE("update connectionStateUpdating");
    }
    else if (connection_state.state_->get_id() == td::td_api::connectionStateReady::ID)
    {
      LOG_TRACE("update connectionStateReady");
      m_WasOnline = true; // set flag indicating we have been online at some point
      Status::Set(m_ProfileId, Status::FlagOnline);
      Status::Clear(m_ProfileId, Status::FlagConnecting);
    }
  },
  [this](td::td_api::updateMessageContent& update_message_content)
  {
    LOG_TRACE("update message content");

    int64_t chatId = update_message_content.chat_id_;
    int64_t msgId = update_message_content.message_id_;

    std::shared_ptr<GetMessageRequest> getMessageRequest =
      std::make_shared<GetMessageRequest>();
    getMessageRequest->chatId = StrUtil::NumToHex(chatId);
    getMessageRequest->msgId = StrUtil::NumToHex(msgId);
    getMessageRequest->cached = false;
    SendRequest(getMessageRequest);
  },
  [this](td::td_api::updateMessageEdited& update_message_edited)
  {
    LOG_TRACE("update message edited");

    int64_t chatId = update_message_edited.chat_id_;
    int64_t msgId = update_message_edited.message_id_;

    std::shared_ptr<GetMessageRequest> getMessageRequest =
      std::make_shared<GetMessageRequest>();
    getMessageRequest->chatId = StrUtil::NumToHex(chatId);
    getMessageRequest->msgId = StrUtil::NumToHex(msgId);
    getMessageRequest->cached = false;
    SendRequest(getMessageRequest);
  },
  [this](td::td_api::updateMessageIsPinned& update_message_is_pinned)
  {
    LOG_TRACE("update message is pinned");

    std::shared_ptr<NewMessageIsPinnedNotify> newMessageIsPinnedNotify =
      std::make_shared<NewMessageIsPinnedNotify>(m_ProfileId);
    newMessageIsPinnedNotify->chatId = StrUtil::NumToHex(update_message_is_pinned.chat_id_);
    newMessageIsPinnedNotify->msgId = StrUtil::NumToHex(update_message_is_pinned.message_id_);
    newMessageIsPinnedNotify->isPinned = update_message_is_pinned.is_pinned_;
    CallMessageHandler(newMessageIsPinnedNotify);
  },
  [this](td::td_api::updateChatPosition& update_chat_position)
  {
    LOG_TRACE("update chat position");

    auto position = td::move_tl_object_as<td::td_api::chatPosition>(update_chat_position.position_);
    if (position)
    {
      auto chatList = td::move_tl_object_as<td::td_api::ChatList>(position->list_);
      if (chatList && (chatList->get_id() == td::td_api::chatListMain::ID))
      {
        std::string chatId = StrUtil::NumToHex(update_chat_position.chat_id_);
        if (position->order_ == 0)
        {
          // position 0 indicates removal
          LOG_TRACE("delete chat notify %s", chatId.c_str());

          std::shared_ptr<DeleteChatNotify> deleteChatNotify =
            std::make_shared<DeleteChatNotify>(m_ProfileId);
          deleteChatNotify->success = true;
          deleteChatNotify->chatId = chatId;
          CallMessageHandler(deleteChatNotify);
        }
        else
        {
          bool isPinned = position->is_pinned_;
          LOG_TRACE("update pin notify %s %d", chatId.c_str(), isPinned);

          std::shared_ptr<UpdatePinNotify> updatePinNotify =
            std::make_shared<UpdatePinNotify>(m_ProfileId);
          updatePinNotify->success = true;
          updatePinNotify->chatId = chatId;
          updatePinNotify->isPinned = isPinned;
          updatePinNotify->timePinned = position->order_;
          CallMessageHandler(updatePinNotify);

          // chat appearing in main list means it's unarchived
          bool isArchived = false;
          LOG_TRACE("update archived notify %s %d", chatId.c_str(), isArchived);

          std::shared_ptr<UpdateArchivedNotify> updateArchivedNotify =
            std::make_shared<UpdateArchivedNotify>(m_ProfileId);
          updateArchivedNotify->success = true;
          updateArchivedNotify->chatId = chatId;
          updateArchivedNotify->isArchived = isArchived;
          CallMessageHandler(updateArchivedNotify);
        }
      }
      else if (chatList && (chatList->get_id() == td::td_api::chatListArchive::ID))
      {
        std::string chatId = StrUtil::NumToHex(update_chat_position.chat_id_);
        bool isArchived = (position->order_ > 0);
        LOG_TRACE("update archived notify %s %d", chatId.c_str(), isArchived);

        std::shared_ptr<UpdateArchivedNotify> updateArchivedNotify =
          std::make_shared<UpdateArchivedNotify>(m_ProfileId);
        updateArchivedNotify->success = true;
        updateArchivedNotify->chatId = chatId;
        updateArchivedNotify->isArchived = isArchived;
        CallMessageHandler(updateArchivedNotify);
      }
    }
  },
  [this](td::td_api::updateChatIsMarkedAsUnread& update_marked_as_unread)
  {
    LOG_TRACE("update chat marked as unread");
    std::shared_ptr<UpdateMarkedUnreadNotify> markedUnreadNotify =
      std::make_shared<UpdateMarkedUnreadNotify>(m_ProfileId);
    markedUnreadNotify->chatId = StrUtil::NumToHex(update_marked_as_unread.chat_id_);
    markedUnreadNotify->isMarkedUnread = update_marked_as_unread.is_marked_as_unread_;
    CallMessageHandler(markedUnreadNotify);
  },
  [this](td::td_api::updateChatNotificationSettings& update_chat_notification_settings)
  {
    LOG_TRACE("update chat notification settings");

    auto notification_settings_ =
      td::move_tl_object_as<td::td_api::chatNotificationSettings>(update_chat_notification_settings.notification_settings_);
    if (notification_settings_)
    {
      std::string chatId = StrUtil::NumToHex(update_chat_notification_settings.chat_id_);
      bool isMuted = (notification_settings_->mute_for_ > 0);

      LOG_TRACE("update mute notify %s %d", chatId.c_str(), isMuted);

      std::shared_ptr<UpdateMuteNotify> updateMuteNotify =
        std::make_shared<UpdateMuteNotify>(m_ProfileId);
      updateMuteNotify->success = true;
      updateMuteNotify->chatId = chatId;
      updateMuteNotify->isMuted = isMuted;
      CallMessageHandler(updateMuteNotify);
    }
  },
  [this](td::td_api::updateMessageInteractionInfo& update_message_interaction_info)
  {
    LOG_TRACE("update message interaction info");

    std::string chatId = StrUtil::NumToHex(update_message_interaction_info.chat_id_);
    std::string msgId = StrUtil::NumToHex(update_message_interaction_info.message_id_);

    std::shared_ptr<NewMessageReactionsNotify> newMessageReactionsNotify =
      std::make_shared<NewMessageReactionsNotify>(m_ProfileId);

    newMessageReactionsNotify->chatId = chatId;
    newMessageReactionsNotify->msgId = msgId;

    auto interactionInfo = td::move_tl_object_as<td::td_api::messageInteractionInfo>(update_message_interaction_info.interaction_info_);
    if (interactionInfo)
    {
      GetMsgReactions(interactionInfo, newMessageReactionsNotify->reactions);

      std::shared_ptr<MarkMessageReadRequest> markMessageReadRequest =
        std::make_shared<MarkMessageReadRequest>();
      markMessageReadRequest->chatId = chatId;
      markMessageReadRequest->readAllReactions = true;
      SendRequest(markMessageReadRequest);
    }
    else
    {
      newMessageReactionsNotify->reactions.needConsolidationWithCache = true;
      newMessageReactionsNotify->reactions.replaceCount = true;
    }

    CallMessageHandler(newMessageReactionsNotify);
  },
  [this](td::td_api::updateChatUnreadReactionCount& update_chat_unread_reaction_count)
  {
    LOG_TRACE("update chat unread reaction count");

    // @todo: consider only fetching for current chat, and/or when switching chat.
    int64_t chatId = update_chat_unread_reaction_count.chat_id_;

    std::shared_ptr<GetUnreadReactionsRequest> getUnreadReactionsRequest =
      std::make_shared<GetUnreadReactionsRequest>();
    getUnreadReactionsRequest->chatId = StrUtil::NumToHex(chatId);
    SendRequest(getUnreadReactionsRequest);
  },
  [](td::td_api::updateMessageUnreadReactions&)
  {
    LOG_TRACE("update message unread reactions");
  },
  [](td::td_api::updateRecentStickers&)
  {
    LOG_TRACE("update recent stickers");
  },
  [](td::td_api::updateFavoriteStickers&)
  {
    LOG_TRACE("update favorite stickers");
  },
  [](td::td_api::updateInstalledStickerSets&)
  {
    LOG_TRACE("update installed sticker sets");
  },
  [](td::td_api::updateTrendingStickerSets&)
  {
    LOG_TRACE("update trending sticker sets");
  },
  [](td::td_api::updateOption&)
  {
    LOG_TRACE("update option");
  },
  [](td::td_api::updateScopeNotificationSettings&)
  {
    LOG_TRACE("update scope notification settings");
  },
  [](td::td_api::updateUnreadChatCount&)
  {
    LOG_TRACE("update unread chat count");
  },
  [](td::td_api::updateHavePendingNotifications&)
  {
    LOG_TRACE("update have pending notifications");
  },
  [](td::td_api::updateChatLastMessage&)
  {
    LOG_TRACE("update chat last message");
  },
  [](td::td_api::updateDiceEmojis&)
  {
    LOG_TRACE("update dice emojis");
  },
  [](td::td_api::updateSupergroup&)
  {
    LOG_TRACE("update supergroup");
  },
  [](td::td_api::updateChatTheme&)
  {
    LOG_TRACE("update chat theme");
  },
  [](td::td_api::updateUnreadMessageCount&)
  {
    LOG_TRACE("update unread message count");
  },
  [](td::td_api::updateAnimationSearchParameters&)
  {
    LOG_TRACE("update animation search parameters");
  },
  [](td::td_api::updateBasicGroup&)
  {
    LOG_TRACE("update basic group");
  },
  [](td::td_api::updateSavedAnimations&)
  {
    LOG_TRACE("update saved animations");
  },
  [](td::td_api::updateFile&)
  {
    LOG_TRACE("update file");
  },
  [](auto& anyupdate)
  {
    LOG_TRACE("other update %d", anyupdate.ID);
  }
  ));
  // *INDENT-ON*
}

void TgChat::Impl::ProcessStatusUpdate(int64_t p_UserId,
                                       td::td_api::object_ptr<td::td_api::UserStatus> p_Status)
{
  if (!p_Status) return;

  if (IsGroup(p_UserId) || IsSelf(p_UserId)) return;

  bool isOnline = false;
  int64_t timeSeen = TimeSeenNone;
  std::int32_t statusId = p_Status->get_id();
  switch (statusId)
  {
    case td::td_api::userStatusOnline::ID:
      isOnline = true;
      break;

    case td::td_api::userStatusLastMonth::ID:
      timeSeen = TimeSeenLastMonth;
      break;

    case td::td_api::userStatusLastWeek::ID:
      timeSeen = TimeSeenLastWeek;
      break;

    case td::td_api::userStatusOffline::ID:
      {
        auto& user_status_offline =
          static_cast<const td::td_api::userStatusOffline&>(*p_Status);
        timeSeen = static_cast<int64_t>(user_status_offline.was_online_) * 1000;
      }
      break;

    case td::td_api::userStatusEmpty::ID:
      break;

    case td::td_api::userStatusRecently::ID:
      break;

    default:
      break;
  }

  std::shared_ptr<ReceiveStatusNotify> receiveStatusNotify =
    std::make_shared<ReceiveStatusNotify>(m_ProfileId);
  receiveStatusNotify->userId = StrUtil::NumToHex(p_UserId);
  receiveStatusNotify->isOnline = isOnline;
  receiveStatusNotify->timeSeen = timeSeen;
  CallMessageHandler(receiveStatusNotify);
}

std::function<void(TgChat::Impl::Object)> TgChat::Impl::CreateAuthQueryHandler()
{
  return [this, id = m_AuthQueryId](Object object)
  {
    if (id == m_AuthQueryId)
    {
      CheckAuthError(std::move(object));
    }
  };
}

void TgChat::Impl::OnAuthStateUpdate()
{
  m_AuthQueryId++;
  // *INDENT-OFF*
  td::td_api::downcast_call(*m_AuthorizationState, overloaded(
  [this](td::td_api::authorizationStateReady&)
  {
    LOG_DEBUG("auth ready");
    m_Authorized = true;
    m_WasAuthorized = true;
    if (m_IsSetup)
    {
      m_Running = false;
    }
    else
    {
      if (m_IsReinit)
      {
        SetProtocolUiControl(false);
      }

      SendQuery(td::td_api::make_object<td::td_api::getMe>(),
      [this](Object object)
      {
        if (object->get_id() == td::td_api::error::ID) return;

        auto user_ = td::move_tl_object_as<td::td_api::user>(object);
        m_SelfUserId = user_->id_;

        if (m_ContactInfos.count(m_SelfUserId))
        {
          // notify of (self) contact again, now that self user id is known
          m_ContactInfos[m_SelfUserId].isSelf = true;
          m_ContactInfos[m_SelfUserId].phone = user_->phone_number_;
          std::shared_ptr<NewContactsNotify> newContactsNotify =
            std::make_shared<NewContactsNotify>(m_ProfileId);
          newContactsNotify->contactInfos =
            std::vector<ContactInfo>({ m_ContactInfos[m_SelfUserId] });
          CallMessageHandler(newContactsNotify);
        }
      });

      std::shared_ptr<ConnectNotify> connectNotify = std::make_shared<ConnectNotify>(m_ProfileId);
      connectNotify->success = true;

      std::shared_ptr<DeferNotifyRequest> deferNotifyRequest =
        std::make_shared<DeferNotifyRequest>();
      deferNotifyRequest->serviceMessage = connectNotify;
      SendRequest(deferNotifyRequest);
    }
  },
  [this](td::td_api::authorizationStateLoggingOut&)
  {
    LOG_DEBUG("auth logging out");
    m_Authorized = false;
  },
  [](td::td_api::authorizationStateClosing&)
  {
    LOG_DEBUG("auth closing");
  },
  [this](td::td_api::authorizationStateClosed&)
  {
    LOG_DEBUG("auth closed");
    m_Authorized = false;
    m_Running = false;

    if (m_WasAuthorized)
    {
      LOG_WARNING("session closed by other device");
      StartAuthInput(AuthInputSessionClosed);
    }
  },
  [this](td::td_api::authorizationStateWaitCode&)
  {
    LOG_DEBUG("auth wait code");
    if (m_IsSetup)
    {
      LOG_DEBUG("fresh code");
    }
    else
    {
      LOG_DEBUG("reinit code");
      if (!m_IsReinit)
      {
        m_IsReinit = true;
        ShowReauthRequired(GetProfilePhoneNumber());
      }
    }

    StartAuthInput(AuthInputCode);
  },
  [this](td::td_api::authorizationStateWaitRegistration&)
  {
    LOG_DEBUG("auth wait registration");
    if (m_IsSetup || m_IsReinit)
    {
      StartAuthInput(AuthInputRegistration);
    }
    else
    {
      LOG_DEBUG("Unexpected state");
      m_Running = false;
    }
  },
  [this](td::td_api::authorizationStateWaitPassword&)
  {
    LOG_DEBUG("auth wait password");
    if (m_IsSetup || m_IsReinit)
    {
      StartAuthInput(AuthInputPassword);
    }
    else
    {
      LOG_DEBUG("unexpected state");
      m_Running = false;
    }
  },
  [this](td::td_api::authorizationStateWaitPhoneNumber&)
  {
    LOG_DEBUG("auth wait phone number");
    if (!SetupUtil::GetConfigOrEnvFlag("USE_PAIRING_CODE"))
    {
      LOG_DEBUG("requesting QR auth");
      SendQuery(td::td_api::make_object<td::td_api::requestQrCodeAuthentication>(
                  std::vector<int64_t>{}),
                CreateAuthQueryHandler());
    }
    else
    {
      std::string phone_number;
      if (m_IsSetup)
      {
        LOG_DEBUG("fresh number");
        phone_number = m_SetupPhoneNumber;
      }
      else
      {
        LOG_DEBUG("reinit number");
        phone_number = GetProfilePhoneNumber();
        if (!m_IsReinit)
        {
          m_IsReinit = true;
          ShowReauthRequired(phone_number);
        }
      }

      SendQuery(td::td_api::make_object<td::td_api::setAuthenticationPhoneNumber>(phone_number,
                                                                                  nullptr),
                CreateAuthQueryHandler());
    }
  },
  [this](td::td_api::authorizationStateWaitTdlibParameters&)
  {
    LOG_DEBUG("auth wait tdlib parameters");
    std::string key;
    if (m_IsSetup)
    {
      // generate new key during setup
      key = GetRandomString(16);
      m_Config.Set("local_key", key);
    }
    else
    {
      // use saved local encryption key
      key = m_Config.Get("local_key");
      if (key.empty())
      {
        LOG_WARNING("local_key is not set");
      }
    }

    const std::string dbPath(m_ProfileDir + std::string("/tdlib"));
    auto set_parameters = td::td_api::make_object<td::td_api::setTdlibParameters>();
    set_parameters->use_test_dc_ = false;
    set_parameters->database_directory_ = dbPath;
    set_parameters->database_encryption_key_ = key;
    set_parameters->use_message_database_ = true;
    set_parameters->use_secret_chats_ = true;

    // braids' credentials come from the build (TG_API_ID / TG_API_HASH, see
    // CMakeLists.txt); nchat's are the fallback for development builds; the
    // environment variables TG_APIID / TG_APIHASH override both
#if defined(TG_API_ID) && defined(TG_API_HASH)
    const std::string buildApiId = TG_API_ID;
    const std::string buildApiHash = TG_API_HASH;
#else
    const std::string buildApiId = StrUtil::StrFromHex("3130343132303237");
    const std::string buildApiHash = StrUtil::StrFromHex("3536373261353832633265666532643939363232326636343237386563616163");
#endif
    std::string apiId = getenv("TG_APIID") ? getenv("TG_APIID") : buildApiId;
    set_parameters->api_id_ = StrUtil::ToInteger(apiId);

    std::string apiHash = getenv("TG_APIHASH") ? getenv("TG_APIHASH") : buildApiHash;
    set_parameters->api_hash_ = apiHash;

    set_parameters->system_language_code_ = "en";
    set_parameters->device_model_ = "Desktop";
#if defined(__linux__)
    set_parameters->system_version_ = "Linux";
#elif defined(__APPLE__)
    set_parameters->system_version_ = "Darwin";
#elif defined(__FreeBSD__)
    set_parameters->system_version_ = "FreeBSD";
#elif defined(__OpenBSD__)
    set_parameters->system_version_ = "OpenBSD";
#else
    set_parameters->system_version_ = "Unknown";
#endif
    static std::string appVersion = AppUtil::GetAppVersion();
    set_parameters->application_version_ = appVersion.c_str();
    SendQuery(std::move(set_parameters), CreateAuthQueryHandler());
  },
  [this](td::td_api::authorizationStateWaitOtherDeviceConfirmation& state)
  {
    LOG_DEBUG("auth wait other device link");
    if (!m_IsSetup && !m_IsReinit)
    {
      m_IsReinit = true;
      ShowReauthRequired(GetProfilePhoneNumber());
    }

    AuthUtil::ShowQr(m_AuthHandler, "Open Telegram on your phone, go to Settings > Devices,\n"
                     "tap \"Link Desktop Device\" and scan this QR code.", state.link_);

    LOG_DEBUG("Link URL: %s", state.link_.c_str());
  },
  [this](auto& anystate)
  {
    LOG_DEBUG("auth other state %d", anystate.ID);
    m_Running = false;
  }
  ));
  // *INDENT-ON*
}

void TgChat::Impl::StartAuthInput(AuthInputType p_Type)
{
  {
    std::unique_lock<std::mutex> lock(m_AuthInputMutex);
    m_AuthInputType = p_Type;
    m_AuthInputQueryId = m_AuthQueryId;
  }

  if (!m_AuthInputThread.joinable())
  {
    m_AuthInputThread = std::thread(&TgChat::Impl::AuthInputLoop, this);
  }

  m_AuthInputCondVar.notify_one();
}

void TgChat::Impl::StopAuthInput()
{
  {
    std::unique_lock<std::mutex> lock(m_AuthInputMutex);
    m_AuthInputType = AuthInputNone;
  }
  m_AuthInputCondVar.notify_one();

  // Skip interrupting getline and just detach rather than join.
  // The thread will exit when stdin closes or the process exits.
  if (m_AuthInputThread.joinable())
  {
    m_AuthInputThread.detach();
  }
}

void TgChat::Impl::AuthInputLoop()
{
  while (true)
  {
    AuthInputType inputType = AuthInputNone;
    std::uint64_t authQueryId = 0;

    {
      std::unique_lock<std::mutex> lock(m_AuthInputMutex);
      m_AuthInputCondVar.wait(lock, [this]()
      {
        return (m_AuthInputType != AuthInputNone) || !m_Running;
      });

      if (!m_Running && (m_AuthInputType == AuthInputNone)) return;

      inputType = m_AuthInputType;
      authQueryId = m_AuthInputQueryId;
      m_AuthInputType = AuthInputNone;
    }

    switch (inputType)
    {
      case AuthInputCode:
        {
          std::string code;
          if (!AuthUtil::Input(m_AuthHandler, s_AuthFieldCode, "Authentication code", code))
          {
            m_Running = false;
            return;
          }
          if (m_AuthQueryId != authQueryId) break;
          SendQuery(td::td_api::make_object<td::td_api::checkAuthenticationCode>(code),
                    CreateAuthQueryHandler());
        }
        break;

      case AuthInputPassword:
        {
          std::string password;
          if (!AuthUtil::Input(m_AuthHandler, s_AuthFieldPassword, "Two-step verification password", password,
                               true /*p_IsSecret*/))
          {
            m_Running = false;
            return;
          }
          if (m_AuthQueryId != authQueryId) break;
          SendQuery(td::td_api::make_object<td::td_api::checkAuthenticationPassword>(password),
                    CreateAuthQueryHandler());
          AuthUtil::SecureClear(password);
        }
        break;

      case AuthInputRegistration:
        {
          std::string first_name;
          std::string last_name;
          if (!AuthUtil::Input(m_AuthHandler, s_AuthFieldFirstName, "First name", first_name))
          {
            m_Running = false;
            return;
          }

          if (!AuthUtil::Input(m_AuthHandler, s_AuthFieldLastName, "Last name", last_name, false /*p_IsSecret*/,
                               true /*p_IsOptional*/))
          {
            m_Running = false;
            return;
          }
          if (m_AuthQueryId != authQueryId) break;
          bool disable_notification = false;
          SendQuery(td::td_api::make_object<td::td_api::registerUser>(first_name, last_name, disable_notification),
                    CreateAuthQueryHandler());
        }
        break;

      case AuthInputSessionClosed:
        {
          if (m_AuthHandler)
          {
            AuthUtil::ShowError(m_AuthHandler, "Session terminated by other device. Remove the account and add it "
                                "again to log in.");
            return;
          }

          SetProtocolUiControl(true);
          std::cout << "\n";
          std::cout << "WARNING: Session terminated by other device.\n";
          std::cout << "Please restart to reauthenticate. Press ENTER to continue.\n";
          std::string str;
          std::getline(std::cin, str);
          SetProtocolUiControl(false);
          LOG_TRACE("request app exit");
          std::shared_ptr<RequestAppExitNotify> requestAppExitNotify =
            std::make_shared<RequestAppExitNotify>(m_ProfileId);
          CallMessageHandler(requestAppExitNotify);
        }
        return;

      default:
        break;
    }
  }
}

void TgChat::Impl::SendQuery(td::td_api::object_ptr<td::td_api::Function> f,
                             std::function<void(Object)> handler)
{
  auto request_id = GetNextQueryId();
  if (handler)
  {
    std::unique_lock<std::mutex> lock(m_HandlersMutex);
    m_Handlers.emplace(request_id, std::move(handler));
  }

  if (m_ClientManager)
  {
    m_ClientManager->send(m_ClientId, request_id, std::move(f));
  }
}

void TgChat::Impl::CheckAuthError(Object object)
{
  if (object->get_id() == td::td_api::error::ID)
  {
    auto error = td::move_tl_object_as<td::td_api::error>(object);
    LOG_WARNING("auth error \"%s\"", to_string(error).c_str());
    if (m_IsSetup || m_IsReinit)
    {
      AuthUtil::ShowError(m_AuthHandler, "Authentication error: " + error->message_);
      if (m_IsReinit)
      {
        SetProtocolUiControl(false);
      }

      m_IsSetup = false;
      m_IsReinit = false;

      LOG_TRACE("request app exit");
      std::shared_ptr<RequestAppExitNotify> requestAppExitNotify =
        std::make_shared<RequestAppExitNotify>(m_ProfileId);
      CallMessageHandler(requestAppExitNotify);
    }

    m_Running = false;
    Status::Clear(m_ProfileId, Status::FlagConnecting);
  }
}

void TgChat::Impl::CreateChat(Object p_Object)
{
  Status::Clear(m_ProfileId, Status::FlagUpdating);

  if (p_Object->get_id() == td::td_api::error::ID)
  {
    LOG_WARNING("create chat failed");
    return;
  }

  auto chat = td::move_tl_object_as<td::td_api::chat>(p_Object);
  int64_t chatId = chat->id_;

  ChatInfo chatInfo;
  chatInfo.id = StrUtil::NumToHex(chatId);

  std::shared_ptr<CreateChatNotify> createChatNotify = std::make_shared<CreateChatNotify>(m_ProfileId);
  createChatNotify->success = true;
  createChatNotify->chatInfo = chatInfo;

  CallMessageHandler(createChatNotify);

  // Ensure the chat is in the main list (unarchives if needed, no-op otherwise)
  auto add_chat_to_list = td::td_api::make_object<td::td_api::addChatToList>();
  add_chat_to_list->chat_id_ = chatId;
  add_chat_to_list->chat_list_ = td::td_api::make_object<td::td_api::chatListMain>();
  SendQuery(std::move(add_chat_to_list), [](Object) { });
}

std::string TgChat::Impl::GetRandomString(size_t p_Len)
{
  srand(time(0));
  std::string str = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
  std::string newstr;
  int pos;
  while (newstr.size() != p_Len)
  {
    pos = ((rand() % (str.size() - 1)));
    newstr += str.substr(pos, 1);
  }
  return newstr;
}

std::uint64_t TgChat::Impl::GetNextQueryId()
{
  std::unique_lock<std::mutex> lock(m_CurrentQueryIdMutex);
  return ++m_CurrentQueryId;
}

std::int64_t TgChat::Impl::GetSenderId(td::td_api::object_ptr<td::td_api::MessageSender>&& p_TdMessageSender)
{
  std::int64_t senderId = 0;
  if (p_TdMessageSender)
  {
    if (p_TdMessageSender->get_id() == td::td_api::messageSenderUser::ID)
    {
      auto& message_sender_user =
        static_cast<const td::td_api::messageSenderUser&>(*p_TdMessageSender);
      senderId = message_sender_user.user_id_;
    }
    else if (p_TdMessageSender->get_id() == td::td_api::messageSenderChat::ID)
    {
      auto& message_sender_chat =
        static_cast<const td::td_api::messageSenderChat&>(*p_TdMessageSender);
      senderId = message_sender_chat.chat_id_;
    }
  }

  return senderId;
}

static int32_t BytePosToUtf16Pos(const std::string& p_Str, size_t p_BytePos)
{
  int32_t utf16Units = 0;
  size_t i = 0;
  while (i < p_Str.size() && i < p_BytePos)
  {
    unsigned char c = static_cast<unsigned char>(p_Str[i]);
    if (c < 0x80)
    {
      i += 1;
      utf16Units += 1;
    }
    else if (c < 0xE0)
    {
      i += 2;
      utf16Units += 1;
    }
    else if (c < 0xF0)
    {
      i += 3;
      utf16Units += 1;
    }
    else
    {
      i += 4;
      utf16Units += 2; // surrogate pair = 2 UTF-16 code units
    }
  }
  return utf16Units;
}

static size_t Utf16PosToBytePos(const std::string& p_Str, int32_t p_Utf16Pos)
{
  int32_t utf16Units = 0;
  size_t i = 0;
  while (i < p_Str.size() && utf16Units < p_Utf16Pos)
  {
    unsigned char c = static_cast<unsigned char>(p_Str[i]);
    if (c < 0x80)
    {
      i += 1;
      utf16Units += 1;
    }
    else if (c < 0xE0)
    {
      i += 2;
      utf16Units += 1;
    }
    else if (c < 0xF0)
    {
      i += 3;
      utf16Units += 1;
    }
    else
    {
      i += 4;
      utf16Units += 2; // surrogate pair = 2 UTF-16 code units
    }
  }
  return i;
}

void TgChat::Impl::ProcessMentionEntities(td::td_api::object_ptr<td::td_api::formattedText>& p_FormattedText)
{
  static const bool bracketQuote = AppConfig::GetBool("mentions_quoted");
  auto& text = p_FormattedText->text_;
  auto& entities = p_FormattedText->entities_;

  for (int i = static_cast<int>(entities.size()) - 1; i >= 0; --i)
  {
    auto& entity = entities[i];
    const auto entityId = entity->type_->get_id();

    if (entityId == td::td_api::textEntityTypeMentionName::ID)
    {
      const int32_t utf16Offset = entity->offset_;
      const int32_t utf16Length = entity->length_;

      // Convert UTF-16 offset to byte position
      size_t byteOffset = Utf16PosToBytePos(text, utf16Offset);
      size_t byteEnd = Utf16PosToBytePos(text, utf16Offset + utf16Length);
      std::string mentionText = text.substr(byteOffset, byteEnd - byteOffset);

      bool hasSpaces = (mentionText.find(' ') != std::string::npos);
      std::string prefix;
      std::string suffix;
      if (bracketQuote && hasSpaces)
      {
        prefix = "@[";
        suffix = "]";
      }
      else
      {
        prefix = "@";
      }

      // Insert suffix first (at higher position), then prefix
      text.insert(byteEnd, suffix);
      text.insert(byteOffset, prefix);

      int32_t prefixUtf16Len = static_cast<int32_t>(prefix.size());
      int32_t suffixUtf16Len = static_cast<int32_t>(suffix.size());
      int32_t totalInserted = prefixUtf16Len + suffixUtf16Len;

      // Adjust offsets of other entities
      for (int j = 0; j < static_cast<int>(entities.size()); ++j)
      {
        if (j == i) continue;
        auto& other = entities[j];

        if (other->offset_ + other->length_ <= utf16Offset)
        {
          // Entity entirely before mention - no change
        }
        else if (other->offset_ <= utf16Offset &&
                 other->offset_ + other->length_ >= utf16Offset + utf16Length)
        {
          // Entity contains the mention - extend its length
          other->length_ += totalInserted;
        }
        else if (other->offset_ >= utf16Offset + utf16Length)
        {
          // Entity entirely after mention - shift offset
          other->offset_ += totalInserted;
        }
        else if (other->offset_ >= utf16Offset && other->offset_ < utf16Offset + utf16Length)
        {
          // Entity starts inside mention - shift by prefix, extend by suffix
          other->offset_ += prefixUtf16Len;
          other->length_ += suffixUtf16Len;
        }
      }

      // Erase the mention entity
      entities.erase(entities.begin() + i);
    }
    else if (entityId == td::td_api::textEntityTypeMention::ID)
    {
      // Text already has @username, just remove the entity so getMarkdownText works
      entities.erase(entities.begin() + i);
    }
  }
}

std::string TgChat::Impl::PreprocessMentionText(const std::string& p_Text,
                                                const std::map<std::string, std::string>& p_Mentions,
                                                std::vector<MentionInfo>& p_MentionInfos)
{
  p_MentionInfos.clear();
  std::string text = p_Text;

  // Collect mention positions in forward pass
  struct MentionPos
  {
    size_t patternStart; // byte offset of '@'
    size_t patternEnd;   // byte offset past the full pattern
    std::string displayName;
    std::string userId;
  };
  std::vector<MentionPos> positions;

  size_t pos = 0;
  while (pos < text.size())
  {
    size_t atPos = text.find('@', pos);
    if (atPos == std::string::npos) break;

    std::string name;
    size_t fullEnd = 0;

    if (atPos + 1 < text.size() && text[atPos + 1] == '[')
    {
      // @[Name With Spaces] pattern
      size_t closeBracket = text.find(']', atPos + 2);
      if (closeBracket != std::string::npos)
      {
        name = text.substr(atPos + 2, closeBracket - (atPos + 2));
        fullEnd = closeBracket + 1;
      }
    }

    if (name.empty() && atPos + 1 < text.size())
    {
      // @Name pattern (word chars until space/end)
      size_t namePos = atPos + 1;
      size_t end = namePos;
      while (end < text.size() && text[end] != ' ' && text[end] != '\n' &&
             text[end] != '\t' && text[end] != '@')
      {
        end++;
      }
      if (end > namePos)
      {
        name = text.substr(namePos, end - namePos);
        fullEnd = end;
      }
    }

    if (!name.empty())
    {
      auto it = p_Mentions.find(name);
      if (it == p_Mentions.end())
      {
        // Trim trailing punctuation and retry
        std::string trimmed = name;
        while (!trimmed.empty() && (trimmed.back() == '.' || trimmed.back() == ',' ||
                                    trimmed.back() == '!' || trimmed.back() == '?' ||
                                    trimmed.back() == ':' || trimmed.back() == ';'))
        {
          trimmed.pop_back();
        }
        if (trimmed != name)
        {
          it = p_Mentions.find(trimmed);
          if (it != p_Mentions.end())
          {
            // Adjust fullEnd to exclude trimmed punctuation
            fullEnd -= (name.size() - trimmed.size());
            name = trimmed;
          }
        }
      }
      if (it != p_Mentions.end())
      {
        // Telegram does not support spaces in mention display names,
        // so truncate to first word
        std::string displayName = name;
        size_t spacePos = name.find(' ');
        if (spacePos != std::string::npos)
        {
          displayName = name.substr(0, spacePos);
        }

        MentionPos mp;
        mp.patternStart = atPos;
        mp.patternEnd = fullEnd;
        mp.displayName = displayName;
        mp.userId = it->second;
        positions.push_back(mp);
        pos = fullEnd;
        continue;
      }
    }

    pos = atPos + 1;
  }

  // Replace in reverse order to keep earlier byte offsets valid
  for (int i = static_cast<int>(positions.size()) - 1; i >= 0; --i)
  {
    const MentionPos& mp = positions[i];
    text.replace(mp.patternStart, mp.patternEnd - mp.patternStart, mp.displayName);
  }

  // Build MentionInfo with final byte positions
  // Since we replaced in reverse, positions[0..n] patternStart values are still valid
  for (const auto& mp : positions)
  {
    MentionInfo info;
    info.bytePos = mp.patternStart;
    info.displayName = mp.displayName;
    info.userId = mp.userId;
    p_MentionInfos.push_back(info);
  }

  return text;
}

void TgChat::Impl::AddMentionEntities(td::td_api::object_ptr<td::td_api::formattedText>& p_FormattedText,
                                      const std::vector<MentionInfo>& p_MentionInfos)
{
  if (!p_FormattedText || p_MentionInfos.empty()) return;

  const std::string& text = p_FormattedText->text_;
  auto& entities = p_FormattedText->entities_;

  for (const auto& info : p_MentionInfos)
  {
    // Find the displayName in the formatted text at or near the expected position
    size_t foundPos = text.find(info.displayName, info.bytePos);
    if (foundPos == std::string::npos)
    {
      foundPos = text.find(info.displayName);
    }
    if (foundPos == std::string::npos)
    {
      LOG_WARNING("Could not find mention displayName '%s' in formatted text", info.displayName.c_str());
      continue;
    }

    int32_t utf16Offset = BytePosToUtf16Pos(text, foundPos);
    int32_t utf16Len = BytePosToUtf16Pos(info.displayName, info.displayName.size());

    int64_t userId = StrUtil::NumFromHex<int64_t>(info.userId);
    auto mentionType = td::td_api::make_object<td::td_api::textEntityTypeMentionName>(userId);
    auto mentionEntity = td::td_api::make_object<td::td_api::textEntity>(
      utf16Offset, utf16Len, std::move(mentionType));
    entities.push_back(std::move(mentionEntity));
  }
}

std::string TgChat::Impl::GetText(td::td_api::object_ptr<td::td_api::formattedText>&& p_FormattedText)
{
  if (!p_FormattedText) return "";

  ProcessMentionEntities(p_FormattedText);

  std::string text = p_FormattedText->text_;
  static const bool markdownEnabled = (m_Config.Get("markdown_enabled") == "1");
  static const int32_t markdownVersion = (m_Config.Get("markdown_version") == "1") ? 1 : 2;
  if (markdownEnabled)
  {
    auto getMarkdownText = td::td_api::make_object<td::td_api::getMarkdownText>(std::move(p_FormattedText));
    td::Client::Request parseRequest{ 2, std::move(getMarkdownText) };
    auto parseResponse = td::Client::execute(std::move(parseRequest));
    if (parseResponse.object->get_id() == td::td_api::formattedText::ID)
    {
      auto formattedText = td::td_api::move_object_as<td::td_api::formattedText>(parseResponse.object);
      text = formattedText->text_;
      if (markdownVersion == 1)
      {
        text = ConvertMarkdownV2ToV1(text);
      }
    }
  }

  return text;
}

static std::string TrimVcardStr(const std::string& p_Str)
{
  static const std::string whitespace = " \t\r\n";
  const size_t begin = p_Str.find_first_not_of(whitespace);
  if (begin == std::string::npos) return std::string();

  const size_t end = p_Str.find_last_not_of(whitespace);
  return p_Str.substr(begin, end - begin + 1);
}

// Get values of a vCard field (ex: "TEL", "EMAIL"), ignoring any item group prefix and type params,
// i.e. "item1.EMAIL;type=INTERNET:a@b.c" is treated as field "EMAIL" with value "a@b.c".
static std::vector<std::string> GetVcardValues(const std::string& p_Vcard, const std::string& p_Field)
{
  std::vector<std::string> values;
  const std::vector<std::string> lines = StrUtil::Split(p_Vcard, '\n');
  for (const auto& line : lines)
  {
    const size_t colonPos = line.find(':');
    if (colonPos == std::string::npos) continue;

    std::string field = line.substr(0, colonPos);
    const size_t semiPos = field.find(';');
    if (semiPos != std::string::npos)
    {
      field = field.substr(0, semiPos);
    }

    const size_t dotPos = field.find('.');
    if (dotPos != std::string::npos)
    {
      field = field.substr(dotPos + 1);
    }

    if (StrUtil::ToLower(TrimVcardStr(field)) != StrUtil::ToLower(p_Field)) continue;

    const std::string value = TrimVcardStr(line.substr(colonPos + 1));
    if (value.empty()) continue;

    values.push_back(value);
  }

  return values;
}

// Format a contact card as "[Contact]" tag on its own line, followed by "Field: value" lines.
static std::string GetContactText(const td::td_api::contact& p_Contact)
{
  std::vector<std::string> lines;

  std::string name = p_Contact.first_name_;
  if (!p_Contact.last_name_.empty())
  {
    if (!name.empty())
    {
      name += " ";
    }

    name += p_Contact.last_name_;
  }

  name = TrimVcardStr(name);
  if (!name.empty())
  {
    lines.push_back("Name: " + name);
  }

  const std::string phone = TrimVcardStr(p_Contact.phone_number_);
  if (!phone.empty())
  {
    lines.push_back("Phone: " + phone);
  }

  const std::vector<std::string> emails = GetVcardValues(p_Contact.vcard_, "EMAIL");
  if (!emails.empty())
  {
    lines.push_back("Email: " + StrUtil::Join(emails, ", "));
  }

  if (lines.empty()) return "[Contact]";

  return "[Contact]\n" + StrUtil::Join(lines, "\n");
}

void TgChat::Impl::TdMessageContentConvert(td::td_api::MessageContent& p_TdMessageContent, int64_t p_SenderId,
                                           std::string& p_Text, std::string& p_FileInfo)
{
  if (p_TdMessageContent.get_id() == td::td_api::messageText::ID)
  {
    auto& messageText = static_cast<td::td_api::messageText&>(p_TdMessageContent);
    p_Text = GetText(std::move(messageText.text_));
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageAnimatedEmoji::ID)
  {
    auto& messageAnimatedEmoji = static_cast<td::td_api::messageAnimatedEmoji&>(p_TdMessageContent);
    p_Text = messageAnimatedEmoji.emoji_;
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageAnimation::ID)
  {
    auto& messageAnimation = static_cast<td::td_api::messageAnimation&>(p_TdMessageContent);
    auto& animation = messageAnimation.animation_;
    p_Text = GetText(std::move(messageAnimation.caption_));

    auto& animationFile = animation->animation_;
    auto& localFile = animationFile->local_;
    auto& localPath = localFile->path_;
    FileInfo fileInfo;
    // braids: shown like a GIF (muted, looping)
    fileInfo.fileType = (animation->mime_type_.empty() ? std::string("video/mp4") : animation->mime_type_) + "; braids=gif";
    std::string id = animationFile->remote_->id_;
    fileInfo.fileId = id;
    if (!localPath.empty())
    {
      fileInfo.filePath = localPath;
      fileInfo.fileStatus = FileStatusDownloaded;
    }
    else
    {
      fileInfo.filePath = "[Animation]";
      fileInfo.fileStatus = FileStatusNotDownloaded;
    }

    p_FileInfo = ProtocolUtil::FileInfoToHex(fileInfo);
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageAudio::ID)
  {
    auto& messageAudio = static_cast<td::td_api::messageAudio&>(p_TdMessageContent);

    std::string id = messageAudio.audio_->audio_->remote_->id_;
    std::string path = messageAudio.audio_->audio_->local_->path_;
    std::string fileName = messageAudio.audio_->file_name_;
    p_Text = GetText(std::move(messageAudio.caption_));
    FileInfo fileInfo;
    fileInfo.fileType = messageAudio.audio_->mime_type_;
    fileInfo.fileId = id;
    if (!path.empty())
    {
      fileInfo.filePath = path;
      fileInfo.fileStatus = FileStatusDownloaded;
    }
    else
    {
      fileInfo.filePath = fileName;
      fileInfo.fileStatus = FileStatusNotDownloaded;
    }

    p_FileInfo = ProtocolUtil::FileInfoToHex(fileInfo);
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageCall::ID)
  {
    // braids: "[Call:<voice|video>:<status>:<seconds>]" (ChatModel, #51)
    auto& messageCall = static_cast<td::td_api::messageCall&>(p_TdMessageContent);
    std::string status = "cancelled";
    const int32_t reason = messageCall.discard_reason_ ? messageCall.discard_reason_->get_id() : 0;
    if ((messageCall.duration_ > 0) || (reason == td::td_api::callDiscardReasonUpgradeToGroupCall::ID))
    {
      status = "answered";
    }
    else if (reason == td::td_api::callDiscardReasonMissed::ID)
    {
      status = "missed";
    }
    else if (reason == td::td_api::callDiscardReasonDeclined::ID)
    {
      status = "declined";
    }
    else if (reason == td::td_api::callDiscardReasonDisconnected::ID)
    {
      status = "failed";
    }

    p_Text = std::string("[Call:") + (messageCall.is_video_ ? "video" : "voice") + ":" + status + ":" +
             std::to_string((messageCall.duration_ > 0) ? messageCall.duration_ : 0) + "]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageContact::ID)
  {
    auto& messageContact = static_cast<td::td_api::messageContact&>(p_TdMessageContent);
    p_Text = GetContactText(*messageContact.contact_);
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageLocation::ID)
  {
    p_Text = "[Location]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageLiveLocation::ID)
  {
    p_Text = "[LiveLocation]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageContactRegistered::ID)
  {
    p_Text = "[Joined Telegram]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageCustomServiceAction::ID)
  {
    p_Text = "[CustomServiceAction]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageDocument::ID)
  {
    auto& messageDocument = static_cast<td::td_api::messageDocument&>(p_TdMessageContent);

    std::string id = messageDocument.document_->document_->remote_->id_;
    std::string path = messageDocument.document_->document_->local_->path_;
    std::string fileName = messageDocument.document_->file_name_;
    p_Text = GetText(std::move(messageDocument.caption_));
    FileInfo fileInfo;
    fileInfo.fileType = messageDocument.document_->mime_type_;
    fileInfo.fileId = id;
    if (!path.empty())
    {
      fileInfo.filePath = path;
      fileInfo.fileStatus = FileStatusDownloaded;
    }
    else
    {
      fileInfo.filePath = fileName;
      fileInfo.fileStatus = FileStatusNotDownloaded;
    }

    p_FileInfo = ProtocolUtil::FileInfoToHex(fileInfo);
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messagePhoto::ID)
  {
    auto& messagePhoto = static_cast<td::td_api::messagePhoto&>(p_TdMessageContent);
    auto& photo = messagePhoto.photo_;
    auto& sizes = photo->sizes_;
    p_Text = GetText(std::move(messagePhoto.caption_));
    if (!sizes.empty())
    {
      auto& largestSize = sizes.back();
      auto& photoFile = largestSize->photo_;
      auto& localFile = photoFile->local_;
      auto& localPath = localFile->path_;
      FileInfo fileInfo;
      fileInfo.fileType = "image/jpeg";
      std::string id = photoFile->remote_->id_;
      fileInfo.fileId = id;
      if (!localPath.empty())
      {
        fileInfo.filePath = localPath;
        fileInfo.fileStatus = FileStatusDownloaded;
      }
      else
      {
        fileInfo.filePath = "[Photo]";
        fileInfo.fileStatus = FileStatusNotDownloaded;
      }

      p_FileInfo = ProtocolUtil::FileInfoToHex(fileInfo);
    }
    else
    {
      p_Text = "[Photo Error]";
    }
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageSticker::ID)
  {
    auto& messageSticker = static_cast<td::td_api::messageSticker&>(p_TdMessageContent);
    auto& sticker = messageSticker.sticker_;
    p_Text = sticker->emoji_;

    auto& stickerFile = sticker->sticker_;
    auto& localFile = stickerFile->local_;
    auto& localPath = localFile->path_;
    FileInfo fileInfo;
    // braids: the "braids=sticker" parameter marks the file as a sticker
    if (sticker->format_ && (sticker->format_->get_id() == td::td_api::stickerFormatWebp::ID))
    {
      fileInfo.fileType = "image/webp; braids=sticker";
    }
    else if (sticker->format_ && (sticker->format_->get_id() == td::td_api::stickerFormatWebm::ID))
    {
      fileInfo.fileType = "video/webm; braids=sticker";
    }
    else if (sticker->format_ && (sticker->format_->get_id() == td::td_api::stickerFormatTgs::ID))
    {
      fileInfo.fileType = "application/x-tgsticker; braids=sticker";
    }
    std::string id = stickerFile->remote_->id_;
    fileInfo.fileId = id;
    if (!localPath.empty())
    {
      fileInfo.filePath = localPath;
      fileInfo.fileStatus = FileStatusDownloaded;
    }
    else
    {
      fileInfo.filePath = "[Sticker]";
      fileInfo.fileStatus = FileStatusNotDownloaded;
    }

    p_FileInfo = ProtocolUtil::FileInfoToHex(fileInfo);
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageVideo::ID)
  {
    auto& messageVideo = static_cast<td::td_api::messageVideo&>(p_TdMessageContent);
    p_Text = GetText(std::move(messageVideo.caption_));
    auto& video = messageVideo.video_;
    auto& videoFile = video->video_;

    auto& localFile = videoFile->local_;
    auto& localPath = localFile->path_;
    FileInfo fileInfo;
    fileInfo.fileType = video->mime_type_;
    std::string id = videoFile->remote_->id_;
    fileInfo.fileId = id;
    if (!localPath.empty())
    {
      fileInfo.filePath = localPath;
      fileInfo.fileStatus = FileStatusDownloaded;
    }
    else
    {
      fileInfo.filePath = "[Video]";
      fileInfo.fileStatus = FileStatusNotDownloaded;
    }

    p_FileInfo = ProtocolUtil::FileInfoToHex(fileInfo);
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageVideoNote::ID)
  {
    auto& messageVideoNote = static_cast<td::td_api::messageVideoNote&>(p_TdMessageContent);
    auto& videoNote = messageVideoNote.video_note_;
    auto& videoFile = videoNote->video_;

    auto& localFile = videoFile->local_;
    auto& localPath = localFile->path_;
    FileInfo fileInfo;
    fileInfo.fileType = "video/mp4";
    std::string id = videoFile->remote_->id_;
    fileInfo.fileId = id;
    if (!localPath.empty())
    {
      fileInfo.filePath = localPath;
      fileInfo.fileStatus = FileStatusDownloaded;
    }
    else
    {
      fileInfo.filePath = "[VideoNote]";
      fileInfo.fileStatus = FileStatusNotDownloaded;
    }

    p_FileInfo = ProtocolUtil::FileInfoToHex(fileInfo);
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageVoiceNote::ID)
  {
    auto& messageVoiceNote = static_cast<td::td_api::messageVoiceNote&>(p_TdMessageContent);

    std::string id = messageVoiceNote.voice_note_->voice_->remote_->id_;
    std::string path = messageVoiceNote.voice_note_->voice_->local_->path_;
    p_Text = GetText(std::move(messageVoiceNote.caption_));
    FileInfo fileInfo;
    fileInfo.fileType = messageVoiceNote.voice_note_->mime_type_;
    fileInfo.fileId = id;
    if (!path.empty())
    {
      fileInfo.filePath = path;
      fileInfo.fileStatus = FileStatusDownloaded;
    }
    else
    {
      fileInfo.filePath = "[VoiceNote]";
      fileInfo.fileStatus = FileStatusNotDownloaded;
    }

    p_FileInfo = ProtocolUtil::FileInfoToHex(fileInfo);
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageChatJoinByLink::ID)
  {
    p_Text = "[Joined]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageChatAddMembers::ID)
  {
    auto& messageChatAddMembers = static_cast<td::td_api::messageChatAddMembers&>(p_TdMessageContent);
    auto ids = messageChatAddMembers.member_user_ids_;

    if ((ids.size() == 1) && (ids.at(0) == p_SenderId))
    {
      p_Text = "[Joined]";
    }
    else
    {
      std::string idsStr;
      for (auto& id : ids)
      {
        idsStr += (idsStr.empty() ? "" : ",") + GetContactName(id);
      }

      p_Text = "[Added " + idsStr + "]";
    }
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageChatDeleteMember::ID)
  {
    auto& messageChatDeleteMember = static_cast<td::td_api::messageChatDeleteMember&>(p_TdMessageContent);
    auto id = messageChatDeleteMember.user_id_;
    if (id == p_SenderId)
    {
      p_Text = "[Left]";
    }
    else
    {
      p_Text = "[Removed " + GetContactName(id) + "]";
    }
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageChatChangeTitle::ID)
  {
    auto& messageChatChangeTitle = static_cast<td::td_api::messageChatChangeTitle&>(p_TdMessageContent);
    auto title = messageChatChangeTitle.title_;
    p_Text = "[Changed group name to " + title + "]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageChatUpgradeFrom::ID)
  {
    p_Text = "[Created]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageBasicGroupChatCreate::ID)
  {
    p_Text = "[Created]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageChatSetTheme::ID)
  {
    p_Text = "[ChatSetTheme]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messagePinMessage::ID)
  {
    p_Text = "[PinMessage]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageChatSetMessageAutoDeleteTime::ID)
  {
    p_Text = "[ChatSetMessageAutoDeleteTime]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageExpiredPhoto::ID)
  {
    p_Text = "[Expired photo]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageExpiredVideo::ID)
  {
    p_Text = "[Expired video]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messageUnsupported::ID)
  {
    p_Text = "[UnsupportedByCurrentTdlibVersion]";
  }
  else if (p_TdMessageContent.get_id() == td::td_api::messagePoll::ID)
  {
    p_Text = ""; // braids: the poll itself, see TdPollToJson
  }
  else
  {
    p_Text = "[UnknownMessage " + std::to_string(p_TdMessageContent.get_id()) + "]";
  }
}

// braids: a poll as ChatMessage.poll, counted by Telegram (option ids are the
// indexes setPollAnswer takes)
std::string TgChat::Impl::TdPollToJson(td::td_api::poll& p_Poll)
{
  nlohmann::json options = nlohmann::json::array();
  nlohmann::json counts = nlohmann::json::object();
  nlohmann::json own = nlohmann::json::array();
  for (size_t i = 0; i < p_Poll.options_.size(); ++i)
  {
    const auto& option = p_Poll.options_[i];
    const std::string id = std::to_string(i);
    options.push_back(nlohmann::json{ { "id", id }, { "text", option->text_ ? option->text_->text_ : "" } });
    counts[id] = option->voter_count_;
    if (option->is_chosen_)
    {
      own.push_back(id);
    }
  }

  return nlohmann::json{ { "question", p_Poll.question_ ? p_Poll.question_->text_ : "" }, { "options", options },
                         { "multiple", p_Poll.allows_multiple_answers_ }, { "closed", p_Poll.is_closed_ },
                         { "anonymous", p_Poll.is_anonymous_ }, { "counts", counts }, { "own", own },
                         { "total", p_Poll.total_voter_count_ } }.dump();
}

void TgChat::Impl::TdMessageConvert(td::td_api::message& p_TdMessage, ChatMessage& p_ChatMessage)
{
  if (!p_TdMessage.content_) return;

  const int64_t senderId = GetSenderId(td::move_tl_object_as<td::td_api::MessageSender>(p_TdMessage.sender_id_));
  TdMessageContentConvert(*p_TdMessage.content_, senderId, p_ChatMessage.text, p_ChatMessage.fileInfo);
  if (p_TdMessage.content_->get_id() == td::td_api::messagePoll::ID)
  {
    auto& messagePoll = static_cast<td::td_api::messagePoll&>(*p_TdMessage.content_);
    if (messagePoll.poll_)
    {
      p_ChatMessage.poll = TdPollToJson(*messagePoll.poll_);
    }
  }

  p_ChatMessage.id = StrUtil::NumToHex(p_TdMessage.id_);
  p_ChatMessage.senderId = StrUtil::NumToHex(senderId);
  p_ChatMessage.isOutgoing = p_TdMessage.is_outgoing_;
  p_ChatMessage.timeSent = (((int64_t)p_TdMessage.date_) * 1000) + (std::hash<std::string>{ }(p_ChatMessage.id) % 256);
  p_ChatMessage.isEdited = (p_TdMessage.edit_date_ > 0);
  p_ChatMessage.isPinned = p_TdMessage.is_pinned_;

  if (p_TdMessage.reply_to_ && (p_TdMessage.reply_to_->get_id() == td::td_api::messageReplyToMessage::ID))
  {
    auto& reply_to_message = static_cast<const td::td_api::messageReplyToMessage&>(*p_TdMessage.reply_to_);
    p_ChatMessage.quotedId = StrUtil::NumToHex(reply_to_message.message_id_);
  }

  p_ChatMessage.hasMention = p_TdMessage.contains_unread_mention_;

  if (IsSelf(p_TdMessage.chat_id_))
  {
    p_ChatMessage.isRead = true;
  }
  else if (p_TdMessage.is_outgoing_)
  {
    p_ChatMessage.isRead = (p_TdMessage.id_ <= m_LastReadOutboxMessage[p_TdMessage.chat_id_]);
    if (!p_ChatMessage.isRead)
    {
      m_UnreadOutboxMessages[p_TdMessage.chat_id_].insert(p_TdMessage.id_);
    }
  }
  else
  {
    if (m_LastReadInboxMessage.count(p_TdMessage.chat_id_) > 0)
    {
      p_ChatMessage.isRead = (p_TdMessage.id_ <= m_LastReadInboxMessage[p_TdMessage.chat_id_]);
    }
    else
    {
      p_ChatMessage.isRead = !p_TdMessage.contains_unread_mention_;
    }

    if (!p_ChatMessage.isRead)
    {
      m_UnreadInboxMessages[p_TdMessage.chat_id_].insert(p_TdMessage.id_);
    }
  }

  if (p_TdMessage.interaction_info_)
  {
    GetMsgReactions(p_TdMessage.interaction_info_, p_ChatMessage.reactions);
  }
}

// Avatar of a chat (for a private chat, which has the user's id, the user's
// photo) or of a user without a chat: the small photo (with p_Full the big
// one), downloaded by tdlib into its file cache.
void TgChat::Impl::GetAvatar(const std::string& p_AvatarId, bool p_Full)
{
  const int64_t idNum = StrUtil::NumFromHex<int64_t>(p_AvatarId);
  auto get_chat = td::td_api::make_object<td::td_api::getChat>();
  get_chat->chat_id_ = idNum;
  SendQuery(std::move(get_chat), [this, p_AvatarId, idNum, p_Full](Object object)
  {
    if (object->get_id() == td::td_api::chat::ID)
    {
      auto tchat = td::move_tl_object_as<td::td_api::chat>(object);
      if (tchat->photo_ && tchat->photo_->small_)
      {
        DownloadAvatar(p_AvatarId, (p_Full && tchat->photo_->big_) ? tchat->photo_->big_ : tchat->photo_->small_, p_Full);
      }
      else
      {
        NotifyAvatar(p_AvatarId, "", p_Full);
      }

      return;
    }

    if (idNum <= 0)
    {
      NotifyAvatar(p_AvatarId, "", p_Full);
      return;
    }

    // a user without a private chat (e.g. a group member)
    auto get_user = td::td_api::make_object<td::td_api::getUser>();
    get_user->user_id_ = idNum;
    SendQuery(std::move(get_user), [this, p_AvatarId, p_Full](Object userObject)
    {
      if (userObject->get_id() != td::td_api::user::ID)
      {
        NotifyAvatar(p_AvatarId, "", p_Full);
        return;
      }

      auto user = td::move_tl_object_as<td::td_api::user>(userObject);
      if (user->profile_photo_ && user->profile_photo_->small_)
      {
        DownloadAvatar(p_AvatarId,
                       (p_Full && user->profile_photo_->big_) ? user->profile_photo_->big_ : user->profile_photo_->small_,
                       p_Full);
      }
      else
      {
        NotifyAvatar(p_AvatarId, "", p_Full);
      }
    });
  });
}

void TgChat::Impl::DownloadAvatar(const std::string& p_AvatarId, td::td_api::object_ptr<td::td_api::file>& p_File,
                                  bool p_Full)
{
  if (p_File->local_ && p_File->local_->is_downloading_completed_ && !p_File->local_->path_.empty())
  {
    NotifyAvatar(p_AvatarId, p_File->local_->path_, p_Full);
    return;
  }

  auto download_file = td::td_api::make_object<td::td_api::downloadFile>();
  download_file->file_id_ = p_File->id_;
  download_file->priority_ = p_Full ? 16 : 1; // small ones below message files, the viewer waits for full
  download_file->synchronous_ = true;
  SendQuery(std::move(download_file), [this, p_AvatarId, p_Full](Object object)
  {
    std::string path;
    if (object->get_id() == td::td_api::file::ID)
    {
      auto file = td::move_tl_object_as<td::td_api::file>(object);
      if (file->local_ && file->local_->is_downloading_completed_)
      {
        path = file->local_->path_;
      }
    }

    NotifyAvatar(p_AvatarId, path, p_Full);
  });
}

void TgChat::Impl::NotifyAvatar(const std::string& p_AvatarId, const std::string& p_FilePath, bool p_Full)
{
  std::shared_ptr<NewAvatarNotify> newAvatarNotify = std::make_shared<NewAvatarNotify>(m_ProfileId);
  newAvatarNotify->id = p_AvatarId;
  newAvatarNotify->filePath = p_FilePath;
  newAvatarNotify->full = p_Full;
  CallMessageHandler(newAvatarNotify);
}

// Joins by invite link (https://t.me/+…, t.me/joinchat/…, tg://join?invite=…)
// or public name (@name, https://t.me/name).
void TgChat::Impl::JoinChat(const std::string& p_Link)
{
  std::string link = p_Link;
  StrUtil::Trim(link);
  auto errorText = [](Object& object)
  {
    if (object->get_id() == td::td_api::error::ID)
    {
      return "Could not join: " + td::move_tl_object_as<td::td_api::error>(object)->message_;
    }

    return std::string("Could not join.");
  };

  if ((link.find("t.me/+") != std::string::npos) || (link.find("/joinchat/") != std::string::npos) ||
      (link.find("tg://join") != std::string::npos))
  {
    auto join = td::td_api::make_object<td::td_api::joinChatByInviteLink>();
    join->invite_link_ = link;
    SendQuery(std::move(join), [this, p_Link, errorText](Object object)
    {
      if (object->get_id() == td::td_api::chat::ID)
      {
        NotifyJoinChat(p_Link, true, td::move_tl_object_as<td::td_api::chat>(object)->id_, "");
      }
      else
      {
        const std::string error = errorText(object);
        const bool isRequestSent = (error.find("INVITE_REQUEST_SENT") != std::string::npos);
        NotifyJoinChat(p_Link, isRequestSent, 0, isRequestSent ? "" : error);
      }
    });
    return;
  }

  std::string username = link;
  for (const std::string& prefix : { std::string("https://"), std::string("http://"), std::string("t.me/"),
                                     std::string("telegram.me/"), std::string("@") })
  {
    if (username.rfind(prefix, 0) == 0) username = username.substr(prefix.size());
  }

  username = username.substr(0, username.find_first_of("/?"));
  if (username.empty() || (username.find_first_of(" .:") != std::string::npos))
  {
    NotifyJoinChat(p_Link, false, 0, "Not a Telegram invite link or public name (@name, https://t.me/…).");
    return;
  }

  auto search = td::td_api::make_object<td::td_api::searchPublicChat>();
  search->username_ = username;
  SendQuery(std::move(search), [this, p_Link, errorText](Object object)
  {
    if (object->get_id() != td::td_api::chat::ID)
    {
      NotifyJoinChat(p_Link, false, 0, errorText(object));
      return;
    }

    const int64_t chatId = td::move_tl_object_as<td::td_api::chat>(object)->id_;
    auto join = td::td_api::make_object<td::td_api::joinChat>();
    join->chat_id_ = chatId;
    SendQuery(std::move(join), [this, p_Link, chatId, errorText](Object joinObject)
    {
      if (joinObject->get_id() == td::td_api::ok::ID)
      {
        NotifyJoinChat(p_Link, true, chatId, "");
      }
      else
      {
        NotifyJoinChat(p_Link, false, 0, errorText(joinObject));
      }
    });
  });
}

void TgChat::Impl::NotifyJoinChat(const std::string& p_Link, bool p_Success, int64_t p_ChatId,
                                  const std::string& p_Error)
{
  std::shared_ptr<JoinChatNotify> joinChatNotify = std::make_shared<JoinChatNotify>(m_ProfileId);
  joinChatNotify->link = p_Link;
  joinChatNotify->success = p_Success;
  joinChatNotify->chatId = (p_Success && (p_ChatId != 0)) ? StrUtil::NumToHex(p_ChatId) : "";
  joinChatNotify->error = p_Error;
  CallMessageHandler(joinChatNotify);
}

// braids: a basic group with the given members (user ids as in contacts)
void TgChat::Impl::CreateGroup(const std::string& p_Name, const std::vector<std::string>& p_UserIds)
{
  auto create = td::td_api::make_object<td::td_api::createNewBasicGroupChat>();
  for (const std::string& userId : p_UserIds)
  {
    create->user_ids_.push_back(StrUtil::NumFromHex<int64_t>(userId));
  }

  create->title_ = p_Name;
  const std::string name = p_Name;
  SendQuery(std::move(create), [this, name](Object object)
  {
    std::shared_ptr<CreateGroupNotify> createGroupNotify = std::make_shared<CreateGroupNotify>(m_ProfileId);
    createGroupNotify->name = name;
    if (object->get_id() == td::td_api::createdBasicGroupChat::ID)
    {
      createGroupNotify->success = true;
      createGroupNotify->chatId =
        StrUtil::NumToHex(td::move_tl_object_as<td::td_api::createdBasicGroupChat>(object)->chat_id_);
    }
    else
    {
      createGroupNotify->error = (object->get_id() == td::td_api::error::ID)
        ? "Could not create the group: " + td::move_tl_object_as<td::td_api::error>(object)->message_
        : std::string("Could not create the group.");
    }

    CallMessageHandler(createGroupNotify);
  });
}

// braids: the members, whether self may add people, and whom it may remove
void TgChat::Impl::GetGroupMembers(const std::string& p_ChatId)
{
  const int64_t chatId = StrUtil::NumFromHex<int64_t>(p_ChatId);
  auto search = td::td_api::make_object<td::td_api::searchChatMembers>(
    chatId, "" /*query*/, 200 /*limit*/, nullptr /*filter*/);
  SendQuery(std::move(search), [this, p_ChatId, chatId](Object object)
  {
    if (object->get_id() != td::td_api::chatMembers::ID) return;

    // shared: std::function needs copyable captures
    std::shared_ptr<td::td_api::chatMembers> chatMembers(
      td::move_tl_object_as<td::td_api::chatMembers>(object).release());
    auto get_chat = td::td_api::make_object<td::td_api::getChat>(chatId);
    SendQuery(std::move(get_chat), [this, p_ChatId, chatId, chatMembers](Object chatObject)
    {
      bool isBasicGroup = false;
      bool membersCanAdd = false;
      if (chatObject->get_id() == td::td_api::chat::ID)
      {
        auto chat = td::move_tl_object_as<td::td_api::chat>(chatObject);
        isBasicGroup = chat->type_ && (chat->type_->get_id() == td::td_api::chatTypeBasicGroup::ID);
        membersCanAdd = chat->permissions_ && chat->permissions_->can_invite_users_;
      }

      auto get_self = td::td_api::make_object<td::td_api::getChatMember>(
        chatId, td::td_api::make_object<td::td_api::messageSenderUser>(m_SelfUserId));
      SendQuery(std::move(get_self),
                [this, p_ChatId, chatMembers, isBasicGroup, membersCanAdd](Object selfObject)
      {
        bool isCreator = false;
        bool isMember = false;
        bool canRestrict = false;
        bool canAdd = false;
        if (selfObject->get_id() == td::td_api::chatMember::ID)
        {
          auto self = td::move_tl_object_as<td::td_api::chatMember>(selfObject);
          const int32_t statusId = self->status_ ? self->status_->get_id() : 0;
          if (statusId == td::td_api::chatMemberStatusCreator::ID)
          {
            isCreator = isMember = canAdd = true;
          }
          else if (statusId == td::td_api::chatMemberStatusAdministrator::ID)
          {
            isMember = true;
            auto admin = static_cast<td::td_api::chatMemberStatusAdministrator*>(self->status_.get());
            canRestrict = admin->rights_ && admin->rights_->can_restrict_members_;
            canAdd = membersCanAdd || (admin->rights_ && admin->rights_->can_invite_users_);
          }
          else if (statusId == td::td_api::chatMemberStatusMember::ID)
          {
            isMember = true;
            canAdd = membersCanAdd;
          }
          else if (statusId == td::td_api::chatMemberStatusRestricted::ID)
          {
            auto restricted = static_cast<td::td_api::chatMemberStatusRestricted*>(self->status_.get());
            canAdd = restricted->is_member_ && membersCanAdd && restricted->permissions_ &&
              restricted->permissions_->can_invite_users_;
          }
        }

        auto notify = std::make_shared<NewGroupMembersNotify>(m_ProfileId);
        notify->chatId = p_ChatId;
        notify->canAdd = canAdd;
        for (auto& member : chatMembers->members_)
        {
          if (member->member_id_->get_id() != td::td_api::messageSenderUser::ID) continue;

          const int64_t userId = static_cast<td::td_api::messageSenderUser*>(member->member_id_.get())->user_id_;
          ContactInfo ci;
          ci.id = StrUtil::NumToHex(userId);
          ci.name = GetContactName(userId);
          notify->contactInfos.push_back(ci);

          if (userId == m_SelfUserId) continue;

          const int32_t statusId = member->status_ ? member->status_->get_id() : 0;
          const bool isOwner = (statusId == td::td_api::chatMemberStatusCreator::ID);
          // other admins only by the owner, or who made them admins
          const bool isLockedAdmin = (statusId == td::td_api::chatMemberStatusAdministrator::ID) &&
            !static_cast<td::td_api::chatMemberStatusAdministrator*>(member->status_.get())->can_be_edited_;
          const bool isAddedBySelf = isBasicGroup && isMember && (member->inviter_user_id_ == m_SelfUserId);
          if (!isOwner && (isCreator || (!isLockedAdmin && (canRestrict || isAddedBySelf))))
          {
            notify->canRemove.push_back(ci.id);
          }
        }

        CallMessageHandler(notify);
      });
    });
  });
}

// braids: adds people one by one (works for small and large groups), or
// removes them without banning them. One answer once all are done.
void TgChat::Impl::EditMembers(const std::string& p_ChatId, const std::vector<std::string>& p_UserIds, bool p_Remove)
{
  struct Progress
  {
    size_t left = 0;
    size_t done = 0;
    std::vector<std::string> errors;
  };

  const int64_t chatId = StrUtil::NumFromHex<int64_t>(p_ChatId);
  std::shared_ptr<Progress> progress = std::make_shared<Progress>();
  progress->left = p_UserIds.size();
  for (const std::string& userIdStr : p_UserIds)
  {
    const int64_t userId = StrUtil::NumFromHex<int64_t>(userIdStr);
    td::td_api::object_ptr<td::td_api::Function> query;
    if (p_Remove)
    {
      query = td::td_api::make_object<td::td_api::setChatMemberStatus>(
        chatId, td::td_api::make_object<td::td_api::messageSenderUser>(userId),
        td::td_api::make_object<td::td_api::chatMemberStatusLeft>());
    }
    else
    {
      // no earlier messages are forwarded to the new member
      query = td::td_api::make_object<td::td_api::addChatMember>(chatId, userId, 0 /*forward_limit*/);
    }

    SendQuery(std::move(query), [this, progress, p_ChatId, p_UserIds, p_Remove, userId](Object object)
    {
      const std::string name = GetContactName(userId);
      if (object->get_id() == td::td_api::error::ID)
      {
        const std::string message = td::move_tl_object_as<td::td_api::error>(object)->message_;
        progress->errors.push_back("Could not " + std::string(p_Remove ? "remove " : "add ") + name + ": " + message);
      }
      else if ((object->get_id() == td::td_api::failedToAddMembers::ID) &&
               !td::move_tl_object_as<td::td_api::failedToAddMembers>(object)->failed_to_add_members_.empty())
      {
        progress->errors.push_back(name + " can only be invited with the group's link (their privacy settings).");
      }
      else
      {
        ++progress->done;
      }

      if (--progress->left > 0) return;

      std::shared_ptr<EditMembersNotify> notify = std::make_shared<EditMembersNotify>(m_ProfileId);
      notify->chatId = p_ChatId;
      notify->userIds = p_UserIds;
      notify->remove = p_Remove;
      notify->success = progress->errors.empty();
      notify->error = StrUtil::Join(progress->errors, " ");
      CallMessageHandler(notify);
      if (progress->done > 0)
      {
        GetGroupMembers(p_ChatId);
      }
    });
  }
}

// Description of a group / channel, or the bio of a user (for a private or
// secret chat, the other user's).
void TgChat::Impl::GetDescription(const std::string& p_DescId)
{
  const int64_t idNum = StrUtil::NumFromHex<int64_t>(p_DescId);
  auto get_chat = td::td_api::make_object<td::td_api::getChat>();
  get_chat->chat_id_ = idNum;
  SendQuery(std::move(get_chat), [this, p_DescId, idNum](Object object)
  {
    if (object->get_id() != td::td_api::chat::ID)
    {
      // a user without a private chat (e.g. a group member)
      if (idNum > 0)
      {
        GetUserDescription(p_DescId, idNum);
      }
      else
      {
        NotifyDescription(p_DescId, "");
      }

      return;
    }

    auto tchat = td::move_tl_object_as<td::td_api::chat>(object);
    if (!tchat->type_)
    {
      NotifyDescription(p_DescId, "");
      return;
    }

    switch (tchat->type_->get_id())
    {
      case td::td_api::chatTypePrivate::ID:
        GetUserDescription(p_DescId, static_cast<td::td_api::chatTypePrivate&>(*tchat->type_).user_id_);
        break;

      case td::td_api::chatTypeSecret::ID:
        GetUserDescription(p_DescId, static_cast<td::td_api::chatTypeSecret&>(*tchat->type_).user_id_);
        break;

      case td::td_api::chatTypeBasicGroup::ID:
        {
          auto get_info = td::td_api::make_object<td::td_api::getBasicGroupFullInfo>();
          get_info->basic_group_id_ = static_cast<td::td_api::chatTypeBasicGroup&>(*tchat->type_).basic_group_id_;
          SendQuery(std::move(get_info), [this, p_DescId](Object infoObject)
        {
          std::string description;
          if (infoObject->get_id() == td::td_api::basicGroupFullInfo::ID)
          {
            description = td::move_tl_object_as<td::td_api::basicGroupFullInfo>(infoObject)->description_;
          }

          NotifyDescription(p_DescId, description);
        });
        }
        break;

      case td::td_api::chatTypeSupergroup::ID:
        {
          auto get_info = td::td_api::make_object<td::td_api::getSupergroupFullInfo>();
          get_info->supergroup_id_ = static_cast<td::td_api::chatTypeSupergroup&>(*tchat->type_).supergroup_id_;
          SendQuery(std::move(get_info), [this, p_DescId](Object infoObject)
        {
          std::string description;
          if (infoObject->get_id() == td::td_api::supergroupFullInfo::ID)
          {
            description = td::move_tl_object_as<td::td_api::supergroupFullInfo>(infoObject)->description_;
          }

          NotifyDescription(p_DescId, description);
        });
        }
        break;

      default:
        NotifyDescription(p_DescId, "");
        break;
    }
  });
}

void TgChat::Impl::GetUserDescription(const std::string& p_DescId, int64_t p_UserId)
{
  auto get_info = td::td_api::make_object<td::td_api::getUserFullInfo>();
  get_info->user_id_ = p_UserId;
  SendQuery(std::move(get_info), [this, p_DescId](Object object)
  {
    std::string bio;
    if (object->get_id() == td::td_api::userFullInfo::ID)
    {
      auto info = td::move_tl_object_as<td::td_api::userFullInfo>(object);
      if (info->bio_)
      {
        bio = info->bio_->text_;
      }
    }

    NotifyDescription(p_DescId, bio);
  });
}

void TgChat::Impl::NotifyDescription(const std::string& p_DescId, const std::string& p_Description)
{
  std::shared_ptr<NewDescriptionNotify> newDescriptionNotify = std::make_shared<NewDescriptionNotify>(m_ProfileId);
  newDescriptionNotify->id = p_DescId;
  newDescriptionNotify->description = p_Description;
  CallMessageHandler(newDescriptionNotify);
}

void TgChat::Impl::DownloadFile(std::string p_ChatId, std::string p_MsgId, std::string p_FileId,
                                std::string p_DownloadId,
                                DownloadFileAction p_DownloadFileAction)
{
  LOG_DEBUG("download file %s %s", p_FileId.c_str(), p_DownloadId.c_str());
  try
  {
    auto download_file = td::td_api::make_object<td::td_api::downloadFile>();
    download_file->file_id_ = StrUtil::NumFromHex<std::int32_t>(p_DownloadId);
    download_file->priority_ = 32;
    download_file->synchronous_ = true;
    SendQuery(std::move(download_file),
              [this, p_ChatId, p_MsgId, p_FileId, p_DownloadFileAction](Object object)
    {
      if (object->get_id() == td::td_api::error::ID) return;

      if (object->get_id() == td::td_api::file::ID)
      {
        auto file_ = td::move_tl_object_as<td::td_api::file>(object);
        std::string path = file_->local_->path_;

        FileInfo fileInfo;
        fileInfo.fileStatus = FileStatusDownloaded;
        fileInfo.filePath = path;
        fileInfo.fileId = p_FileId;

        std::shared_ptr<NewMessageFileNotify> newMessageFileNotify =
          std::make_shared<NewMessageFileNotify>(m_ProfileId);
        newMessageFileNotify->chatId = std::string(p_ChatId);
        newMessageFileNotify->msgId = std::string(p_MsgId);
        newMessageFileNotify->fileInfo = ProtocolUtil::FileInfoToHex(fileInfo);
        newMessageFileNotify->downloadFileAction = p_DownloadFileAction;

        CallMessageHandler(newMessageFileNotify);
      }
    });
  }
  catch (...)
  {
  }
}

void TgChat::Impl::RequestSponsoredMessagesIfNeeded()
{
  if (m_ChatTypes[m_CurrentChat] != ChatSuperGroupChannel) return;

#ifdef SIMULATED_SPONSORED_MESSAGES
  const int64_t intervalTime = 10 * 1000; // 10 sec
#else
  const int64_t intervalTime = 5 * 60 * 1000; // 5 min
#endif
  static std::map<int64_t, int64_t> lastTime;
  const int64_t nowTime = TimeUtil::GetCurrentTimeMSec();

  if ((nowTime - lastTime[m_CurrentChat]) >= intervalTime)
  {
    lastTime[m_CurrentChat] = nowTime;
    std::shared_ptr<DeferGetSponsoredMessagesRequest> deferGetSponsoredMessagesRequest =
      std::make_shared<DeferGetSponsoredMessagesRequest>();
    deferGetSponsoredMessagesRequest->chatId = StrUtil::NumToHex(m_CurrentChat);
    SendRequest(deferGetSponsoredMessagesRequest);
  }
}

void TgChat::Impl::GetSponsoredMessages(const std::string& p_ChatId)
{
  LOG_DEBUG("get sponsored messages %s", p_ChatId.c_str());

  // delete previous sponsored message(s) for this chat
  for (auto it =
         m_SponsoredMessageIds[p_ChatId].begin(); it != m_SponsoredMessageIds[p_ChatId].end();
       /* incremented in loop */)
  {
    const std::string msgId = *it;
    std::shared_ptr<DeleteMessageNotify> deleteMessageNotify = std::make_shared<DeleteMessageNotify>(m_ProfileId);
    deleteMessageNotify->success = true;
    deleteMessageNotify->chatId = p_ChatId;
    deleteMessageNotify->msgId = msgId;
    CallMessageHandler(deleteMessageNotify);
    it = m_SponsoredMessageIds[p_ChatId].erase(it);
  }

#ifdef SIMULATED_SPONSORED_MESSAGES
  // fake/simulated sponsored messages for dev/testing
  static int64_t sponsoredMessageId = 0;
  std::vector<ChatMessage> chatMessages;
  int num = 1 + (rand() % 2);
  for (int i = 0; i < num; ++i)
  {
    ++sponsoredMessageId;

    ChatMessage chatMessage;
    chatMessage.id = StrUtil::NumAddPrefix(StrUtil::NumToHex(sponsoredMessageId), m_SponsoredMessageMsgIdPrefix);
    chatMessage.timeSent = std::numeric_limits<int64_t>::max();
    chatMessage.isOutgoing = false;
    if ((sponsoredMessageId % 3) == 0)
    {
      chatMessage.text = "This is a long sponsored message. In fact, it has the maximum length "
        "allowed on the platform – 160 characters\xF0\x9F\x98\xAC\xF0\x9F\x98\xAC. It's "
        "promoting a bot with a start parameter."
        "\n[https://t.me/QuizBot?start=GreatMinds]";
      chatMessage.senderId = "393833303030323332";
    }
    else if ((sponsoredMessageId % 3) == 1)
    {
      chatMessage.text = "This is a regular sponsored message, it is promoting a channel."
        "\n[https://t.me/c/1001997501]";
      chatMessage.senderId = "2D31303031303031393937353031";
    }
    else if ((sponsoredMessageId % 3) == 2)
    {
      chatMessage.text = "This sponsored message is promoting a particular post in a channel."
        "\n[https://t.me/c/1006503122/172]";
      chatMessage.senderId = "2D31303031303036353033313232";
    }

    chatMessage.link = chatMessage.senderId;
    chatMessages.push_back(chatMessage);
    m_SponsoredMessageIds[p_ChatId].insert(chatMessage.id);
    LOG_DEBUG("new sponsored message %s (%d)", chatMessage.id.c_str(), sponsoredMessageId);

    // request chat type for senders
    const std::vector<std::string> chatIds = { chatMessage.senderId };
    std::shared_ptr<DeferGetChatDetailsRequest> deferGetChatDetailsRequest =
      std::make_shared<DeferGetChatDetailsRequest>();
    deferGetChatDetailsRequest->isGetTypeOnly = true;
    deferGetChatDetailsRequest->chatIds = chatIds;
    SendRequest(deferGetChatDetailsRequest);
  }

  std::shared_ptr<NewMessagesNotify> newMessagesNotify = std::make_shared<NewMessagesNotify>(m_ProfileId);
  newMessagesNotify->success = true;
  newMessagesNotify->chatId = p_ChatId;
  newMessagesNotify->chatMessages = chatMessages;
  newMessagesNotify->fromMsgId = "";
  newMessagesNotify->cached = true; // do not cache sponsored messages
  newMessagesNotify->sequence = false;
  CallMessageHandler(newMessagesNotify);
#else
  // sponsored messages from telegram
  const int64_t chatId = StrUtil::NumFromHex<int64_t>(p_ChatId);
  SendQuery(td::td_api::make_object<td::td_api::getChatSponsoredMessages>(chatId),
            [this, p_ChatId, chatId](Object object)
  {
    if (object->get_id() == td::td_api::error::ID) return;

    auto sponsoredMessages = td::move_tl_object_as<td::td_api::sponsoredMessages>(object);

    std::vector<ChatMessage> chatMessages;
    for (auto it = sponsoredMessages->messages_.begin(); it != sponsoredMessages->messages_.end(); ++it)
    {
      auto sponsoredMessage = td::move_tl_object_as<td::td_api::sponsoredMessage>(*it);

      const int64_t sponsoredMessageId = sponsoredMessage->message_id_;

      ChatMessage chatMessage;
      TdMessageContentConvert(*sponsoredMessage->content_, chatId, chatMessage.text, chatMessage.fileInfo);

      chatMessage.id = StrUtil::NumAddPrefix(StrUtil::NumToHex(sponsoredMessageId), m_SponsoredMessageMsgIdPrefix);
      chatMessage.timeSent = std::numeric_limits<int64_t>::max();
      chatMessage.isOutgoing = false;

      const std::string contactName = sponsoredMessage->title_;
      const int64_t contactId = GetDummyUserId(contactName);
      chatMessage.senderId = StrUtil::NumToHex(contactId);

      td::td_api::object_ptr<td::td_api::InternalLinkType> link;
      std::string url = sponsoredMessage->sponsor_->url_;
      if (!url.empty())
      {
        chatMessage.text += "\n" + url + "";
      }

      chatMessages.push_back(chatMessage);
      m_SponsoredMessageIds[p_ChatId].insert(chatMessage.id);
      LOG_DEBUG("new sponsored message %s (%lld)", chatMessage.id.c_str(), sponsoredMessageId);

      // provide info for sender
      ContactInfo contactInfo;
      contactInfo.id = StrUtil::NumToHex(contactId);
      contactInfo.name = contactName;
      contactInfo.isSelf = IsSelf(contactId);
      m_ContactInfos[contactId] = contactInfo;

      std::vector<ContactInfo> contactInfos;
      contactInfos.push_back(contactInfo);

      std::shared_ptr<NewContactsNotify> newContactsNotify =
        std::make_shared<NewContactsNotify>(m_ProfileId);
      newContactsNotify->contactInfos = contactInfos;
      CallMessageHandler(newContactsNotify);
    }

    std::shared_ptr<NewMessagesNotify> newMessagesNotify = std::make_shared<NewMessagesNotify>(m_ProfileId);
    newMessagesNotify->success = true;
    newMessagesNotify->chatId = p_ChatId;
    newMessagesNotify->chatMessages = chatMessages;
    newMessagesNotify->fromMsgId = "";
    newMessagesNotify->cached = true; // do not cache sponsored messages
    newMessagesNotify->sequence = false;
    CallMessageHandler(newMessagesNotify);
  });
#endif
}

void TgChat::Impl::ViewSponsoredMessage(const std::string& p_ChatId, const std::string& p_MsgId)
{
  if (!m_SponsoredMessageIds[p_ChatId].count(p_MsgId)) return;

  const int64_t msgId = StrUtil::NumFromHex<std::int64_t>(p_MsgId);
  LOG_DEBUG("view sponsored message %s (%lld)", p_MsgId.c_str(), msgId);

#ifdef SIMULATED_SPONSORED_MESSAGES
  // fake/simulated sponsored messages for dev/testing
#else
  // sponsored messages from telegram
  const int64_t chatId = StrUtil::NumFromHex<int64_t>(p_ChatId);
  const std::vector<std::int64_t> msgIds = { msgId };
  auto view_messages = td::td_api::make_object<td::td_api::viewMessages>();
  view_messages->chat_id_ = chatId;
  view_messages->message_ids_ = msgIds;
  view_messages->force_read_ = true;
  view_messages->source_ = td::td_api::make_object<td::td_api::messageSourceChatHistory>();

  SendQuery(std::move(view_messages), [msgId](Object object)
  {
    if (object->get_id() == td::td_api::error::ID)
    {
      auto error = td::td_api::move_object_as<td::td_api::error>(object);
      LOG_WARNING("view sponsored message failed %lld code %d (%s)", msgId, error->code_, error->message_.c_str());
    }
    else
    {
      LOG_TRACE("view sponsored message ok %lld", msgId);
    }
  });
#endif
}

bool TgChat::Impl::IsSponsoredMessageId(const std::string& p_MsgId)
{
  return StrUtil::NumHasPrefix(p_MsgId, m_SponsoredMessageMsgIdPrefix);
}

bool TgChat::Impl::IsGroup(int64_t p_UserId)
{
  return (p_UserId < 0);
}

bool TgChat::Impl::IsSelf(int64_t p_UserId)
{
  return (p_UserId == m_SelfUserId);
}

std::string TgChat::Impl::GetContactName(int64_t p_UserId)
{
  auto it = m_ContactInfos.find(p_UserId);
  if (it != m_ContactInfos.end())
  {
    return it->second.name;
  }
  else
  {
    return std::to_string(p_UserId);
  }
}

void TgChat::Impl::GetChatHistory(int64_t p_ChatId, int64_t p_FromMsgId, int32_t p_Offset, int32_t p_Limit,
                                  bool p_Sequence)
{
  // *INDENT-OFF*
  Status::Set(m_ProfileId, Status::FlagFetching);
  SendQuery(td::td_api::make_object<td::td_api::getChatHistory>(p_ChatId, p_FromMsgId, p_Offset,
                                                                p_Limit, false),
  [this, p_ChatId, p_FromMsgId, p_Offset, p_Sequence](Object object)
  {
    Status::Clear(m_ProfileId, Status::FlagFetching);

    if (object->get_id() == td::td_api::error::ID) return;

    auto messages = td::move_tl_object_as<td::td_api::messages>(object);

    std::vector<ChatMessage> chatMessages;
    for (auto it = messages->messages_.begin(); it != messages->messages_.end(); ++it)
    {
      auto message = td::move_tl_object_as<td::td_api::message>(*it);
      ChatMessage chatMessage;
      TdMessageConvert(*message, chatMessage);
      chatMessages.push_back(chatMessage);
    }

    std::shared_ptr<NewMessagesNotify> newMessagesNotify =
      std::make_shared<NewMessagesNotify>(m_ProfileId);
    newMessagesNotify->success = true;
    newMessagesNotify->chatId = StrUtil::NumToHex(p_ChatId);
    newMessagesNotify->chatMessages = chatMessages;
    newMessagesNotify->fromMsgId = ((p_FromMsgId != 0) && (p_Offset == 0)) ? StrUtil::NumToHex(p_FromMsgId) : "";
    newMessagesNotify->sequence = p_Sequence;
    CallMessageHandler(newMessagesNotify);
  });
  // *INDENT-ON*
}

td::td_api::object_ptr<td::td_api::formattedText> TgChat::Impl::GetFormattedText(const std::string& p_Text)
{
  td::td_api::object_ptr<td::td_api::formattedText> formatted_text;

  static const bool markdownEnabled = (m_Config.Get("markdown_enabled") == "1");
  static const int32_t markdownVersion = (m_Config.Get("markdown_version") == "1") ? 1 : 2;
  if (markdownEnabled)
  {
    const std::string text = StrUtil::EscapeRawUrls(p_Text);

    auto textParseMarkdown =
      td::td_api::make_object<td::td_api::textParseModeMarkdown>(markdownVersion);
    auto parseTextEntities =
      td::td_api::make_object<td::td_api::parseTextEntities>(text,
                                                             std::move(textParseMarkdown));
    td::Client::Request parseRequest{ 1, std::move(parseTextEntities) };
    auto parseResponse = td::Client::execute(std::move(parseRequest));
    if (parseResponse.object->get_id() == td::td_api::formattedText::ID)
    {
      formatted_text =
        td::td_api::move_object_as<td::td_api::formattedText>(parseResponse.object);
    }
  }

  if (!formatted_text)
  {
    formatted_text = td::td_api::make_object<td::td_api::formattedText>();
    formatted_text->text_ = p_Text;
  }

  return formatted_text;
}

td::td_api::object_ptr<td::td_api::inputMessageText> TgChat::Impl::GetMessageText(const std::string& p_Text)
{
  auto message_content = td::td_api::make_object<td::td_api::inputMessageText>();

  static const bool linkSendPreview = AppConfig::GetBool("link_send_preview");
  auto link_preview_options = td::td_api::make_object<td::td_api::linkPreviewOptions>();
  link_preview_options->is_disabled_ = !linkSendPreview;
  message_content->link_preview_options_ = std::move(link_preview_options);

  message_content->text_ = GetFormattedText(p_Text);
  return message_content;
}

std::string TgChat::Impl::ConvertMarkdownV2ToV1(const std::string& p_Str)
{
  auto ReplaceV2Markup = [](const std::string& p_Text) -> std::string
  {
    std::string text = p_Text;
    StrUtil::ReplaceString(text, "**", "*");
    StrUtil::ReplaceString(text, "__", "_");
    StrUtil::ReplaceString(text, "~~", "~");
    return text;
  };

  std::string rv;
  std::string str = p_Str;
  std::regex rg("(http|https):\\/\\/([^\\s]+)");
  std::smatch sm;
  while (regex_search(str, sm, rg))
  {
    rv += ReplaceV2Markup(sm.prefix().str()); // text non-match
    rv += sm.str(); // url match
    str = sm.suffix().str();
  }

  rv += ReplaceV2Markup(str); // text non-match
  return rv;
}

void TgChat::Impl::ShowReauthRequired(const std::string& p_PhoneNumber)
{
  SetProtocolUiControl(true);
  if (!m_AuthHandler)
  {
    std::cout << "\n";
  }

  AuthUtil::ShowInfo(m_AuthHandler, "Telegram reauthentication for " + p_PhoneNumber + " required.");
}

void TgChat::Impl::SetProtocolUiControl(bool p_IsTakeControl)
{
  if (m_AuthHandler) return; // auth steps go through the auth handler, not the terminal

  LOG_TRACE("set protocol ui control %d", p_IsTakeControl);
  std::shared_ptr<ProtocolUiControlNotify> protocolUiControlNotify =
    std::make_shared<ProtocolUiControlNotify>(m_ProfileId);
  protocolUiControlNotify->isTakeControl = p_IsTakeControl;
  CallMessageHandler(protocolUiControlNotify);

  // if attempting to take control, but failed to do so, keep retrying
  while (p_IsTakeControl && !protocolUiControlNotify->isTakeControl)
  {
    TimeUtil::Sleep(0.500);
    LOG_TRACE("set protocol ui control retry");
    protocolUiControlNotify->isTakeControl = p_IsTakeControl;
    CallMessageHandler(protocolUiControlNotify);
  }

  TimeUtil::Sleep(0.100); // wait more than GetKey timeout
}

std::string TgChat::Impl::GetProfilePhoneNumber()
{
  std::vector<std::string> profileInfo = StrUtil::Split(m_ProfileId, '_');
  if (profileInfo.size() == 2)
  {
    return profileInfo.at(1);
  }

  return "";
}

void TgChat::Impl::GetMsgReactions(td::td_api::object_ptr<td::td_api::messageInteractionInfo>& p_InteractionInfo,
                                   Reactions& p_Reactions)
{
  p_Reactions.needConsolidationWithCache = true;
  p_Reactions.replaceCount = true;
  // Telegram sends the current state: who reacted (at most three recent
  // senders per emoji, none in big groups) replaces what was cached
  p_Reactions.replaceSenders = true;
  auto messageReactions = td::move_tl_object_as<td::td_api::messageReactions>(p_InteractionInfo->reactions_);
  if (messageReactions)
  {
    for (auto it = messageReactions->reactions_.begin(); it != messageReactions->reactions_.end(); ++it)
    {
      auto messageReaction = td::move_tl_object_as<td::td_api::messageReaction>(*it);
      if (messageReaction->type_->get_id() != td::td_api::reactionTypeEmoji::ID) continue;

      auto reactionTypeEmoji = td::move_tl_object_as<td::td_api::reactionTypeEmoji>(messageReaction->type_);
      if (reactionTypeEmoji)
      {
        p_Reactions.emojiCounts[reactionTypeEmoji->emoji_] = messageReaction->total_count_;

        const int64_t usedSenderId =
          GetSenderId(td::move_tl_object_as<td::td_api::MessageSender>(messageReaction->used_sender_id_));
        if (IsSelf(usedSenderId))
        {
          p_Reactions.senderEmojis[s_ReactionsSelfId] = reactionTypeEmoji->emoji_;
        }

        // the recent senders by name in the reaction's tooltip (#48)
        for (auto sit = messageReaction->recent_sender_ids_.begin();
             sit != messageReaction->recent_sender_ids_.end(); ++sit)
        {
          const int64_t senderId = GetSenderId(td::move_tl_object_as<td::td_api::MessageSender>(*sit));
          if (senderId == 0) continue;

          if (IsSelf(senderId))
          {
            p_Reactions.senderEmojis[s_ReactionsSelfId] = reactionTypeEmoji->emoji_;
          }
          else
          {
            p_Reactions.senderEmojis[StrUtil::NumToHex(senderId)] = reactionTypeEmoji->emoji_;
          }
        }
      }
    }
  }
}

void TgChat::Impl::GetReactionsEmojis(td::td_api::object_ptr<td::td_api::availableReactions>& p_AvailableReactions,
                                      std::set<std::string>& p_Emojis)
{
  auto ReactionsArrayToEmojiSet =
    [](td::td_api::array<td::td_api::object_ptr<td::td_api::availableReaction>>& p_ReactionsArray,
       std::set<std::string>& p_EmojiSet)
  {
    for (auto it = p_ReactionsArray.begin(); it != p_ReactionsArray.end(); ++it)
    {
      if ((*it)->type_->get_id() != td::td_api::reactionTypeEmoji::ID) continue;

      auto reactionTypeEmoji = td::move_tl_object_as<td::td_api::reactionTypeEmoji>((*it)->type_);
      if (reactionTypeEmoji)
      {
        p_EmojiSet.insert(reactionTypeEmoji->emoji_);
      }
    }
  };

  p_Emojis.clear();
  ReactionsArrayToEmojiSet(p_AvailableReactions->top_reactions_, p_Emojis);
  ReactionsArrayToEmojiSet(p_AvailableReactions->recent_reactions_, p_Emojis);
  ReactionsArrayToEmojiSet(p_AvailableReactions->popular_reactions_, p_Emojis);
}

int64_t TgChat::Impl::GetDummyUserId(const std::string& p_Name)
{
  uint64_t id = static_cast<uint64_t>(std::hash<std::string>{ }(p_Name)) & 0x00ffffffffffffff;
  id |= (1ll << 60); // tdlib userid use int53, set bit to ensure no clash
  return id;
}

void TgChat::Impl::UpdateLastReadOutboxMessage(int64_t p_ChatId, int64_t p_LastReadMsgId)
{
  m_LastReadOutboxMessage[p_ChatId] = p_LastReadMsgId;

  std::set<int64_t>& unreadMessages = m_UnreadOutboxMessages[p_ChatId];
  if (!unreadMessages.empty())
  {
    for (auto it = unreadMessages.begin(); it != unreadMessages.end(); /* inc in loop */)
    {
      if (*it <= p_LastReadMsgId)
      {
        std::shared_ptr<NewMessageStatusNotify> newMessageStatusNotify =
          std::make_shared<NewMessageStatusNotify>(m_ProfileId);
        newMessageStatusNotify->chatId = StrUtil::NumToHex(p_ChatId);
        newMessageStatusNotify->msgId = StrUtil::NumToHex(*it);
        newMessageStatusNotify->isRead = true;
        CallMessageHandler(newMessageStatusNotify);

        it = unreadMessages.erase(it);
      }
      else
      {
        it = std::next(it);
      }
    }
  }
}

void TgChat::Impl::UpdateLastReadInboxMessage(int64_t p_ChatId, int64_t p_LastReadMsgId)
{
  m_LastReadInboxMessage[p_ChatId] = p_LastReadMsgId;

  std::set<int64_t>& unreadMessages = m_UnreadInboxMessages[p_ChatId];
  if (!unreadMessages.empty())
  {
    for (auto it = unreadMessages.begin(); it != unreadMessages.end(); /* inc in loop */)
    {
      if (*it <= p_LastReadMsgId)
      {
        std::shared_ptr<NewMessageStatusNotify> newMessageStatusNotify =
          std::make_shared<NewMessageStatusNotify>(m_ProfileId);
        newMessageStatusNotify->chatId = StrUtil::NumToHex(p_ChatId);
        newMessageStatusNotify->msgId = StrUtil::NumToHex(*it);
        newMessageStatusNotify->isRead = true;
        CallMessageHandler(newMessageStatusNotify);

        it = unreadMessages.erase(it);
      }
      else
      {
        it = std::next(it);
      }
    }
  }
}
