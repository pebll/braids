// duchat.cpp
//
// Copyright (c) 2020-2026 Kristofer Berggren
// All rights reserved.
//
// nchat is distributed under the MIT license, see LICENSE for details.

#include "duchat.h"

#include <algorithm>
#include <tuple>
#include <iostream>
#include <map>
#include <thread>

#include <sys/stat.h>

#include "authutil.h"
#include "fileutil.h"
#include "log.h"
#include "nlohmann/json.hpp"
#include "status.h"
#include "strutil.h"
#include "timeutil.h"
#include "timeutil.h"

using json = nlohmann::json;

static const std::string s_GroupId = "The Office_0";
// a second group whose only unread item is a group event (Angela joined)
static const std::string s_PartyId = "Party Planning_0";
static std::map<std::string, std::string> s_Descriptions; // group description / bio per id

extern "C" DuChat* CreateDuChat()
{
  return new DuChat();
}

DuChat::DuChat()
{
  m_ProfileId = GetName();
}

DuChat::~DuChat()
{
}

std::string DuChat::GetProfileId() const
{
  return m_ProfileId;
}

// braids tests: "/replyprivately on|off" - private replies linked to the
// group message (like WhatsApp) or with the quote in the text (default)
static bool s_ReplyPrivately = false;
static int64_t s_OfflineUntil = 0;

bool DuChat::HasFeature(ProtocolFeature p_ProtocolFeature) const
{
  static int customFeatures =
    FeatureAutoGetContactsOnLogin | FeatureEditMessagesAnytime | FeatureAvatars | FeatureDescriptions | FeatureJoinChat |
    FeatureCreateGroup | FeaturePinMessage | FeaturePolls | FeatureEditMembers |
    FeatureDeviceSecurity | FeatureSetDescription | FeatureMuteChat | FeatureMarkUnread;
  return (p_ProtocolFeature & (customFeatures | (s_ReplyPrivately ? FeatureReplyPrivately : 0)));
}

// groups made with CreateGroupRequest: chat id -> member ids
static std::map<std::string, std::vector<std::string>>& CreatedGroups()
{
  static std::map<std::string, std::vector<std::string>> s_Groups;
  return s_Groups;
}

// members of The Office and of the created groups (nullptr for others)
std::vector<std::string>* DuChat::GroupMembers(const std::string& p_ChatId)
{
  std::map<std::string, std::vector<std::string>>& s_Created = CreatedGroups();
  if (!s_Created.count(p_ChatId) && (p_ChatId == s_GroupId))
  {
    s_Created[p_ChatId] = { "Andy_0", "Dwight_0", "Jim_0", "Michael_0", "Pam_0", "Stanley_0" };
  }

  auto it = s_Created.find(p_ChatId);
  return (it != s_Created.end()) ? &it->second : nullptr;
}

void DuChat::SendGroupMembers(const std::string& p_ChatId)
{
  std::shared_ptr<NewGroupMembersNotify> newGroupMembersNotify = std::make_shared<NewGroupMembersNotify>(m_ProfileId);
  newGroupMembersNotify->chatId = p_ChatId;
  std::vector<std::string>* members = GroupMembers(p_ChatId);
  if (members != nullptr)
  {
    newGroupMembersNotify->canAdd = true;
    for (const std::string& id : *members)
    {
      ContactInfo contactInfo;
      contactInfo.id = id;
      contactInfo.name = id.substr(0, id.find('_'));
      contactInfo.isSelf = (id == GetSelfId());
      newGroupMembersNotify->contactInfos.push_back(contactInfo);
      if (!contactInfo.isSelf && (id != "Michael_0")) newGroupMembersNotify->canRemove.push_back(id);
    }
  }

  m_MessageHandler(newGroupMembersNotify);
}

bool DuChat::IsGroupChat(const std::string& p_ChatId) const
{
  auto endsWith = [&](const std::string& p_Suffix)
  {
    return (p_ChatId.size() > p_Suffix.size()) &&
           (p_ChatId.compare(p_ChatId.size() - p_Suffix.size(), p_Suffix.size(), p_Suffix) == 0);
  };
  return (p_ChatId == s_GroupId) || (p_ChatId == s_PartyId) || endsWith("_join") || endsWith("_group");
}

std::string DuChat::GetSelfId() const
{
  return "Stanley_0";
}

int DuChat::ShowcasePersona() const
{
  const size_t pos = m_ProfileId.find("_+99");
  if ((pos == std::string::npos) || m_ProfileId.empty()) return 0;

  const char last = m_ProfileId.back();
  return ((last >= '1') && (last <= '4')) ? (last - '0') : 0;
}

std::string DuChat::GetProfileDisplayName() const
{
  static std::string profileDisplayName = "";
  return profileDisplayName;
}

bool DuChat::SetupProfile(const std::string& p_ProfilesDir, std::string& p_ProfileId)
{
  // exercises the auth flow: phone number, then a verification code ("000000" is rejected)
  std::string phoneNumber;
  if (!AuthUtil::InputPhoneNumber(m_AuthHandler, phoneNumber)) return false;

  std::string code;
  while (true)
  {
    if (!AuthUtil::Input(m_AuthHandler, s_AuthFieldCode, "Verification code (any, except 000000)", code)) return false;

    if (!code.empty() && (code != "000000")) break;

    AuthUtil::ShowError(m_AuthHandler, "Invalid code, please try again.");
  }

  m_ProfileId = m_ProfileId + "_" + phoneNumber;
  std::string profileDir = p_ProfilesDir + "/" + m_ProfileId;

  mkdir(profileDir.c_str(), 0777);
  m_ProfileDir = profileDir;

  p_ProfileId = m_ProfileId;

  return true;
}

bool DuChat::LoadProfile(const std::string& p_ProfilesDir, const std::string& p_ProfileId)
{
  LOG_INFO("load dummy profile");
  m_ProfileId = p_ProfileId;
  m_ProfileDir = p_ProfilesDir + "/" + p_ProfileId;
  return true;
}

bool DuChat::CloseProfile()
{
  m_ProfileId = "";
  return true;
}

bool DuChat::Login()
{
  Status::Set(m_ProfileId, Status::FlagOnline);

  if (!m_Running)
  {
    m_Running = true;
    m_Thread = std::thread(&DuChat::Process, this);

    std::shared_ptr<ConnectNotify> connectNotify =
      std::make_shared<ConnectNotify>(m_ProfileId);
    connectNotify->success = true;

    std::shared_ptr<DeferNotifyRequest> deferNotifyRequest =
      std::make_shared<DeferNotifyRequest>();
    deferNotifyRequest->serviceMessage = connectNotify;
    SendRequest(deferNotifyRequest);

    // braids tests: an unverified device, like a new Matrix login
    std::shared_ptr<DeviceSecurityNotify> securityNotify = std::make_shared<DeviceSecurityNotify>(m_ProfileId);
    securityNotify->isStatus = true;
    securityNotify->verified = m_Verified;
    securityNotify->askRecovery = m_AskRecovery;
    std::shared_ptr<DeferNotifyRequest> deferSecurityRequest = std::make_shared<DeferNotifyRequest>();
    deferSecurityRequest->serviceMessage = securityNotify;
    SendRequest(deferSecurityRequest);
  }
  return true;
}

