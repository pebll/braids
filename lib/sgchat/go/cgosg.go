// cgosg.go
//
// Copyright (c) 2026 Kristofer Berggren
// All rights reserved.
//
// nchat is distributed under the MIT license, see LICENSE for details.

package main

// #cgo linux LDFLAGS: -Wl,-unresolved-symbols=ignore-all
// #cgo darwin LDFLAGS: -Wl,-undefined,dynamic_lookup
// extern void SgNewContactsNotify(int p_ConnId, char* p_ChatId, char* p_Name, char* p_Phone, int p_IsSelf, int p_IsAlias, int p_Notify);
// extern void SgNewChatsNotify(int p_ConnId, char* p_ChatId, int p_IsUnread, int p_IsMuted, int p_IsPinned, int p_IsArchived, int p_LastMessageTime);
// extern void SgNewGroupMembersNotify(int p_ConnId, char* p_ChatId, char* p_MembersJson, int p_CanAdd, char* p_CanRemove);
// extern void SgEditMembersNotify(int p_ConnId, char* p_ChatId, char* p_UserIds, int p_Remove, int p_Success, char* p_Error);
// extern void SgJoinChatNotify(int p_ConnId, char* p_Link, int p_Success, char* p_ChatId, char* p_Error);
// extern void SgNewPollMessageNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, char* p_SenderId, int p_FromMe, int p_TimeSent, int p_IsRead, char* p_Poll);
// extern void SgNewPollNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, char* p_VoterId, char* p_OptionIdsJson, int p_Closed);
// extern void SgNewAvatarNotify(int p_ConnId, char* p_Id, char* p_FilePath, int p_Full);
// extern void SgNewDescriptionNotify(int p_ConnId, char* p_Id, char* p_Description);
// extern void SgCreateGroupNotify(int p_ConnId, char* p_Name, int p_Success, char* p_ChatId, char* p_Error);
// extern void SgNewMessagesNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, char* p_SenderId, char* p_Text, int p_FromMe, char* p_QuotedId, char* p_FileId, char* p_FilePath, int p_FileStatus, int p_TimeSent, int p_IsRead, int p_IsEdited);
// extern void SgNewHistoryMessagesNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, char* p_SenderId, char* p_Text, int p_FromMe, char* p_QuotedId, char* p_FileId, char* p_FilePath, int p_FileStatus, int p_TimeSent, int p_IsRead, int p_IsEdited, char* p_FromMsgId, int p_Notify);
// extern void SgNewStatusNotify(int p_ConnId, char* p_UserId, int p_IsOnline, int p_TimeSeen);
// extern void SgNewTypingNotify(int p_ConnId, char* p_ChatId, char* p_UserId, int p_IsTyping);
// extern void SgNewMessageStatusNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, int p_IsRead);
// extern void SgNewMessageFileNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, char* p_FileId, char* p_FilePath, int p_FileStatus, int p_Action);
// extern void SgNewMessageReactionNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, char* p_SenderId, char* p_Text, int p_FromMe);
// extern void SgDeleteChatNotify(int p_ConnId, char* p_ChatId);
// extern void SgMoveChatNotify(int p_ConnId, char* p_ChatId, char* p_NewChatId);
// extern void SgDeleteMessageNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, int p_IsOutgoing);
// extern void SgNewMessageIsPinnedNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, int p_IsPinned, long long p_PinnedUntil);
// extern void SgPinMessageFailedNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, char* p_Error);
// extern void SgUpdateMuteNotify(int p_ConnId, char* p_ChatId, int p_IsMuted);
// extern void SgUpdateArchivedNotify(int p_ConnId, char* p_ChatId, int p_IsArchived);
// extern void SgUpdatePinNotify(int p_ConnId, char* p_ChatId, int p_IsPinned, int p_TimePinned);
// extern void SgReinit(int p_ConnId);
// extern void SgSetProtocolUiControl(int p_ConnId, int p_IsTakeControl);
// extern void SgAuthShow(int p_ConnId, int p_Step, char* p_Message, char* p_Data);
// extern int SgAuthIsCancelled(int p_ConnId);
// extern void SgSetStatus(int p_ConnId, int p_Flags);
// extern void SgClearStatus(int p_ConnId, int p_Flags);
// extern int SgAppConfigGetNum(char* p_Param);
// extern void SgAppConfigSetNum(char* p_Param, int p_Value);
// extern int SgHasGui();
// extern void SgLogTrace(char* p_Filename, int p_LineNo, char* p_Message);
// extern void SgLogDebug(char* p_Filename, int p_LineNo, char* p_Message);
// extern void SgLogInfo(char* p_Filename, int p_LineNo, char* p_Message);
// extern void SgLogWarning(char* p_Filename, int p_LineNo, char* p_Message);
// extern void SgLogError(char* p_Filename, int p_LineNo, char* p_Message);
import "C"

