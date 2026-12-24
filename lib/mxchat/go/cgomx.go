// cgomx.go
//
// Copyright (c) 2026 Kristofer Berggren
// All rights reserved.
//
// nchat is distributed under the MIT license, see LICENSE for details.

package main

// #cgo linux LDFLAGS: -Wl,-unresolved-symbols=ignore-all
// #cgo darwin LDFLAGS: -Wl,-undefined,dynamic_lookup
// #include <stdlib.h>
// extern void MxNewContactsNotify(int p_ConnId, char* p_Id, char* p_Name, int p_IsSelf, int p_Notify);
// extern void MxNewChatsNotify(int p_ConnId, char* p_ChatId, int p_IsUnread, int p_IsMuted, int p_IsPinned, int p_IsArchived, int p_IsInvite, long long p_LastMessageTime);
// extern void MxNewMessagesNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, char* p_SenderId, char* p_Text, int p_FromMe, char* p_QuotedId, char* p_FileId, char* p_FilePath, int p_FileStatus, long long p_TimeSent, int p_IsRead, int p_IsEdited, int p_IsPinned, int p_Batch, char* p_Poll);
// extern void MxNewPollNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, char* p_VoterId, char* p_OptionIdsJson, int p_Closed);
// extern void MxNewMessagesBatchDone(int p_ConnId, char* p_ChatId, char* p_FromMsgId);
// extern void MxNewMessageStatusNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, int p_IsRead);
// extern void MxNewMessageFileNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, char* p_FileId, char* p_FilePath, int p_FileStatus, int p_Action);
// extern void MxNewMessageReactionNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, char* p_SenderId, char* p_Text, int p_FromMe);
// extern void MxNewTypingNotify(int p_ConnId, char* p_ChatId, char* p_UserId, int p_IsTyping);
// extern void MxNewStatusNotify(int p_ConnId, char* p_UserId, int p_IsOnline, long long p_TimeSeen);
// extern void MxNewGroupMembersNotify(int p_ConnId, char* p_ChatId, char* p_MembersJson, int p_CanAdd, char* p_CanRemove);
// extern void MxNewAvatarNotify(int p_ConnId, char* p_Id, char* p_FilePath, int p_Full);
// extern void MxNewDescriptionNotify(int p_ConnId, char* p_Id, char* p_Description);
// extern void MxJoinChatNotify(int p_ConnId, char* p_Link, int p_Success, char* p_ChatId, char* p_Error);
// extern void MxCreateGroupNotify(int p_ConnId, char* p_Name, int p_Success, char* p_ChatId, char* p_Error);
// extern void MxEditMembersNotify(int p_ConnId, char* p_ChatId, char* p_UserIds, int p_Remove, int p_Success, char* p_Error);
// extern void MxSetDescriptionNotify(int p_ConnId, char* p_ChatId, char* p_Description, int p_Success, char* p_Error);
// extern void MxDeleteChatNotify(int p_ConnId, char* p_ChatId);
// extern void MxDeleteMessageNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, int p_IsOutgoing);
// extern void MxUpdateMuteNotify(int p_ConnId, char* p_ChatId, int p_IsMuted);
// extern void MxUpdateArchivedNotify(int p_ConnId, char* p_ChatId, int p_IsArchived);
// extern void MxUpdateMarkedUnreadNotify(int p_ConnId, char* p_ChatId, int p_IsMarkedUnread);
// extern void MxNewMessageIsPinnedNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, int p_IsPinned);
// extern void MxPinMessageFailedNotify(int p_ConnId, char* p_ChatId, char* p_MsgId, char* p_Error);
// extern void MxUpdatePinNotify(int p_ConnId, char* p_ChatId, int p_IsPinned, long long p_TimePinned);
// extern void MxCreateChatNotify(int p_ConnId, char* p_ChatId, int p_Success);
// extern void MxRecoveryPrompt(int p_ConnId);
// extern void MxRecoveryPromptNow(int p_ConnId);
// extern void MxSecurityStatus(int p_ConnId, int p_Verified);
// extern void MxVerificationNotify(int p_ConnId, char* p_TxnId, char* p_State, char* p_OtherDevice, char* p_Emojis, char* p_Reason);
// extern void MxReportError(int p_ConnId, char* p_Message);
// extern void MxSetStatus(int p_ConnId, int p_Flags);
// extern void MxClearStatus(int p_ConnId, int p_Flags);
// extern void MxLogTrace(char* p_Filename, int p_LineNo, char* p_Message);
// extern void MxLogDebug(char* p_Filename, int p_LineNo, char* p_Message);
// extern void MxLogInfo(char* p_Filename, int p_LineNo, char* p_Message);
// extern void MxLogWarning(char* p_Filename, int p_LineNo, char* p_Message);
// extern void MxLogError(char* p_Filename, int p_LineNo, char* p_Message);
import "C"

