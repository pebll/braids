// gowm_chatsync.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"context"
	"fmt"
	"time"

	"go.mau.fi/whatsmeow"
	"go.mau.fi/whatsmeow/appstate"
	"go.mau.fi/whatsmeow/proto/waE2E"
	"go.mau.fi/whatsmeow/proto/waSyncAction"
	"go.mau.fi/whatsmeow/types"
	"go.mau.fi/whatsmeow/types/events"
	"google.golang.org/protobuf/proto"
)

// Pinned messages, and the chat settings shared with the user's phone (app
// state): muted, marked as unread.

// WhatsApp's pins always end: after 24 hours, 7 or 30 days. The longest, as
// the other messengers' pins stay.
const pinDuration = 30 * 24 * time.Hour

// pinnedUntil: when the pin sent with msg ends (unix ms), 0 if it does not say
func pinnedUntil(sent time.Time, msg *waE2E.Message) int64 {
	seconds := msg.GetMessageContextInfo().GetMessageAddOnDurationInSecs()
	if seconds == 0 || msg.GetPinInChatMessage().GetType() != waE2E.PinInChatMessage_PIN_FOR_ALL {
		return 0
	}

	return sent.Add(time.Duration(seconds) * time.Second).UnixMilli()
}

// isMutedNow: a mute of the phone can have ended (e.g. "for 8 hours", seen late)
func isMutedNow(mute *waSyncAction.MuteAction, now time.Time) bool {
	end := mute.GetMuteEndTimestamp()
	return mute.GetMuted() && (end <= 0 || end > now.UnixMilli())
}

func buildPinMessage(client *whatsmeow.Client, chatJid types.JID, senderJid types.JID, msgId string, isPinned bool,
	now time.Time) *waE2E.Message {
	pinType := waE2E.PinInChatMessage_UNPIN_FOR_ALL
	seconds := uint32(0)
	if isPinned {
		pinType = waE2E.PinInChatMessage_PIN_FOR_ALL
		seconds = uint32(pinDuration / time.Second)
	}

	return &waE2E.Message{
		PinInChatMessage: &waE2E.PinInChatMessage{
			Key:               client.BuildMessageKey(chatJid, senderJid, msgId),
			Type:              pinType.Enum(),
			SenderTimestampMS: proto.Int64(now.UnixMilli()),
		},
		MessageContextInfo: &waE2E.MessageContextInfo{MessageAddOnDurationInSecs: proto.Uint32(seconds)},
	}
}

// mayEditGroup: whether self may change the group's info, which includes
// pinning messages
func mayEditGroup(group *types.GroupInfo, isSelf func(types.JID) bool) bool {
	if !group.IsLocked {
		return true
	}

	for _, member := range group.Participants {
		if isSelf(member.JID) && (member.IsAdmin || member.IsSuperAdmin) {
			return true
		}
	}

	return false
}

// WmPinMessage pins or unpins a message for everyone in the chat; a failure is
// told with CWmPinMessageFailedNotify.
func WmPinMessage(connId int, chatId string, senderId string, msgId string, isPinned int) int {
	client := GetClient(connId)
	if (client == nil) || (GetState(connId) != Connected) {
		CWmPinMessageFailedNotify(connId, chatId, msgId, "The account is not connected.")
		return -1
	}

	if IsLocalCallMsgId(msgId) {
		// made by braids, WhatsApp does not know it
		CWmPinMessageFailedNotify(connId, chatId, msgId, "This message can't be pinned.")
		return -1
	}

	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	chatJid, _ := types.ParseJID(chatId)
	senderJid, _ := types.ParseJID(senderId)
	if chatJid.Server == types.GroupServer {
		// the other members' apps would ignore the pin, without an error
		group, err := client.GetGroupInfo(ctx, chatJid)
		if err == nil && !mayEditGroup(group, func(jid types.JID) bool { return IsSelfUser(client, StrFromJid(jid)) }) {
			CWmPinMessageFailedNotify(connId, chatId, msgId, "Only admins can pin messages in this group.")
			return -1
		}
	}

	now := time.Now()
	msg := buildPinMessage(client, chatJid, senderJid, msgId, isPinned != 0, now)
	_, err := client.SendMessage(ctx, chatJid, msg)
	if err != nil {
		LOG_WARNING(fmt.Sprintf("pin message failed: %v", err))
		CWmPinMessageFailedNotify(connId, chatId, msgId, "Could not change the pinned messages.")
		return -1
	}

	CWmNewMessageIsPinnedNotify(connId, chatId, msgId, isPinned, pinnedUntil(now, msg))
	return 0
}

// WmMuteChat mutes a chat (always, not for a time) or unmutes it
func WmMuteChat(connId int, chatId string, isMuted int) int {
	client := GetClient(connId)
	if client == nil {
		LOG_WARNING("client is nil")
		return -1
	}

	chatJid, _ := types.ParseJID(chatId)
	err := client.SendAppState(context.TODO(), appstate.BuildMute(chatJid, isMuted != 0, 0))
	if err != nil {
		LOG_WARNING(fmt.Sprintf("mute chat failed: %v", err))
		return -1
	}

	CWmUpdateMuteNotify(connId, chatId, isMuted)
	return 0
}

// WmMarkUnread sets or clears the chat's "marked as unread"
func WmMarkUnread(connId int, chatId string, isUnread int) int {
	client := GetClient(connId)
	if client == nil {
		LOG_WARNING("client is nil")
		return -1
	}

	chatJid, _ := types.ParseJID(chatId)
	err := client.SendAppState(context.TODO(), appstate.BuildMarkChatAsRead(chatJid, isUnread == 0, time.Time{}, nil))
	if err != nil {
		LOG_WARNING(fmt.Sprintf("mark unread failed: %v", err))
		return -1
	}

	return 0
}

// HandleMarkChatAsRead: marked as unread, or read, on another device
func (handler *WmEventHandler) HandleMarkChatAsRead(mark *events.MarkChatAsRead) {
	client := GetClient(handler.connId)
	if client == nil || mark.Action == nil {
		return
	}

	chatId := GetChatId(client, &mark.JID, nil)
	CWmUpdateMarkedUnreadNotify(handler.connId, chatId, BoolToInt(!mark.Action.GetRead()))
}