import (
	"path/filepath"
	"runtime"
)

//export CSgInit
func CSgInit(path *C.char, proxy *C.char) int {
	return SgInit(C.GoString(path), C.GoString(proxy))
}

//export CSgLogin
func CSgLogin(connId int) int {
	return SgLogin(connId)
}

//export CSgUnlink
func CSgUnlink(connId int) int {
	return SgUnlink(connId)
}

//export CSgLogout
func CSgLogout(connId int) int {
	return SgLogout(connId)
}

//export CSgCleanup
func CSgCleanup(connId int) int {
	return SgCleanup(connId)
}

//export CSgGetVersion
func CSgGetVersion() int {
	return SgGetVersion()
}

//export CSgGetMessages
func CSgGetMessages(connId int, chatId *C.char, limit int, fromMsgId *C.char, owner int) int {
	return SgGetMessages(connId, C.GoString(chatId), limit, C.GoString(fromMsgId), owner)
}

//export CSgSendMessage
func CSgSendMessage(connId int, chatId *C.char, text *C.char, quotedId *C.char, quotedText *C.char, quotedSender *C.char, filePath *C.char, fileType *C.char, editMsgId *C.char, editMsgSent int, mentionsJson *C.char) int {
	return SgSendMessage(connId, C.GoString(chatId), C.GoString(text), C.GoString(quotedId), C.GoString(quotedText), C.GoString(quotedSender), C.GoString(filePath), C.GoString(fileType), C.GoString(editMsgId), editMsgSent, C.GoString(mentionsJson))
}

//export CSgSendPoll
func CSgSendPoll(connId int, chatId *C.char, pollJson *C.char) int {
	return SgSendPoll(connId, C.GoString(chatId), C.GoString(pollJson))
}

//export CSgVotePoll
func CSgVotePoll(connId int, chatId *C.char, msgId *C.char, pollSenderId *C.char, optionIdsJson *C.char) int {
	return SgVotePoll(connId, C.GoString(chatId), C.GoString(msgId), C.GoString(pollSenderId), C.GoString(optionIdsJson))
}

//export CSgGetAvatar
func CSgGetAvatar(connId int, avatarId *C.char, full int) int {
	return SgGetAvatar(connId, C.GoString(avatarId), full != 0)
}

//export CSgGetDescription
func CSgGetDescription(connId int, id *C.char) int {
	return SgGetDescription(connId, C.GoString(id))
}

//export CSgCreateGroup
func CSgCreateGroup(connId int, name *C.char, userIds *C.char) int {
	return SgCreateGroup(connId, C.GoString(name), C.GoString(userIds))
}

//export CSgJoinChat
func CSgJoinChat(connId int, link *C.char) int {
	return SgJoinChat(connId, C.GoString(link))
}

//export CSgEditMembers
func CSgEditMembers(connId int, chatId *C.char, userIds *C.char, remove int) int {
	return SgEditMembers(connId, C.GoString(chatId), C.GoString(userIds), remove != 0)
}

