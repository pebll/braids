// test003.cpp - the chat list read from the message cache
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

#include <chrono>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "appconfig.h"
#include "fileutil.h"
#include "messagecache.h"
#include "protocol.h"

#include "unittest.h"

static const std::string s_Dir = "test003.dir";
static const std::string s_Profile = "Test_1";

static void AddMessage(const std::string& p_ChatId, const std::string& p_Id, const std::string& p_Text,
                       int64_t p_TimeSent, bool p_IsRead)
{
  ChatMessage chatMessage;
  chatMessage.id = p_Id;
  chatMessage.senderId = p_ChatId;
  chatMessage.text = p_Text;
  chatMessage.timeSent = p_TimeSent;
  chatMessage.isOutgoing = false;
  chatMessage.isRead = p_IsRead;
  MessageCache::AddMessages(s_Profile, p_ChatId, "", { chatMessage });
}

// a security notice does not make a chat, nor move one up (#89)
static void TestSecurityNoticeMakesNoChat()
{
  std::map<std::string, ChatInfo> chats;
  MessageCache::SetMessageHandler([&](std::shared_ptr<ServiceMessage> p_ServiceMessage)
  {
    if (p_ServiceMessage->GetMessageType() != NewChatsNotifyType) return;

    for (const auto& chatInfo : std::static_pointer_cast<NewChatsNotify>(p_ServiceMessage)->chatInfos)
    {
      chats[chatInfo.id] = chatInfo;
    }
  });

  const std::string notice = "[Security number changed]";
  AddMessage("stranger", "security:1", notice, 5000, false);
  AddMessage("friend", "m1", "hello", 1000, true);
  AddMessage("friend", "security:2", notice, 6000, false);
  AddMessage("last", "m2", "bye", 2000, false);

  // written in the background, in this order
  for (int i = 0; (i < 200) && (MessageCache::GetChatIdsSync(s_Profile).size() < 3); ++i)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  unittest::ExpectEqual(size_t, MessageCache::GetChatIdsSync(s_Profile).size(), 3);

  MessageCache::FetchChats(s_Profile, {});
  unittest::ExpectEqual(size_t, chats.size(), 2);
  unittest::ExpectEqual(size_t, chats.count("stranger"), 0);
  unittest::ExpectEqual(int64_t, chats["friend"].lastMessageTime, 1000);
  unittest::ExpectTrue(!chats["friend"].isUnread);
  unittest::ExpectTrue(chats["last"].isUnread);

  // the message before the notice is known, for the chat's place in the list
  std::map<std::string, ChatMessage> before = MessageCache::GetLastBeforeEventsSync(s_Profile);
  unittest::ExpectEqual(size_t, before.size(), 1);
  unittest::ExpectEqual(std::string, before["friend"].id, "m1");

  MessageCache::SetMessageHandler(nullptr);
}

int main()
{
  int rv = 0;
  FileUtil::RmDir(s_Dir);
  FileUtil::MkDir(s_Dir);
  FileUtil::SetApplicationDir(s_Dir);
  AppConfig::Init();
  MessageCache::Init();
  MessageCache::AddProfile(s_Profile, false, 0, true, false);

  try
  {
    TestSecurityNoticeMakesNoChat();
  }
  catch (const std::exception& ex)
  {
    std::cerr << ex.what() << std::endl;
    rv = 1;
  }

  MessageCache::Cleanup();
  FileUtil::RmDir(s_Dir);
  return rv;
}