// braids tests: a verification step (txn id empty: the status)
void DuChat::SendSecurity(const std::string& p_TxnId, const std::string& p_State, const std::string& p_Reason)
{
  std::shared_ptr<DeviceSecurityNotify> notify = std::make_shared<DeviceSecurityNotify>(m_ProfileId);
  if (p_TxnId.empty())
  {
    notify->isStatus = true;
    notify->verified = m_Verified;
    notify->askRecovery = m_AskRecovery;
  }
  else
  {
    notify->txnId = p_TxnId;
    notify->state = p_State;
    notify->otherDevice = "Michael's phone";
    notify->reason = p_Reason;
    if (p_State == "emojis")
    {
      notify->emojis = "[[\"🐶\",\"Dog\"],[\"🔑\",\"Key\"],[\"🌵\",\"Cactus\"],[\"🎸\",\"Guitar\"],"
                       "[\"🚀\",\"Rocket\"],[\"🍄\",\"Mushroom\"],[\"⚓\",\"Anchor\"]]";
    }
  }

  m_MessageHandler(notify);
}

bool DuChat::Logout()
{
  Status::Clear(m_ProfileId, Status::FlagOnline);

  if (m_Running)
  {
    std::unique_lock<std::mutex> lock(m_ProcessMutex);
    m_Running = false;
    m_ProcessCondVar.notify_one();
  }

  if (m_Thread.joinable())
  {
    m_Thread.join();
  }
  return true;
}

void DuChat::Process()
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

      requestMessage = m_RequestsQueue.front();
      m_RequestsQueue.pop_front();
    }

    PerformRequest(requestMessage);
  }
}

void DuChat::SendRequest(std::shared_ptr<RequestMessage> p_RequestMessage)
{
  std::unique_lock<std::mutex> lock(m_ProcessMutex);
  m_RequestsQueue.push_back(p_RequestMessage);
  m_ProcessCondVar.notify_one();
}


void DuChat::SetMessageHandler(const std::function<void(std::shared_ptr<ServiceMessage>)>& p_MessageHandler)
{
  m_MessageHandler = p_MessageHandler;
}