import (
	"path/filepath"
	"runtime"
)

// Exported functions (C++ -> Go). Strings returned as *C.char are malloc'd and
// must be freed by the caller.

//export CMxInit
func CMxInit(path *C.char) int {
	return MxInit(C.GoString(path))
}

//export CMxCleanup
func CMxCleanup(connId int) int {
	return MxCleanup(connId)
}

//export CMxGetVersion
func CMxGetVersion() *C.char {
	return C.CString(MxGetVersion())
}

//export CMxNormalizeUserId
func CMxNormalizeUserId(userId *C.char) *C.char {
	return C.CString(MxNormalizeUserId(C.GoString(userId)))
}

//export CMxDiscoverHomeserver
func CMxDiscoverHomeserver(userId *C.char) *C.char {
	return C.CString(MxDiscoverHomeserver(C.GoString(userId)))
}

//export CMxLoginFlows
func CMxLoginFlows(homeserver *C.char) *C.char {
	return C.CString(MxLoginFlows(C.GoString(homeserver)))
}

//export CMxSsoStart
func CMxSsoStart(connId int, homeserver *C.char) *C.char {
	return C.CString(MxSsoStart(connId, C.GoString(homeserver)))
}

//export CMxSsoWait
func CMxSsoWait(connId int, timeoutMs int) *C.char {
	return C.CString(MxSsoWait(connId, timeoutMs))
}

//export CMxSsoStop
func CMxSsoStop(connId int) {
	MxSsoStop(connId)
}

//export CMxSetupLoginToken
func CMxSetupLoginToken(connId int, homeserver *C.char, token *C.char) *C.char {
	return C.CString(MxSetupLoginToken(connId, C.GoString(homeserver), C.GoString(token)))
}

//export CMxSetupLogin
func CMxSetupLogin(connId int, homeserver *C.char, userId *C.char, password *C.char) *C.char {
	return C.CString(MxSetupLogin(connId, C.GoString(homeserver), C.GoString(userId), C.GoString(password)))
}

//export CMxLogin
func CMxLogin(connId int) int {
	return MxLogin(connId)
}

//export CMxUnlink
func CMxUnlink(connId int) int {
	return MxUnlink(connId)
}

//export CMxLogout
func CMxLogout(connId int) int {
	return MxLogout(connId)
}

//export CMxWaitReady
func CMxWaitReady(connId int, timeoutSec int) int {
	return MxWaitReady(connId, timeoutSec)
}

//export CMxGetSelfId
func CMxGetSelfId(connId int) *C.char {
	return C.CString(MxGetSelfId(connId))
}

//export CMxIsGroupChat
func CMxIsGroupChat(connId int, chatId *C.char) int {
	return MxIsGroupChat(connId, C.GoString(chatId))
}

//export CMxNeedsRecovery
func CMxNeedsRecovery(connId int) int {
	return MxNeedsRecovery(connId)
}

//export CMxRecover
func CMxRecover(connId int, key *C.char) *C.char {
	return C.CString(MxRecover(connId, C.GoString(key)))
}

//export CMxVerify
func CMxVerify(connId int, action *C.char, txnId *C.char) *C.char {
	return C.CString(MxVerify(connId, C.GoString(action), C.GoString(txnId)))
}

//export CMxPromptRecoveryNow
func CMxPromptRecoveryNow(connId int) {
	// the prompt waits for the user: not on the caller's thread
	go C.MxRecoveryPromptNow(C.int(connId))
}

//export CMxSendSecurityStatus
func CMxSendSecurityStatus(connId int) {
	if conn := GetConn(connId); conn != nil {
		go conn.sendSecurityStatus()
	}
}

//export CMxGetChats
func CMxGetChats(connId int) int {
	return MxGetChats(connId)
}

//export CMxGetContacts
func CMxGetContacts(connId int) int {
	return MxGetContacts(connId)
}

//export CMxGetMessages
func CMxGetMessages(connId int, chatId *C.char, fromMsgId *C.char, limit int) int {
	return MxGetMessages(connId, C.GoString(chatId), C.GoString(fromMsgId), limit)
}