//export CSgGetGroupMembers
func CSgGetGroupMembers(connId int, chatId *C.char) int {
	return SgGetGroupMembers(connId, C.GoString(chatId))
}

//export CSgGetContacts
func CSgGetContacts(connId int) int {
	return SgGetContacts(connId)
}

//export CSgGetChats
func CSgGetChats(connId int) int {
	return SgGetChats(connId)
}

//export CSgMarkMessageRead
func CSgMarkMessageRead(connId int, chatId *C.char, senderId *C.char, msgId *C.char) int {
	return SgMarkMessageRead(connId, C.GoString(chatId), C.GoString(senderId), C.GoString(msgId))
}

//export CSgDeleteMessage
func CSgDeleteMessage(connId int, chatId *C.char, senderId *C.char, msgId *C.char) int {
	return SgDeleteMessage(connId, C.GoString(chatId), C.GoString(senderId), C.GoString(msgId))
}

//export CSgGetAciForPni
func CSgGetAciForPni(connId int, pniId *C.char) *C.char {
	return C.CString(SgGetAciForPni(connId, C.GoString(pniId)))
}

//export CSgDeleteChat
func CSgDeleteChat(connId int, chatId *C.char) int {
	return SgDeleteChat(connId, C.GoString(chatId))
}

//export CSgArchiveChat
func CSgArchiveChat(connId int, chatId *C.char, isArchived int) int {
	return SgArchiveChat(connId, C.GoString(chatId), isArchived)
}

//export CSgPinChat
func CSgPinChat(connId int, chatId *C.char, isPinned int) int {
	return SgPinChat(connId, C.GoString(chatId), isPinned)
}

//export CSgPinMessage
func CSgPinMessage(connId int, chatId *C.char, senderId *C.char, msgId *C.char, isPinned int) int {
	return SgPinMessage(connId, C.GoString(chatId), C.GoString(senderId), C.GoString(msgId), isPinned)
}

//export CSgSendTyping
func CSgSendTyping(connId int, chatId *C.char, isTyping int) int {
	return SgSendTyping(connId, C.GoString(chatId), isTyping)
}

//export CSgDownloadFile
func CSgDownloadFile(connId int, chatId *C.char, msgId *C.char, fileId *C.char, action int) int {
	return SgDownloadFile(connId, C.GoString(chatId), C.GoString(msgId), C.GoString(fileId), action)
}

//export CSgSendReaction
func CSgSendReaction(connId int, chatId *C.char, senderId *C.char, msgId *C.char, emoji *C.char, prevEmoji *C.char) int {
	return SgSendReaction(connId, C.GoString(chatId), C.GoString(senderId), C.GoString(msgId), C.GoString(emoji), C.GoString(prevEmoji))
}

func CSgNewContactsNotify(connId int, chatId string, name string, phone string, isSelf int, isAlias int, notify int) {
	C.SgNewContactsNotify(C.int(connId), C.CString(chatId), C.CString(name), C.CString(phone), C.int(isSelf), C.int(isAlias), C.int(notify))
}

func CSgNewChatsNotify(connId int, chatId string, isUnread int, isMuted int, isPinned int, isArchived int, lastMessageTime int) {
	C.SgNewChatsNotify(C.int(connId), C.CString(chatId), C.int(isUnread), C.int(isMuted), C.int(isPinned), C.int(isArchived), C.int(lastMessageTime))
}

func CSgNewPollMessageNotify(connId int, chatId string, msgId string, senderId string, fromMe int, timeSent int, isRead int, poll string) {
	C.SgNewPollMessageNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.CString(senderId), C.int(fromMe), C.int(timeSent), C.int(isRead), C.CString(poll))
}

func CSgNewPollNotify(connId int, chatId string, msgId string, voterId string, optionIdsJson string, closed int) {
	C.SgNewPollNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.CString(voterId), C.CString(optionIdsJson), C.int(closed))
}

