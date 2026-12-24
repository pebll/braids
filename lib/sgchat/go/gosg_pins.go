// gosg_pins.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"context"
	"fmt"
	"strconv"
	"time"

	"github.com/google/uuid"
	"go.mau.fi/mautrix-signal/pkg/signalmeow"
	"go.mau.fi/mautrix-signal/pkg/signalmeow/protobuf/signalpb"
	"go.mau.fi/mautrix-signal/pkg/signalmeow/types"
	"google.golang.org/protobuf/proto"
)

// Pinned messages: a pin names the message by its author and sent timestamp,
// and lasts forever or for some time.

// pinnedUntil: when a pin made at timeSent (unix s) ends (unix ms), 0: forever
func pinnedUntil(timeSent int, pin *signalpb.DataMessage_PinMessage) int64 {
	if pin.GetPinDurationForever() || pin.GetPinDurationSeconds() == 0 {
		return 0
	}

	return (int64(timeSent) + int64(pin.GetPinDurationSeconds())) * 1000
}

// handlePin handles a message that pins or unpins another one; false if msg is
// none.
func (handler *SgEventHandler) handlePin(chatId string, timeSent int, msg *signalpb.DataMessage) bool {
	if pin := msg.GetPinMessage(); pin != nil {
		CSgNewMessageIsPinnedNotify(handler.connId, chatId, fmt.Sprintf("%d", pin.GetTargetSentTimestamp()), 1,
			pinnedUntil(timeSent, pin))
		return true
	}

	if unpin := msg.GetUnpinMessage(); unpin != nil {
		CSgNewMessageIsPinnedNotify(handler.connId, chatId, fmt.Sprintf("%d", unpin.GetTargetSentTimestamp()), 0, 0)
		return true
	}

	return false
}

func buildPinMessage(author uuid.UUID, targetTimestamp uint64, isPinned bool, now time.Time) *signalpb.DataMessage {
	msg := &signalpb.DataMessage{Timestamp: proto.Uint64(uint64(now.UnixMilli()))}
	if isPinned {
		msg.PinMessage = &signalpb.DataMessage_PinMessage{
			TargetAuthorAciBinary: author[:],
			TargetSentTimestamp:   proto.Uint64(targetTimestamp),
			PinDuration:           &signalpb.DataMessage_PinMessage_PinDurationForever{PinDurationForever: true},
		}
	} else {
		msg.UnpinMessage = &signalpb.DataMessage_UnpinMessage{
			TargetAuthorAciBinary: author[:],
			TargetSentTimestamp:   proto.Uint64(targetTimestamp),
		}
	}

	return msg
}

// mayEditGroup: whether self may change the group's info, which includes
// pinning messages
func mayEditGroup(group *signalmeow.Group, self uuid.UUID) bool {
	if group.AccessControl == nil || group.AccessControl.Attributes != signalmeow.AccessControl_ADMINISTRATOR {
		return true
	}

	for _, member := range group.Members {
		if member.ACI == self {
			return member.Role == signalmeow.GroupMember_ADMINISTRATOR
		}
	}

	return false
}

// SgPinMessage pins or unpins a message for everyone in the chat; a failure is
// told with CSgPinMessageFailedNotify.
func SgPinMessage(connId int, chatId string, senderId string, msgId string, isPinned int) int {
	client := GetClient(connId)
	device := GetDevice(connId)
	if client == nil || device == nil || GetState(connId) != Connected {
		CSgPinMessageFailedNotify(connId, chatId, msgId, "The account is not connected.")
		return -1
	}

	targetTimestamp, err := strconv.ParseUint(msgId, 10, 64)
	author := StringToUUID(senderId)
	if err != nil || author == uuid.Nil {
		// e.g. a call message made by braids, Signal does not know it
		CSgPinMessageFailedNotify(connId, chatId, msgId, "This message can't be pinned.")
		return -1
	}

	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	if StringToServiceID(chatId).IsEmpty() {
		// the other members' apps would ignore the pin, without an error
		group, _, err := client.RetrieveGroupByID(ctx, types.GroupIdentifier(chatId), 0)
		if err == nil && group != nil && !mayEditGroup(group, device.ACI) {
			CSgPinMessageFailedNotify(connId, chatId, msgId, "Only admins can pin messages in this group.")
			return -1
		}
	}

	if err := sendDataMessage(ctx, client, chatId, buildPinMessage(author, targetTimestamp, isPinned == 1, time.Now())); err != nil {
		LOG_WARNING(fmt.Sprintf("pin message failed: %v", err))
		CSgPinMessageFailedNotify(connId, chatId, msgId, "Could not change the pinned messages.")
		return -1
	}

	CSgNewMessageIsPinnedNotify(connId, chatId, msgId, isPinned, 0)
	return 0
}