//export CMxSendMessage
func CMxSendMessage(connId int, chatId *C.char, text *C.char, quotedId *C.char, filePath *C.char, fileType *C.char, editMsgId *C.char, mentionsJson *C.char) int {
	return MxSendMessage(connId, C.GoString(chatId), C.GoString(text), C.GoString(quotedId), C.GoString(filePath), C.GoString(fileType), C.GoString(editMsgId), C.GoString(mentionsJson))
}

//export CMxMarkMessageRead
func CMxMarkMessageRead(connId int, chatId *C.char, msgId *C.char) int {
	return MxMarkMessageRead(connId, C.GoString(chatId), C.GoString(msgId))
}

//export CMxDeleteMessage
func CMxDeleteMessage(connId int, chatId *C.char, msgId *C.char) int {
	return MxDeleteMessage(connId, C.GoString(chatId), C.GoString(msgId))
}

//export CMxDeleteChat
func CMxDeleteChat(connId int, chatId *C.char) int {
	return MxDeleteChat(connId, C.GoString(chatId))
}

//export CMxPinChat
func CMxPinChat(connId int, chatId *C.char, isPinned int) int {
	return MxPinChat(connId, C.GoString(chatId), isPinned)
}

//export CMxPinMessage
func CMxPinMessage(connId int, chatId *C.char, msgId *C.char, isPinned int) int {
	return MxPinMessage(connId, C.GoString(chatId), C.GoString(msgId), isPinned)
}

//export CMxArchiveChat
func CMxArchiveChat(connId int, chatId *C.char, isArchived int) int {
	return MxArchiveChat(connId, C.GoString(chatId), isArchived)
}

//export CMxMuteChat
func CMxMuteChat(connId int, chatId *C.char, isMuted int) int {
	return MxMuteChat(connId, C.GoString(chatId), isMuted)
}

//export CMxMarkUnread
func CMxMarkUnread(connId int, chatId *C.char, isUnread int) int {
	return MxMarkUnread(connId, C.GoString(chatId), isUnread)
}

//export CMxSendTyping
func CMxSendTyping(connId int, chatId *C.char, isTyping int) int {
	return MxSendTyping(connId, C.GoString(chatId), isTyping)
}

//export CMxSendStatus
func CMxSendStatus(connId int, isOnline int) int {
	return MxSendStatus(connId, isOnline)
}

//export CMxGetStatus
func CMxGetStatus(connId int, userId *C.char) int {
	return MxGetStatus(connId, C.GoString(userId))
}

//export CMxSendPoll
func CMxSendPoll(connId int, chatId *C.char, pollJson *C.char) int {
	return MxSendPoll(connId, C.GoString(chatId), C.GoString(pollJson))
}

//export CMxVotePoll
func CMxVotePoll(connId int, chatId *C.char, msgId *C.char, optionIdsJson *C.char) int {
	return MxVotePoll(connId, C.GoString(chatId), C.GoString(msgId), C.GoString(optionIdsJson))
}

//export CMxSendReaction
func CMxSendReaction(connId int, chatId *C.char, msgId *C.char, emoji *C.char) int {
	return MxSendReaction(connId, C.GoString(chatId), C.GoString(msgId), C.GoString(emoji))
}

//export CMxDownloadFile
func CMxDownloadFile(connId int, chatId *C.char, msgId *C.char, fileId *C.char, action int) int {
	return MxDownloadFile(connId, C.GoString(chatId), C.GoString(msgId), C.GoString(fileId), action)
}

//export CMxGetAvatar
func CMxGetAvatar(connId int, avatarId *C.char, full int) int {
	return MxGetAvatar(connId, C.GoString(avatarId), full != 0)
}

//export CMxReconnect
func CMxReconnect(connId int) int {
	return MxReconnect(connId)
}

//export CMxJoinChat
func CMxJoinChat(connId int, link *C.char) int {
	return MxJoinChat(connId, C.GoString(link))
}

//export CMxCreateGroup
func CMxCreateGroup(connId int, name *C.char, userIds *C.char) int {
	return MxCreateGroup(connId, C.GoString(name), C.GoString(userIds))
}

//export CMxSetDescription
func CMxSetDescription(connId int, chatId *C.char, description *C.char) int {
	return MxSetDescription(connId, C.GoString(chatId), C.GoString(description))
}

//export CMxEditMembers
func CMxEditMembers(connId int, chatId *C.char, userIds *C.char, remove int) int {
	return MxEditMembers(connId, C.GoString(chatId), C.GoString(userIds), remove != 0)
}