func CSgNewAvatarNotify(connId int, avatarId string, filePath string, full bool) {
	fullInt := 0
	if full {
		fullInt = 1
	}
	C.SgNewAvatarNotify(C.int(connId), C.CString(avatarId), C.CString(filePath), C.int(fullInt))
}

func CSgNewDescriptionNotify(connId int, id string, description string) {
	C.SgNewDescriptionNotify(C.int(connId), C.CString(id), C.CString(description))
}

func CSgCreateGroupNotify(connId int, name string, success bool, chatId string, errText string) {
	C.SgCreateGroupNotify(C.int(connId), C.CString(name), C.int(BoolToInt(success)), C.CString(chatId), C.CString(errText))
}

func CSgNewGroupMembersNotify(connId int, chatId string, membersJson string, canAdd bool, canRemove string) {
	C.SgNewGroupMembersNotify(C.int(connId), C.CString(chatId), C.CString(membersJson), C.int(BoolToInt(canAdd)), C.CString(canRemove))
}

func CSgEditMembersNotify(connId int, chatId string, userIds string, remove bool, success bool, errText string) {
	C.SgEditMembersNotify(C.int(connId), C.CString(chatId), C.CString(userIds), C.int(BoolToInt(remove)), C.int(BoolToInt(success)), C.CString(errText))
}

func CSgJoinChatNotify(connId int, link string, success bool, chatId string, errText string) {
	C.SgJoinChatNotify(C.int(connId), C.CString(link), C.int(BoolToInt(success)), C.CString(chatId), C.CString(errText))
}

func CSgNewMessagesNotify(connId int, chatId string, msgId string, senderId string, text string, fromMe int, quotedId string, fileId string, filePath string, fileStatus int, timeSent int, isRead int, isEdited int) {
	C.SgNewMessagesNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.CString(senderId), C.CString(text), C.int(fromMe), C.CString(quotedId), C.CString(fileId), C.CString(filePath), C.int(fileStatus), C.int(timeSent), C.int(isRead), C.int(isEdited))
}

func CSgNewHistoryMessagesNotify(connId int, chatId string, msgId string, senderId string, text string, fromMe int, quotedId string, fileId string, filePath string, fileStatus int, timeSent int, isRead int, isEdited int, fromMsgId string, notify int) {
	C.SgNewHistoryMessagesNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.CString(senderId), C.CString(text), C.int(fromMe), C.CString(quotedId), C.CString(fileId), C.CString(filePath), C.int(fileStatus), C.int(timeSent), C.int(isRead), C.int(isEdited), C.CString(fromMsgId), C.int(notify))
}

func CSgNewStatusNotify(connId int, userId string, isOnline int, timeSeen int) {
	C.SgNewStatusNotify(C.int(connId), C.CString(userId), C.int(isOnline), C.int(timeSeen))
}

func CSgNewTypingNotify(connId int, chatId string, userId string, isTyping int) {
	C.SgNewTypingNotify(C.int(connId), C.CString(chatId), C.CString(userId), C.int(isTyping))
}

func CSgNewMessageStatusNotify(connId int, chatId string, msgId string, isRead int) {
	C.SgNewMessageStatusNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.int(isRead))
}

func CSgNewMessageFileNotify(connId int, chatId string, msgId string, fileId string, filePath string, fileStatus int, action int) {
	C.SgNewMessageFileNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.CString(fileId), C.CString(filePath), C.int(fileStatus), C.int(action))
}

func CSgNewMessageReactionNotify(connId int, chatId string, msgId string, senderId string, text string, fromMe int) {
	C.SgNewMessageReactionNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.CString(senderId), C.CString(text), C.int(fromMe))
}

func CSgDeleteChatNotify(connId int, chatId string) {
	C.SgDeleteChatNotify(C.int(connId), C.CString(chatId))
}

func CSgMoveChatNotify(connId int, chatId string, newChatId string) {
	C.SgMoveChatNotify(C.int(connId), C.CString(chatId), C.CString(newChatId))
}