void DuChat::PerformRequest(std::shared_ptr<RequestMessage> p_RequestMessage)
{
  if (!m_MessageHandler) return;

  static std::map<std::string, std::vector<ChatMessage>> s_Messages;

  switch (p_RequestMessage->GetMessageType())
  {
    case GetChatsRequestType:
      {
        std::shared_ptr<GetChatsRequest> getChatsRequest =
          std::static_pointer_cast<GetChatsRequest>(p_RequestMessage);
        std::shared_ptr<NewChatsNotify> newChatsNotify =
          std::make_shared<NewChatsNotify>(m_ProfileId);
        std::shared_ptr<NewContactsNotify> newContactsNotify =
          std::make_shared<NewContactsNotify>(m_ProfileId);
        newChatsNotify->success = true;

        static std::vector<std::pair<std::string, std::string>> messages =
        {
          { "Michael",
            "Would I rather be feared or loved? Easy. Both. I want people to "
            "be afraid of how much they love me." },
          { "Dwight",
            "Whenever I'm about to do something, I think, 'Would an idiot do "
            "that?' And if they would, I do not do that thing." },
          { "Jim",
            "Right now, this is just a job. If I advance any higher in this "
            "company, this would be my career. And, uh, if this were my "
            "career, I’d have to throw myself in front of a train." },
          { "Pam", "There's a lot of beauty in ordinary things. Isn't that "
            "kind of the point?" },
          /* { "Stanley", "" }, */
          { "Phyllis",
            "Andy sings beautifully. And he's really good at dancing. He's "
            "a good speaker. But there's just something there you don't want "
            "to look at." },
          { "Kevin",
            "Mini-cupcakes? As in the mini version of regular cupcakes? Which "
            "is already a mini version of cake? Honestly, where does it end "
            "with you people?" },
          { "Ryan", "I'd rather she be alone than with somebody. Is that love?" },
          { "Angela",
            "Malls are just awful and humiliating. They’re just store after "
            "store of these horrible salespeople making a big fuss out of an "
            "adult shopping in a junior’s section. There are petite adults "
            "who are sort of… smaller who need to wear… maybe a kids’ size 10." },
          { "Oscar",
            "Angela's engaged to a gay man. As a gay man, I'm horrified. As a "
            "friend of Angela's, horrified. As a lover of elegant weddings, "
            "I'm a little excited." },
          { "Kelly", "I have a lot of questions. Number one, how dare you?" },
          { "Meredith",
            "Stop fighting! Just on St. Patrick's Day okay? Just one, perfect "
            "day a year. No hassles. No problems. No kids." },
          { "Creed",
            "I am not offended by homosexuality, in the sixties I made love "
            "to many, many women, often outdoors in the mud & rain. It’s "
            "possible a man could’ve slipped in there. There’d be no way of "
            "knowing." },
          { "Darryl",
            "I've been meaning to join a gym for my health. I used to say I "
            "wanted to live long enough to see a black president. I didn't "
            "realize how easy that would be. So now I want to live long "
            "enough to see a really, really gay president. Or a supermodel "
            "president. I want to see all the different kinds of presidents." },
          { "Toby",
            "Oh, I went zip lining my third day in Costa Rica. I guess the "
            "harness wasn't strapped in exactly right. I broke my neck. And, "
            "I've been in the hospital five weeks now. I still haven't seen "
            "the beach. It's nice to have visitors." },
          { "Erin",
            "Whenever I'm sick, it goes away within a few hours. Except that "
            "once when I was in the hospital from age three to six." },
          { "Gabe",
            "Apparently, I bear a passing resemblance to Abraham Lincoln. "
            "Makes it kind of hard for me to go to places like museums, "
            "historical monuments, elementary schools... I don't see it." },
          { "Andy",
            "I went to Cornell. Ever heard of it? I graduated in four years, "
            "I never studied once, I was drunk the whole time, and I sang in "
            "the acapella group, 'Here Comes Treble'." },
          { "Lorem",
            "Lorem ipsum dolor sit amet, ea vel tale virtute qualisque. Ad "
            "eam viris salutandi, per no lucilius corrumpit. Ea gubergren "
            "inciderint cum. An melsaperet insolens dissentiunt. Diam vide "
            "ne sed, elitr causae ea mea. Quo ut graece latine." },
          { "Mixed",
            "Hello 你好! This is a text with mixed English and 中文 characters. "
            "Hello 你好! This is a text with mixed English and 中文 characters. " },
          { "Chinese",
            "一二三。一二三。一二三。一二三。一二三。一二三。一二三。一二三。一二三。一二三。"
            "一二三。一二三。一二三。一二三。一二三。一二三。一二三。一二三。一二三。一二三。" },
          { "No Space",
            "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz"
            "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz" },
          { "Emoji 🌍",
            "📃📃📃📃📃 📃📃📃📃📃. 📃📃📃📃📃 📃📃📃📃📃. 📃📃📃📃📃 📃📃📃📃📃. "
            "📃📃📃📃📃 📃📃📃📃📃. 📃📃📃📃📃 📃📃📃📃📃." },
          { "Emoji ❤️",
            "👍😊😘😄😅😔😂🎉🙂❤💪🙏🔔🤗👌😮🤔😱👼😍😻😢😬😋🍺😁😛🤞🤣😴😎🍻🖤😇"
            "🤓😝😜😓🪥🎂🥣🎄🥶🌍💚🥪⛈📘🚙💼👏🔐😰🥟😳🍔🎧🗾🍋📝👱🛟😆🐍💬☎📞❌ "
            "💯🥇🥈🥉🎱🧮🛫⏰" },
        };

        static std::vector<std::pair<std::string, std::string>> groupMessages =
        {
          { "Andy", "[Joined]" }, // a group event, shown as a system line
          { "Stanley", "Maybe you should go into your office, close the door, "
            "and make some calls about jobs?" },
          { "Michael", "I have a job." },
          { "Andy", "For four more days." },
          { "Pam", "Do you have any leads on a job?" },
          { "Michael",
            "Pam, what you don't understand is that at my level you just don't "
            "look in the want-ads for a job. You are head-hunted." },
          { "Jim", "You've called any headhunters? 🤔" },
          { "Michael", "Any good headhunter knows I am available." },
          { "Dwight",
            "Any really good headhunter would storm your village at sunset with "
            "overwhelming force and cut off your head with a ceremonial knife." },
        };
        std::reverse(groupMessages.begin(), groupMessages.end());

        int64_t t = 1237922000;
        newChatsNotify->chatInfos.clear();

        // showcase accounts (phone +99...<n>, for website screenshots) each
        // get their share of the chats; others get all
        const int persona = ShowcasePersona();
        const auto mine = [persona](int p_Index) { return (persona == 0) || ((p_Index % 4) == (persona - 1)); };

        // Individual chats
        int index = -1;
        for (auto& message : messages)
        {
          ++index;
          std::string name = message.first;
          std::string text = message.second;
          std::string id = name + "_0";
          if (!mine(index))
          {
            // the name is known in every account (group senders)
            ContactInfo contactInfo;
            contactInfo.id = id;
            contactInfo.name = name;
            newContactsNotify->contactInfos.push_back(contactInfo);
            t = t - 100;
            continue;
          }

          s_Messages[id].clear();
          // Kevin: two unread messages, for unread counts
          bool isUnread = (name == "Kevin");

          ChatInfo chatInfo;
          chatInfo.id = id;
          chatInfo.lastMessageTime = (t * 1000);
          chatInfo.isUnread = isUnread;
          newChatsNotify->chatInfos.push_back(chatInfo);

          ContactInfo contactInfo;
          contactInfo.id = id;
          contactInfo.name = name;
          newContactsNotify->contactInfos.push_back(contactInfo);

          ChatMessage chatMessage;
          chatMessage.id = id + "_" + std::to_string(t);
          chatMessage.senderId = id;
          chatMessage.text = text;
          chatMessage.timeSent = (t * 1000);
          chatMessage.isOutgoing = false;
          chatMessage.isRead = !isUnread;
          t = t - 100;
          s_Messages[id].push_back(chatMessage);

          if (isUnread)
          {
            // an earlier one (messages are newest first)
            chatMessage.id = id + "_" + std::to_string(chatMessage.timeSent / 1000 - 1);
            chatMessage.text = "Hey Stanley.";
            chatMessage.timeSent -= 1000;
            s_Messages[id].push_back(chatMessage);
          }
        }

        // Self
        std::string sname = "Stanley";
        std::string sid = sname + "_0";
        {
          ContactInfo scontactInfo;
          scontactInfo.id = sid;
          scontactInfo.name = sname;
          scontactInfo.isSelf = true;
          newContactsNotify->contactInfos.push_back(scontactInfo);
        }

        // Group chat
        if (mine(0))
        {
          s_Messages[s_GroupId].clear();
          t = 1237962000;
          ChatInfo chatInfo;
          chatInfo.id = s_GroupId;
          chatInfo.lastMessageTime = (t * 1000);
          newChatsNotify->chatInfos.push_back(chatInfo);

          ContactInfo contactInfo;
          contactInfo.id = s_GroupId;
          contactInfo.name = "The Office";
          newContactsNotify->contactInfos.push_back(contactInfo);

          // From others
          bool isFirst = true;
          for (auto& message : groupMessages)
          {
            std::string name = message.first;
            std::string id = name + "_0";

            ChatMessage chatMessage;
            chatMessage.id = id + "_" + std::to_string(t);
            chatMessage.senderId = id;
            chatMessage.text = message.second;
            chatMessage.timeSent = (t * 1000);
            chatMessage.isOutgoing = (id == sid);
            chatMessage.isRead = true;

            if (isFirst)
            {
              isFirst = false;
              chatMessage.reactions.emojiCounts["😨"] = 4;
              chatMessage.reactions.emojiCounts["🤣"] = 2;
            }

            t = t - 100;
            s_Messages[s_GroupId].push_back(chatMessage);
          }
        }

        // Party Planning: read messages, then an unread group event
        if (mine(2))
        {
          s_Messages[s_PartyId].clear();
          ChatInfo chatInfo;
          chatInfo.id = s_PartyId;
          chatInfo.lastMessageTime = (1237900000LL * 1000);
          chatInfo.isUnread = true;
          newChatsNotify->chatInfos.push_back(chatInfo);

          ContactInfo contactInfo;
          contactInfo.id = s_PartyId;
          contactInfo.name = "Party Planning";
          newContactsNotify->contactInfos.push_back(contactInfo);

          // newest first
          const std::vector<std::tuple<std::string, std::string, bool>> partyMessages = {
            { "Angela_0", "[Joined]", false },
            { "Phyllis_0", "Streamers are fine.", true },
          };
          int64_t pt = 1237900000;
          for (const auto& partyMessage : partyMessages)
          {
            ChatMessage chatMessage;
            chatMessage.id = std::get<0>(partyMessage) + "_" + std::to_string(pt);
            chatMessage.senderId = std::get<0>(partyMessage);
            chatMessage.text = std::get<1>(partyMessage);
            chatMessage.timeSent = pt * 1000;
            chatMessage.isRead = std::get<2>(partyMessage);
            chatMessage.isOutgoing = false;
            s_Messages[s_PartyId].push_back(chatMessage);
            pt -= 100;
          }
        }

        m_MessageHandler(newChatsNotify);
        m_MessageHandler(newContactsNotify);
      }
      break;

    case GetMessagesRequestType:
      {
        std::shared_ptr<GetMessagesRequest> getMessagesRequest =
          std::static_pointer_cast<GetMessagesRequest>(p_RequestMessage);
        std::shared_ptr<NewMessagesNotify> newMessagesNotify =
          std::make_shared<NewMessagesNotify>(m_ProfileId);
        newMessagesNotify->success = true;
        newMessagesNotify->chatId = getMessagesRequest->chatId;
        newMessagesNotify->cached = false;
        newMessagesNotify->sequence = true;

        newMessagesNotify->fromMsgId = getMessagesRequest->fromMsgId;

        // newest first: the messages older than fromMsgId (all without it)
        const std::vector<ChatMessage>& messages = s_Messages[getMessagesRequest->chatId];
        bool isOlder = getMessagesRequest->fromMsgId.empty();
        for (const auto& chatMessage : messages)
        {
          if (isOlder)
          {
            newMessagesNotify->chatMessages.push_back(chatMessage);
          }
          else if (chatMessage.id == getMessagesRequest->fromMsgId)
          {
            isOlder = true;
          }
        }

        m_MessageHandler(newMessagesNotify);
      }
      break;

    case SendMessageRequestType:
      {
        std::shared_ptr<SendMessageRequest> sendMessageRequest =
          std::static_pointer_cast<SendMessageRequest>(p_RequestMessage);
        const std::string& chatId = sendMessageRequest->chatId;
        ChatMessage chatMessage = sendMessageRequest->chatMessage;

        // braids tests: "/offline <seconds>" takes the account offline for a
        // while (sending fails meanwhile), like a dropped connection
        const bool goOffline = StrUtil::StartsWith(chatMessage.text, "/offline ");
        if (goOffline)
        {
          const int seconds = std::max(1, std::atoi(chatMessage.text.substr(9).c_str()));
          s_OfflineUntil = TimeUtil::GetCurrentTimeMSec() + (seconds * 1000);
          Status::Clear(m_ProfileId, Status::FlagOnline);
          const std::string profileId = m_ProfileId;
          std::thread([profileId, seconds]()
          {
            std::this_thread::sleep_for(std::chrono::seconds(seconds));
            Status::Set(profileId, Status::FlagOnline);
          }).detach();
        }

        // braids tests: "/fail ..." is refused by the "server"
        if ((!goOffline && (TimeUtil::GetCurrentTimeMSec() < s_OfflineUntil)) ||
            StrUtil::StartsWith(chatMessage.text, "/fail"))
        {
          std::shared_ptr<SendMessageNotify> sendMessageNotify = std::make_shared<SendMessageNotify>(m_ProfileId);
          sendMessageNotify->success = false;
          sendMessageNotify->chatId = chatId;
          sendMessageNotify->chatMessage = chatMessage;
          m_MessageHandler(sendMessageNotify);
          break;
        }

        // unique also for messages sent within the same millisecond
        static int64_t s_LastSent = 0;
        const int64_t now = std::max(TimeUtil::GetCurrentTimeMSec(), s_LastSent + 1);
        s_LastSent = now;
        chatMessage.id = GetSelfId() + "_" + std::to_string(now);
        chatMessage.senderId = GetSelfId();
        if (!chatMessage.poll.empty())
        {
          // options numbered, as the messengers do
          json poll = json::parse(chatMessage.poll);
          for (size_t i = 0; i < poll["options"].size(); ++i)
          {
            poll["options"][i]["id"] = std::to_string(i);
          }

          chatMessage.poll = poll.dump();
        }

        chatMessage.timeSent = now;
        chatMessage.isOutgoing = true;
        chatMessage.isRead = false;
        for (const auto& quoted : s_Messages[chatId])
        {
          if (quoted.id != chatMessage.quotedId) continue;

          chatMessage.quotedText = quoted.text;
          chatMessage.quotedSender = quoted.senderId;
        }

        s_Messages[chatId].insert(s_Messages[chatId].begin(), chatMessage);

        std::shared_ptr<SendMessageNotify> sendMessageNotify =
          std::make_shared<SendMessageNotify>(m_ProfileId);
        sendMessageNotify->success = true;
        sendMessageNotify->chatId = chatId;
        sendMessageNotify->chatMessage = chatMessage;
        sendMessageNotify->chatMessage.id = sendMessageRequest->chatMessage.id; // as the real protocols do
        m_MessageHandler(sendMessageNotify);

        // echo, as real protocols do
        std::shared_ptr<NewMessagesNotify> newMessagesNotify =
          std::make_shared<NewMessagesNotify>(m_ProfileId);
        newMessagesNotify->success = true;
        newMessagesNotify->chatId = chatId;
        newMessagesNotify->chatMessages = { chatMessage };
        m_MessageHandler(newMessagesNotify);

        // braids tests: "/poll" - Jim asks, then votes (the vote first, as in
        // a history sync); "/vote <option>" - Pam votes in the last poll;
        // "/endpoll" - the last poll ends; "/addoption <text>" - see below
        auto lastPoll = [&]() -> std::string
        {
          for (const auto& message : s_Messages[chatId])
          {
            if (!message.poll.empty()) return message.id;
          }

          return "";
        };
        auto pollNotify = [&](const std::string& p_MsgId)
        {
          std::shared_ptr<NewPollNotify> notify = std::make_shared<NewPollNotify>(m_ProfileId);
          notify->chatId = chatId;
          notify->msgId = p_MsgId;
          return notify;
        };
        if (chatMessage.text == "/poll")
        {
          ChatMessage poll;
          poll.id = "poll_" + std::to_string(now);
          poll.senderId = "Jim_0";
          poll.timeSent = now + 1;
          poll.isOutgoing = false;
          poll.poll = json{ { "question", "Lunch?" }, { "multiple", false },
                            { "options", json::array({ json{ { "id", "0" }, { "text", "Pizza" } },
                                                       json{ { "id", "1" }, { "text", "Sushi" } },
                                                       json{ { "id", "2" }, { "text", "Salad" } } }) } }.dump();
          std::shared_ptr<NewPollNotify> vote = pollNotify(poll.id);
          vote->voterId = "Jim_0";
          vote->optionIds = { "1" };
          m_MessageHandler(vote);
          s_Messages[chatId].insert(s_Messages[chatId].begin(), poll);
          std::shared_ptr<NewMessagesNotify> pollMessages = std::make_shared<NewMessagesNotify>(m_ProfileId);
          pollMessages->success = true;
          pollMessages->chatId = chatId;
          pollMessages->chatMessages = { poll };
          m_MessageHandler(pollMessages);
        }
        else if (StrUtil::StartsWith(chatMessage.text, "/vote ") && !lastPoll().empty())
        {
          std::shared_ptr<NewPollNotify> vote = pollNotify(lastPoll());
          vote->voterId = "Pam_0";
          vote->optionIds = { chatMessage.text.substr(6) };
          m_MessageHandler(vote);
        }
        else if (StrUtil::StartsWith(chatMessage.text, "/addoption ") && !lastPoll().empty())
        {
          // "/addoption <text>" - an option is added to the last poll (WhatsApp)
          std::shared_ptr<NewPollNotify> add = pollNotify(lastPoll());
          const std::string text = chatMessage.text.substr(11);
          add->addOption = json{ { "id", "add_" + text }, { "text", text } }.dump();
          m_MessageHandler(add);
        }
        else if ((chatMessage.text == "/endpoll") && !lastPoll().empty())
        {
          std::shared_ptr<NewPollNotify> end = pollNotify(lastPoll());
          end->closed = true;
          m_MessageHandler(end);
        }

        // braids tests: "/leave <chatId>" - "[Left]" in that chat;
        // "/security <chatId>" - the contact's security number changed
        const bool isLeave = StrUtil::StartsWith(chatMessage.text, "/leave ");
        if (isLeave || StrUtil::StartsWith(chatMessage.text, "/security "))
        {
          const std::string eventChatId = chatMessage.text.substr(isLeave ? 7 : 10);
          ChatMessage event;
          event.id = "event_" + std::to_string(now);
          event.senderId = isLeave ? "Angela_0" : eventChatId;
          event.timeSent = now + 1;
          event.isOutgoing = false;
          event.text = isLeave ? "[Left]" : "[Security number changed]";
          s_Messages[eventChatId].insert(s_Messages[eventChatId].begin(), event);

          std::shared_ptr<NewMessagesNotify> eventMessages = std::make_shared<NewMessagesNotify>(m_ProfileId);
          eventMessages->success = true;
          eventMessages->chatId = eventChatId;
          eventMessages->chatMessages = { event };
          eventMessages->sequence = !isLeave; // as the messengers send them (#89)
          m_MessageHandler(eventMessages);
        }

        // braids tests: "/verifyrequest" - another device asks to verify
        if (chatMessage.text == "/verifyrequest")
        {
          SendSecurity("dummy-request", "requested");
        }

        // braids tests: "/askrecovery off" - "Don't ask again" was answered
        if (chatMessage.text == "/askrecovery off")
        {
          m_AskRecovery = false;
          SendSecurity("", "");
        }

        // braids tests: "/joined" - Holly joins the messenger (a new chat with
        // only "[Joined Telegram]"); "/joined hi" - then Holly writes there
        if (StrUtil::StartsWith(chatMessage.text, "/joined"))
        {
          const std::string joinedChatId = "Holly_0";
          ChatMessage joined;
          joined.id = "joined_" + std::to_string(now);
          joined.senderId = joinedChatId;
          joined.timeSent = now + 1;
          joined.isOutgoing = false;
          joined.text = (chatMessage.text == "/joined") ? "[Joined Telegram]" : chatMessage.text.substr(8);
          s_Messages[joinedChatId].insert(s_Messages[joinedChatId].begin(), joined);

          std::shared_ptr<NewContactsNotify> contacts = std::make_shared<NewContactsNotify>(m_ProfileId);
          ContactInfo contactInfo;
          contactInfo.id = joinedChatId;
          contactInfo.name = "Holly";
          contacts->contactInfos = { contactInfo };
          m_MessageHandler(contacts);

          std::shared_ptr<NewMessagesNotify> messages = std::make_shared<NewMessagesNotify>(m_ProfileId);
          messages->success = true;
          messages->chatId = joinedChatId;
          messages->chatMessages = { joined };
          m_MessageHandler(messages);

          std::shared_ptr<NewChatsNotify> chats = std::make_shared<NewChatsNotify>(m_ProfileId);
          chats->success = true;
          ChatInfo chatInfo;
          chatInfo.id = joinedChatId;
          chatInfo.isUnread = true;
          chatInfo.lastMessageTime = joined.timeSent;
          chats->chatInfos = { chatInfo };
          m_MessageHandler(chats);
        }

        // braids tests: "/mute <chatId>", "/unmute <chatId>",
        // "/markunread <chatId>", "/markread <chatId>" - done on another device
        if (StrUtil::StartsWith(chatMessage.text, "/mute ") || StrUtil::StartsWith(chatMessage.text, "/unmute "))
        {
          std::shared_ptr<UpdateMuteNotify> notify = std::make_shared<UpdateMuteNotify>(m_ProfileId);
          notify->success = true;
          notify->chatId = chatMessage.text.substr(chatMessage.text.find(' ') + 1);
          notify->isMuted = StrUtil::StartsWith(chatMessage.text, "/mute ");
          m_MessageHandler(notify);
        }

        if (StrUtil::StartsWith(chatMessage.text, "/markunread ") ||
            StrUtil::StartsWith(chatMessage.text, "/markread "))
        {
          std::shared_ptr<UpdateMarkedUnreadNotify> notify = std::make_shared<UpdateMarkedUnreadNotify>(m_ProfileId);
          notify->chatId = chatMessage.text.substr(chatMessage.text.find(' ') + 1);
          notify->isMarkedUnread = StrUtil::StartsWith(chatMessage.text, "/markunread ");
          m_MessageHandler(notify);
        }

        // braids tests: "/pinoldest <chatId> [seconds]", "/unpinoldest <chatId>"
        // - the oldest message there is pinned (for that long) / unpinned on
        // another device
        if (StrUtil::StartsWith(chatMessage.text, "/pinoldest ") ||
            StrUtil::StartsWith(chatMessage.text, "/unpinoldest "))
        {
          const bool isPinned = StrUtil::StartsWith(chatMessage.text, "/pinoldest ");
          std::string pinChatId = chatMessage.text.substr(isPinned ? 11 : 13); // may have spaces
          int64_t pinSeconds = 0;
          const size_t space = pinChatId.find_last_of(' ');
          if ((space != std::string::npos) &&
              (pinChatId.find_first_not_of("0123456789", space + 1) == std::string::npos))
          {
            pinSeconds = std::atoll(pinChatId.c_str() + space + 1);
            pinChatId = pinChatId.substr(0, space);
          }

          std::vector<ChatMessage>& pinMessages = s_Messages[pinChatId];
          if (!pinMessages.empty())
          {
            pinMessages.back().isPinned = isPinned;
            std::shared_ptr<NewMessageIsPinnedNotify> notify = std::make_shared<NewMessageIsPinnedNotify>(m_ProfileId);
            notify->chatId = pinChatId;
            notify->msgId = pinMessages.back().id;
            notify->isPinned = isPinned;
            notify->pinnedUntil = (pinSeconds > 0) ? (now + pinSeconds * 1000) : 0;
            m_MessageHandler(notify);
          }
        }

        // braids tests: "/ping <chatId>" - Jim writes "ping" in that chat. The
        // command is sent from another chat, so the chat that gets the message
        // does not get a message from self at the same time
        if (StrUtil::StartsWith(chatMessage.text, "/ping "))
        {
          const std::string pingChatId = chatMessage.text.substr(6);
          ChatMessage ping;
          ping.id = "ping_" + std::to_string(now);
          ping.senderId = "Jim_0";
          ping.text = "ping";
          ping.timeSent = now + 1;
          ping.isOutgoing = false;
          s_Messages[pingChatId].insert(s_Messages[pingChatId].begin(), ping);

          std::shared_ptr<NewMessagesNotify> pingMessages = std::make_shared<NewMessagesNotify>(m_ProfileId);
          pingMessages->success = true;
          pingMessages->chatId = pingChatId;
          pingMessages->chatMessages = { ping };
          m_MessageHandler(pingMessages);
        }

        // braids tests: "/locked" - Jim's encrypted messages without their
        // keys, as mxchat shows them (waiting, and final: #61)
        if (chatMessage.text == "/locked")
        {
          std::shared_ptr<NewMessagesNotify> lockedMessages = std::make_shared<NewMessagesNotify>(m_ProfileId);
          lockedMessages->success = true;
          lockedMessages->chatId = chatId;
          int i = 1;
          for (const std::string& text : { "🔒 waiting for keys", "🔒 can't be unlocked" })
          {
            ChatMessage locked;
            locked.id = "locked_" + std::to_string(now) + "_" + std::to_string(i);
            locked.senderId = "Jim_0";
            locked.text = text;
            locked.timeSent = now + i++;
            locked.isOutgoing = false;
            s_Messages[chatId].insert(s_Messages[chatId].begin(), locked);
            lockedMessages->chatMessages.push_back(locked);
          }
          m_MessageHandler(lockedMessages);
        }

        if (StrUtil::StartsWith(chatMessage.text, "/replyprivately "))
        {
          s_ReplyPrivately = (chatMessage.text == "/replyprivately on");
        }

        // braids tests: "/call <chatId> <voice|video> <status> <seconds> [out]"
        // - a call in that chat ("[Call:...]", see ChatModel), from the other
        // person or ("out") from self; sent from another chat like /ping
        if (StrUtil::StartsWith(chatMessage.text, "/call "))
        {
          const std::vector<std::string> args = StrUtil::Split(chatMessage.text.substr(6), ' ');
          if (args.size() >= 4)
          {
            const std::string callChatId = args[0];
            ChatMessage call;
            call.id = "call_" + std::to_string(now);
            call.isOutgoing = (args.size() > 4) && (args[4] == "out");
            call.senderId = call.isOutgoing ? GetSelfId() : callChatId;
            call.text = "[Call:" + args[1] + ":" + args[2] + ":" + args[3] + "]";
            call.timeSent = now + 1;
            call.isRead = call.isOutgoing;
            s_Messages[callChatId].insert(s_Messages[callChatId].begin(), call);

            std::shared_ptr<NewMessagesNotify> callMessages = std::make_shared<NewMessagesNotify>(m_ProfileId);
            callMessages->success = true;
            callMessages->chatId = callChatId;
            callMessages->chatMessages = { call };
            m_MessageHandler(callMessages);
          }
        }

      }
      break;

    case VotePollRequestType:
      // counted by braidsd, nothing to send
      break;

    case EditMessageRequestType:
      {
        std::shared_ptr<EditMessageRequest> editMessageRequest =
          std::static_pointer_cast<EditMessageRequest>(p_RequestMessage);
        for (auto& chatMessage : s_Messages[editMessageRequest->chatId])
        {
          if (chatMessage.id != editMessageRequest->msgId) continue;

          chatMessage.text = editMessageRequest->chatMessage.text;
          chatMessage.isEdited = true;
          std::shared_ptr<NewMessagesNotify> newMessagesNotify =
            std::make_shared<NewMessagesNotify>(m_ProfileId);
          newMessagesNotify->success = true;
          newMessagesNotify->chatId = editMessageRequest->chatId;
          newMessagesNotify->chatMessages = { chatMessage };
          m_MessageHandler(newMessagesNotify);
        }
      }
      break;

    case DeleteMessageRequestType:
      {
        std::shared_ptr<DeleteMessageRequest> deleteMessageRequest =
          std::static_pointer_cast<DeleteMessageRequest>(p_RequestMessage);
        std::vector<ChatMessage>& messages = s_Messages[deleteMessageRequest->chatId];
        messages.erase(std::remove_if(messages.begin(), messages.end(), [&](const ChatMessage& p_Message)
      {
        return p_Message.id == deleteMessageRequest->msgId;
      }), messages.end());

        std::shared_ptr<DeleteMessageNotify> deleteMessageNotify =
          std::make_shared<DeleteMessageNotify>(m_ProfileId);
        deleteMessageNotify->success = true;
        deleteMessageNotify->chatId = deleteMessageRequest->chatId;
        deleteMessageNotify->msgId = deleteMessageRequest->msgId;
        deleteMessageNotify->isOutgoing = true;
        m_MessageHandler(deleteMessageNotify);
      }
      break;

    case SendReactionRequestType:
      {
        std::shared_ptr<SendReactionRequest> sendReactionRequest =
          std::static_pointer_cast<SendReactionRequest>(p_RequestMessage);
        for (auto& chatMessage : s_Messages[sendReactionRequest->chatId])
        {
          if (chatMessage.id != sendReactionRequest->msgId) continue;

          Reactions& reactions = chatMessage.reactions;
          const std::string prev = reactions.senderEmojis[s_ReactionsSelfId];
          if (!prev.empty() && (reactions.emojiCounts[prev] > 0) && (--reactions.emojiCounts[prev] == 0))
          {
            reactions.emojiCounts.erase(prev);
          }

          if (sendReactionRequest->emoji.empty())
          {
            reactions.senderEmojis.erase(s_ReactionsSelfId);
          }
          else
          {
            reactions.senderEmojis[s_ReactionsSelfId] = sendReactionRequest->emoji;
            ++reactions.emojiCounts[sendReactionRequest->emoji];
          }

          std::shared_ptr<NewMessageReactionsNotify> newMessageReactionsNotify =
            std::make_shared<NewMessageReactionsNotify>(m_ProfileId);
          newMessageReactionsNotify->chatId = sendReactionRequest->chatId;
          newMessageReactionsNotify->msgId = sendReactionRequest->msgId;
          newMessageReactionsNotify->reactions = reactions;
          m_MessageHandler(newMessageReactionsNotify);
        }
      }
      break;

    case GetAvatarRequestType:
      {
        // demo pictures for a few contacts and the group, none for the others
        std::shared_ptr<GetAvatarRequest> getAvatarRequest =
          std::static_pointer_cast<GetAvatarRequest>(p_RequestMessage);
        static const std::map<std::string, std::pair<std::string, std::string>> s_Pictures = {
          { "Michael_0", { "#2F64C8", "#F5C26B" } },
          { "Pam_0", { "#C0396B", "#FBE3CF" } },
          { "Jim_0", { "#0F7678", "#E3F2E8" } },
          { s_GroupId, { "#A84A1A", "#F7E8DD" } },
        };

        std::shared_ptr<NewAvatarNotify> newAvatarNotify = std::make_shared<NewAvatarNotify>(m_ProfileId);
        newAvatarNotify->id = getAvatarRequest->id;
        newAvatarNotify->full = getAvatarRequest->full;
        auto pit = s_Pictures.find(getAvatarRequest->id);
        if ((pit != s_Pictures.end()) && !m_ProfileDir.empty())
        {
          const std::string dir = m_ProfileDir + "/avatars";
          mkdir(dir.c_str(), 0700);
          // full: the same picture as a separate, larger file (tests tell them apart)
          const std::string path = dir + "/" + getAvatarRequest->id + (getAvatarRequest->full ? "-full" : "") + ".svg";
          const std::string size = getAvatarRequest->full ? "width=\"640\" height=\"640\" " : "";
          const std::string svg =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" " + size + "viewBox=\"0 0 64 64\">"
            "<rect width=\"64\" height=\"64\" fill=\"" + pit->second.first + "\"/>"
            "<circle cx=\"32\" cy=\"26\" r=\"12\" fill=\"" + pit->second.second + "\"/>"
            "<path d=\"M10 64c2-14 11-22 22-22s20 8 22 22z\" fill=\"" + pit->second.second + "\"/></svg>";
          FileUtil::WriteFile(path, svg);
          newAvatarNotify->filePath = path;
        }

        m_MessageHandler(newAvatarNotify);
      }
      break;

    case GetGroupMembersRequestType:
      {
        // The Office: the people writing in it and self (Stanley)
        std::shared_ptr<GetGroupMembersRequest> getGroupMembersRequest =
          std::static_pointer_cast<GetGroupMembersRequest>(p_RequestMessage);
        SendGroupMembers(getGroupMembersRequest->chatId);
      }
      break;

    case DeviceSecurityRequestType:
      {
        // braids tests: verification with "Michael's phone", which answers
        // at once; "/verifyrequest" in a chat: the phone asks
        std::shared_ptr<DeviceSecurityRequest> securityRequest =
          std::static_pointer_cast<DeviceSecurityRequest>(p_RequestMessage);
        const std::string& action = securityRequest->action;
        if (action == "verify")
        {
          SendSecurity("dummy-verify", "waiting");
          SendSecurity("dummy-verify", "emojis");
        }
        else if (action == "accept")
        {
          SendSecurity(securityRequest->txnId, "waiting");
          SendSecurity(securityRequest->txnId, "emojis");
        }
        else if (action == "confirm")
        {
          SendSecurity(securityRequest->txnId, "waiting");
          SendSecurity(securityRequest->txnId, "done");
          m_Verified = true;
          SendSecurity("", "");
        }
        else if ((action == "mismatch") || (action == "cancel"))
        {
          SendSecurity(securityRequest->txnId, "cancelled",
                       (action == "mismatch") ? "The emojis did not match." : "The verification was cancelled.");
        }
        else if (action == "askRecovery")
        {
          m_AskRecovery = (securityRequest->value == "1");
          SendSecurity("", "");
        }
      }
      break;

    case EditMembersRequestType:
      {
        // The Office and created groups; self (Stanley) may add anyone and
        // remove anyone but Michael (the boss)
        std::shared_ptr<EditMembersRequest> editMembersRequest =
          std::static_pointer_cast<EditMembersRequest>(p_RequestMessage);
        std::shared_ptr<EditMembersNotify> editMembersNotify = std::make_shared<EditMembersNotify>(m_ProfileId);
        editMembersNotify->chatId = editMembersRequest->chatId;
        editMembersNotify->userIds = editMembersRequest->userIds;
        editMembersNotify->remove = editMembersRequest->remove;
        std::vector<std::string>* members = GroupMembers(editMembersRequest->chatId);
        if (members == nullptr)
        {
          editMembersNotify->error = "Not a group.";
        }
        else
        {
          for (const std::string& id : editMembersRequest->userIds)
          {
            auto it = std::find(members->begin(), members->end(), id);
            if (editMembersRequest->remove)
            {
              if (it == members->end())
              {
                editMembersNotify->error = id + " is not in the group.";
              }
              else if ((id == "Michael_0") || (id == GetSelfId()))
              {
                editMembersNotify->error = "Not allowed to remove " + id + ".";
              }
            }
            else if (id.find('_') == std::string::npos)
            {
              editMembersNotify->error = "Not a Dummy user id: " + id;
            }
            if (!editMembersNotify->error.empty()) break;
          }

          if (editMembersNotify->error.empty())
          {
            for (const std::string& id : editMembersRequest->userIds)
            {
              auto it = std::find(members->begin(), members->end(), id);
              if (editMembersRequest->remove) members->erase(it);
              else if (it == members->end()) members->push_back(id);
            }
            editMembersNotify->success = true;
          }
        }

        m_MessageHandler(editMembersNotify);
        if (editMembersNotify->success) SendGroupMembers(editMembersRequest->chatId);
      }
      break;

    case MuteChatRequestType:
      {
        // not reached while "/offline"
        if (TimeUtil::GetCurrentTimeMSec() < s_OfflineUntil) break;

        std::shared_ptr<MuteChatRequest> muteChatRequest = std::static_pointer_cast<MuteChatRequest>(p_RequestMessage);
        LOG_DEBUG("mute %s %d", muteChatRequest->chatId.c_str(), muteChatRequest->isMuted);
        std::shared_ptr<UpdateMuteNotify> notify = std::make_shared<UpdateMuteNotify>(m_ProfileId);
        notify->success = true;
        notify->chatId = muteChatRequest->chatId;
        notify->isMuted = muteChatRequest->isMuted;
        m_MessageHandler(notify);
      }
      break;

    case MarkUnreadRequestType:
      {
        std::shared_ptr<MarkUnreadRequest> markUnreadRequest =
          std::static_pointer_cast<MarkUnreadRequest>(p_RequestMessage);
        LOG_DEBUG("mark unread %s %d", markUnreadRequest->chatId.c_str(), markUnreadRequest->isUnread);
        std::shared_ptr<UpdateMarkedUnreadNotify> notify = std::make_shared<UpdateMarkedUnreadNotify>(m_ProfileId);
        notify->chatId = markUnreadRequest->chatId;
        notify->isMarkedUnread = markUnreadRequest->isUnread;
        m_MessageHandler(notify);
      }
      break;

    case PinMessageRequestType:
      {
        std::shared_ptr<PinMessageRequest> pinMessageRequest =
          std::static_pointer_cast<PinMessageRequest>(p_RequestMessage);
        bool isRefused = false;
        for (auto& chatMessage : s_Messages[pinMessageRequest->chatId])
        {
          if ((chatMessage.id == pinMessageRequest->msgId) && (chatMessage.text == "not to be pinned"))
          {
            // braids tests: as in a group where only admins may pin
            isRefused = true;
            break;
          }

          if (chatMessage.id == pinMessageRequest->msgId) chatMessage.isPinned = pinMessageRequest->isPinned;
        }

        if (isRefused)
        {
          std::shared_ptr<PinMessageFailedNotify> failed = std::make_shared<PinMessageFailedNotify>(m_ProfileId);
          failed->chatId = pinMessageRequest->chatId;
          failed->msgId = pinMessageRequest->msgId;
          failed->error = "Only admins can pin messages in this group.";
          m_MessageHandler(failed);
          break;
        }

        std::shared_ptr<NewMessageIsPinnedNotify> notify = std::make_shared<NewMessageIsPinnedNotify>(m_ProfileId);
        notify->chatId = pinMessageRequest->chatId;
        notify->msgId = pinMessageRequest->msgId;
        notify->isPinned = pinMessageRequest->isPinned;
        m_MessageHandler(notify);
      }
      break;

    case CreateGroupRequestType:
      {
        // a new group "<Name>_group" with the members and self
        std::shared_ptr<CreateGroupRequest> createGroupRequest =
          std::static_pointer_cast<CreateGroupRequest>(p_RequestMessage);
        ContactInfo contactInfo;
        contactInfo.id = createGroupRequest->name + "_group";
        contactInfo.name = createGroupRequest->name;
        std::shared_ptr<NewContactsNotify> newContactsNotify = std::make_shared<NewContactsNotify>(m_ProfileId);
        newContactsNotify->contactInfos.push_back(contactInfo);
        m_MessageHandler(newContactsNotify);

        std::vector<std::string> members = createGroupRequest->userIds;
        members.push_back(GetSelfId());
        CreatedGroups()[contactInfo.id] = members;

        ChatInfo chatInfo;
        chatInfo.id = contactInfo.id;
        chatInfo.lastMessageTime = TimeUtil::GetCurrentTimeMSec();
        std::shared_ptr<NewChatsNotify> newChatsNotify = std::make_shared<NewChatsNotify>(m_ProfileId);
        newChatsNotify->success = true;
        newChatsNotify->chatInfos.push_back(chatInfo);
        m_MessageHandler(newChatsNotify);

        std::shared_ptr<CreateGroupNotify> createGroupNotify = std::make_shared<CreateGroupNotify>(m_ProfileId);
        createGroupNotify->name = createGroupRequest->name;
        createGroupNotify->success = true;
        createGroupNotify->chatId = chatInfo.id;
        m_MessageHandler(createGroupNotify);
      }
      break;

    case ReconnectRequestType:
      LOG_DEBUG("reconnect");
      break;

    case JoinChatRequestType:
      {
        // test groups: https://dummy.example/join/<Name> joins "<Name>",
        // "approval" only asks to join
        std::shared_ptr<JoinChatRequest> joinChatRequest = std::static_pointer_cast<JoinChatRequest>(p_RequestMessage);
        static const std::string s_Prefix = "https://dummy.example/join/";
        std::shared_ptr<JoinChatNotify> joinChatNotify = std::make_shared<JoinChatNotify>(m_ProfileId);
        joinChatNotify->link = joinChatRequest->link;
        const std::string name = (joinChatRequest->link.rfind(s_Prefix,
                                                              0) ==
                                  0) ? joinChatRequest->link.substr(s_Prefix.size()) : "";
        if (name.empty())
        {
          joinChatNotify->error = "Not a Dummy invite link (https://dummy.example/join/Name).";
          m_MessageHandler(joinChatNotify);
          break;
        }

        if (name == "approval") // an admin has to approve
        {
          joinChatNotify->success = true;
          m_MessageHandler(joinChatNotify);
          break;
        }

        ContactInfo contactInfo;
        contactInfo.id = name + "_join";
        contactInfo.name = name;
        std::shared_ptr<NewContactsNotify> newContactsNotify = std::make_shared<NewContactsNotify>(m_ProfileId);
        newContactsNotify->contactInfos.push_back(contactInfo);
        m_MessageHandler(newContactsNotify);

        ChatInfo chatInfo;
        chatInfo.id = contactInfo.id;
        chatInfo.lastMessageTime = TimeUtil::GetCurrentTimeMSec();
        std::shared_ptr<NewChatsNotify> newChatsNotify = std::make_shared<NewChatsNotify>(m_ProfileId);
        newChatsNotify->success = true;
        newChatsNotify->chatInfos.push_back(chatInfo);
        m_MessageHandler(newChatsNotify);

        joinChatNotify->success = true;
        joinChatNotify->chatId = chatInfo.id;
        m_MessageHandler(joinChatNotify);
      }
      break;

    case GetDescriptionRequestType:
      {
        // demo description for the group and a bio, none for the others
        std::shared_ptr<GetDescriptionRequest> getDescriptionRequest =
          std::static_pointer_cast<GetDescriptionRequest>(p_RequestMessage);
        if (s_Descriptions.empty())
        {
          s_Descriptions = {
            { s_GroupId, "Dunder Mifflin Scranton.\nPaper sales and everything else: https://example.com/dundermifflin" },
            { "Michael_0", "World's best boss" },
          };
        }

        std::shared_ptr<NewDescriptionNotify> newDescriptionNotify =
          std::make_shared<NewDescriptionNotify>(m_ProfileId);
        newDescriptionNotify->id = getDescriptionRequest->id;
        auto dit = s_Descriptions.find(getDescriptionRequest->id);
        if (dit != s_Descriptions.end())
        {
          newDescriptionNotify->description = dit->second;
        }

        m_MessageHandler(newDescriptionNotify);
      }
      break;

    case SetDescriptionRequestType:
      {
        // any group; a description with "fail" in it is refused (tests)
        std::shared_ptr<SetDescriptionRequest> setDescriptionRequest =
          std::static_pointer_cast<SetDescriptionRequest>(p_RequestMessage);
        std::shared_ptr<SetDescriptionNotify> setDescriptionNotify =
          std::make_shared<SetDescriptionNotify>(m_ProfileId);
        setDescriptionNotify->chatId = setDescriptionRequest->chatId;
        setDescriptionNotify->description = setDescriptionRequest->description;
        setDescriptionNotify->success = (setDescriptionRequest->description.find("fail") == std::string::npos);
        if (setDescriptionNotify->success)
        {
          s_Descriptions[setDescriptionRequest->chatId] = setDescriptionRequest->description;
        }
        else
        {
          setDescriptionNotify->error = "Only admins can change the description.";
        }

        m_MessageHandler(setDescriptionNotify);
      }
      break;

    case DeferNotifyRequestType:
      {
        std::shared_ptr<DeferNotifyRequest> deferNotifyRequest =
          std::static_pointer_cast<DeferNotifyRequest>(p_RequestMessage);
        m_MessageHandler(deferNotifyRequest->serviceMessage);
      }
      break;

    default:
      LOG_DEBUG("unknown request message %d", p_RequestMessage->GetMessageType());
      break;
  }
}