//export CMxGetDescription
func CMxGetDescription(connId int, id *C.char) int {
	return MxGetDescription(connId, C.GoString(id))
}

//export CMxGetGroupMembers
func CMxGetGroupMembers(connId int, chatId *C.char) int {
	return MxGetGroupMembers(connId, C.GoString(chatId))
}

//export CMxCreateChat
func CMxCreateChat(connId int, userId *C.char) int {
	return MxCreateChat(connId, C.GoString(userId))
}

// Callbacks (Go -> C++). The C++ side frees all passed strings.

func CMxNewContactsNotify(connId int, userId string, name string, isSelf int, notify int) {
	C.MxNewContactsNotify(C.int(connId), C.CString(userId), C.CString(name), C.int(isSelf), C.int(notify))
}

func CMxNewChatsNotify(connId int, chatId string, isUnread int, isMuted int, isPinned int, isArchived int, isInvite int, lastMessageTime int64) {
	C.MxNewChatsNotify(C.int(connId), C.CString(chatId), C.int(isUnread), C.int(isMuted), C.int(isPinned), C.int(isArchived), C.int(isInvite), C.longlong(lastMessageTime))
}

func CMxNewMessagesNotify(connId int, chatId string, msgId string, senderId string, text string, fromMe int, quotedId string, fileId string, filePath string, fileStatus int, timeSent int64, isRead int, isEdited int, isPinned int, batch int, poll string) {
	C.MxNewMessagesNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.CString(senderId), C.CString(text), C.int(fromMe), C.CString(quotedId), C.CString(fileId), C.CString(filePath), C.int(fileStatus), C.longlong(timeSent), C.int(isRead), C.int(isEdited), C.int(isPinned), C.int(batch), C.CString(poll))
}

func CMxNewPollNotify(connId int, chatId string, msgId string, voterId string, optionIdsJson string, closed int) {
	C.MxNewPollNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.CString(voterId), C.CString(optionIdsJson), C.int(closed))
}

func CMxNewMessagesBatchDone(connId int, chatId string, fromMsgId string) {
	C.MxNewMessagesBatchDone(C.int(connId), C.CString(chatId), C.CString(fromMsgId))
}

func CMxNewMessageStatusNotify(connId int, chatId string, msgId string, isRead int) {
	C.MxNewMessageStatusNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.int(isRead))
}

func CMxNewMessageFileNotify(connId int, chatId string, msgId string, fileId string, filePath string, fileStatus int, action int) {
	C.MxNewMessageFileNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.CString(fileId), C.CString(filePath), C.int(fileStatus), C.int(action))
}

func CMxNewMessageReactionNotify(connId int, chatId string, msgId string, senderId string, text string, fromMe int) {
	C.MxNewMessageReactionNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.CString(senderId), C.CString(text), C.int(fromMe))
}

func CMxNewTypingNotify(connId int, chatId string, userId string, isTyping int) {
	C.MxNewTypingNotify(C.int(connId), C.CString(chatId), C.CString(userId), C.int(isTyping))
}

func CMxNewStatusNotify(connId int, userId string, isOnline int, timeSeen int64) {
	C.MxNewStatusNotify(C.int(connId), C.CString(userId), C.int(isOnline), C.longlong(timeSeen))
}

// canRemove: user ids, one per line
func CMxNewGroupMembersNotify(connId int, chatId string, membersJson string, canAdd bool, canRemove string) {
	C.MxNewGroupMembersNotify(C.int(connId), C.CString(chatId), C.CString(membersJson), C.int(BoolToInt(canAdd)), C.CString(canRemove))
}

func CMxNewAvatarNotify(connId int, avatarId string, filePath string, full bool) {
	fullInt := 0
	if full {
		fullInt = 1
	}
	C.MxNewAvatarNotify(C.int(connId), C.CString(avatarId), C.CString(filePath), C.int(fullInt))
}

func CMxJoinChatNotify(connId int, link string, success bool, chatId string, errText string) {
	C.MxJoinChatNotify(C.int(connId), C.CString(link), C.int(BoolToInt(success)), C.CString(chatId), C.CString(errText))
}

func CMxCreateGroupNotify(connId int, name string, success bool, chatId string, errText string) {
	C.MxCreateGroupNotify(C.int(connId), C.CString(name), C.int(BoolToInt(success)), C.CString(chatId), C.CString(errText))
}