func CSgDeleteMessageNotify(connId int, chatId string, msgId string, isOutgoing int) {
	C.SgDeleteMessageNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.int(isOutgoing))
}

func CSgNewMessageIsPinnedNotify(connId int, chatId string, msgId string, isPinned int, pinnedUntil int64) {
	C.SgNewMessageIsPinnedNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.int(isPinned), C.longlong(pinnedUntil))
}

func CSgPinMessageFailedNotify(connId int, chatId string, msgId string, err string) {
	C.SgPinMessageFailedNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.CString(err))
}

func CSgUpdateMuteNotify(connId int, chatId string, isMuted int) {
	C.SgUpdateMuteNotify(C.int(connId), C.CString(chatId), C.int(isMuted))
}

func CSgUpdateArchivedNotify(connId int, chatId string, isArchived int) {
	C.SgUpdateArchivedNotify(C.int(connId), C.CString(chatId), C.int(isArchived))
}

func CSgUpdatePinNotify(connId int, chatId string, isPinned int, timePinned int) {
	C.SgUpdatePinNotify(C.int(connId), C.CString(chatId), C.int(isPinned), C.int(timePinned))
}

func CSgReinit(connId int) {
	C.SgReinit(C.int(connId))
}

func CSgSetProtocolUiControl(connId int, isTakeControl int) {
	C.SgSetProtocolUiControl(C.int(connId), C.int(isTakeControl))
}

// keep in sync with AuthStep in protocol.h
const (
	AuthStepInput = 0
	AuthStepQr    = 1
	AuthStepInfo  = 2
	AuthStepError = 3
)

func CSgAuthIsCancelled(connId int) bool {
	return C.SgAuthIsCancelled(C.int(connId)) == 1
}

func CSgAuthShow(connId int, step int, message string, data string) {
	C.SgAuthShow(C.int(connId), C.int(step), C.CString(message), C.CString(data))
}

func CSgSetStatus(connId int, flags int) {
	C.SgSetStatus(C.int(connId), C.int(flags))
}

func CSgClearStatus(connId int, flags int) {
	C.SgClearStatus(C.int(connId), C.int(flags))
}

func CSgAppConfigGetNum(param string) int {
	return int(C.SgAppConfigGetNum(C.CString(param)))
}

func CSgAppConfigSetNum(param string, value int) {
	C.SgAppConfigSetNum(C.CString(param), C.int(value))
}

func CSgHasGui() int {
	return int(C.SgHasGui())
}

func LOG_TRACE(message string) {
	_, filename, lineNo, ok := runtime.Caller(1)
	if ok {
		filename = filepath.Base(filename)
	} else {
		filename = "???"
		lineNo = 0
	}

	C.SgLogTrace(C.CString(filename), C.int(lineNo), C.CString(message))
}

func LOG_DEBUG(message string) {
	_, filename, lineNo, ok := runtime.Caller(1)
	if ok {
		filename = filepath.Base(filename)
	} else {
		filename = "???"
		lineNo = 0
	}

	C.SgLogDebug(C.CString(filename), C.int(lineNo), C.CString(message))
}

func LOG_INFO(message string) {
	_, filename, lineNo, ok := runtime.Caller(1)
	if ok {
		filename = filepath.Base(filename)
	} else {
		filename = "???"
		lineNo = 0
	}

	C.SgLogInfo(C.CString(filename), C.int(lineNo), C.CString(message))
}

func LOG_WARNING(message string) {
	_, filename, lineNo, ok := runtime.Caller(1)
	if ok {
		filename = filepath.Base(filename)
	} else {
		filename = "???"
		lineNo = 0
	}

	C.SgLogWarning(C.CString(filename), C.int(lineNo), C.CString(message))
}

func LOG_ERROR(message string) {
	_, filename, lineNo, ok := runtime.Caller(1)
	if ok {
		filename = filepath.Base(filename)
	} else {
		filename = "???"
		lineNo = 0
	}

	C.SgLogError(C.CString(filename), C.int(lineNo), C.CString(message))
}