// userIds: one per line
func CMxEditMembersNotify(connId int, chatId string, userIds string, remove bool, success bool, errText string) {
	C.MxEditMembersNotify(C.int(connId), C.CString(chatId), C.CString(userIds), C.int(BoolToInt(remove)), C.int(BoolToInt(success)), C.CString(errText))
}

func CMxSetDescriptionNotify(connId int, chatId string, description string, success bool, errText string) {
	C.MxSetDescriptionNotify(C.int(connId), C.CString(chatId), C.CString(description), C.int(BoolToInt(success)), C.CString(errText))
}

func CMxNewDescriptionNotify(connId int, id string, description string) {
	C.MxNewDescriptionNotify(C.int(connId), C.CString(id), C.CString(description))
}

func CMxDeleteChatNotify(connId int, chatId string) {
	C.MxDeleteChatNotify(C.int(connId), C.CString(chatId))
}

func CMxDeleteMessageNotify(connId int, chatId string, msgId string, isOutgoing int) {
	C.MxDeleteMessageNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.int(isOutgoing))
}

func CMxUpdateMuteNotify(connId int, chatId string, isMuted int) {
	C.MxUpdateMuteNotify(C.int(connId), C.CString(chatId), C.int(isMuted))
}

func CMxUpdateArchivedNotify(connId int, chatId string, isArchived int) {
	C.MxUpdateArchivedNotify(C.int(connId), C.CString(chatId), C.int(isArchived))
}

func CMxUpdateMarkedUnreadNotify(connId int, chatId string, isMarkedUnread int) {
	C.MxUpdateMarkedUnreadNotify(C.int(connId), C.CString(chatId), C.int(isMarkedUnread))
}

func CMxNewMessageIsPinnedNotify(connId int, chatId string, msgId string, isPinned int) {
	C.MxNewMessageIsPinnedNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.int(isPinned))
}

func CMxPinMessageFailedNotify(connId int, chatId string, msgId string, err string) {
	C.MxPinMessageFailedNotify(C.int(connId), C.CString(chatId), C.CString(msgId), C.CString(err))
}

func CMxUpdatePinNotify(connId int, chatId string, isPinned int, timePinned int64) {
	C.MxUpdatePinNotify(C.int(connId), C.CString(chatId), C.int(isPinned), C.longlong(timePinned))
}

func CMxCreateChatNotify(connId int, chatId string, success int) {
	C.MxCreateChatNotify(C.int(connId), C.CString(chatId), C.int(success))
}

func CMxRecoveryPrompt(connId int) {
	C.MxRecoveryPrompt(C.int(connId))
}

func CMxSecurityStatus(connId int, verified bool) {
	C.MxSecurityStatus(C.int(connId), C.int(BoolToInt(verified)))
}

func CMxVerificationNotify(connId int, txnId string, state string, otherDevice string, emojis string, reason string) {
	C.MxVerificationNotify(C.int(connId), C.CString(txnId), C.CString(state), C.CString(otherDevice), C.CString(emojis),
		C.CString(reason))
}

func CMxReportError(connId int, message string) {
	C.MxReportError(C.int(connId), C.CString(message))
}

func CMxSetStatus(connId int, flags int) {
	C.MxSetStatus(C.int(connId), C.int(flags))
}

func CMxClearStatus(connId int, flags int) {
	C.MxClearStatus(C.int(connId), C.int(flags))
}

func callerInfo() (*C.char, C.int) {
	_, filename, lineNo, ok := runtime.Caller(2)
	if ok {
		filename = filepath.Base(filename)
	} else {
		filename = "???"
		lineNo = 0
	}

	return C.CString(filename), C.int(lineNo)
}

// Log functions. Never pass secrets (tokens, passwords, keys) or message
// plaintext to these, at any level.

func LOG_TRACE(message string) {
	filename, lineNo := callerInfo()
	C.MxLogTrace(filename, lineNo, C.CString(message))
}

func LOG_DEBUG(message string) {
	filename, lineNo := callerInfo()
	C.MxLogDebug(filename, lineNo, C.CString(message))
}

func LOG_INFO(message string) {
	filename, lineNo := callerInfo()
	C.MxLogInfo(filename, lineNo, C.CString(message))
}

func LOG_WARNING(message string) {
	filename, lineNo := callerInfo()
	C.MxLogWarning(filename, lineNo, C.CString(message))
}

func LOG_ERROR(message string) {
	filename, lineNo := callerInfo()
	C.MxLogError(filename, lineNo, C.CString(message))
}
