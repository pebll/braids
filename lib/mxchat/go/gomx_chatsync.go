// gomx_chatsync.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"context"
	"errors"
	"fmt"
	"slices"
	"strings"

	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"
	"maunium.net/go/mautrix/pushrules"
)

// Chat settings shared with the user's other clients: archived is the
// low-priority tag, muted a push rule of the room, marked as unread room
// account data. Pinned messages are the room's m.room.pinned_events.

// pinChanges: the messages pinned and unpinned between two pin lists
func pinChanges(before []id.EventID, after []id.EventID) (pinned []id.EventID, unpinned []id.EventID) {
	for _, eventID := range after {
		if !slices.Contains(before, eventID) {
			pinned = append(pinned, eventID)
		}
	}

	for _, eventID := range before {
		if !slices.Contains(after, eventID) {
			unpinned = append(unpinned, eventID)
		}
	}

	return pinned, unpinned
}

// emitPinChanges tells of pins changed since before. Caller must not hold
// conn.mu.
func (conn *MxConn) emitPinChanges(roomID id.RoomID, before []id.EventID) {
	conn.mu.Lock()
	after := conn.getRoom(roomID).PinnedMsgs
	conn.mu.Unlock()

	pinned, unpinned := pinChanges(before, after)
	for _, eventID := range pinned {
		CMxNewMessageIsPinnedNotify(conn.connId, string(roomID), string(eventID), 1)
	}

	for _, eventID := range unpinned {
		CMxNewMessageIsPinnedNotify(conn.connId, string(roomID), string(eventID), 0)
	}
}

// setPinned replaces the known pins of a room and tells of the changes
func (conn *MxConn) setPinned(roomID id.RoomID, pins []id.EventID) {
	conn.mu.Lock()
	ri := conn.getRoom(roomID)
	before := ri.PinnedMsgs
	ri.PinnedMsgs = pins
	conn.stateDirty = true
	conn.mu.Unlock()
	conn.emitPinChanges(roomID, before)
}

// setArchived and setMarkedUnread: same for the tag and the mark
func (conn *MxConn) setArchived(roomID id.RoomID, isArchived bool) {
	conn.mu.Lock()
	ri := conn.getRoom(roomID)
	changed := ri.Archived != isArchived
	ri.Archived = isArchived
	conn.stateDirty = conn.stateDirty || changed
	conn.mu.Unlock()
	if changed {
		CMxUpdateArchivedNotify(conn.connId, string(roomID), BoolToInt(isArchived))
	}
}

func (conn *MxConn) setMarkedUnread(roomID id.RoomID, isMarkedUnread bool) {
	conn.mu.Lock()
	ri := conn.getRoom(roomID)
	changed := ri.MarkedUnread != isMarkedUnread
	ri.MarkedUnread = isMarkedUnread
	conn.stateDirty = conn.stateDirty || changed
	conn.mu.Unlock()
	if changed {
		CMxUpdateMarkedUnreadNotify(conn.connId, string(roomID), BoolToInt(isMarkedUnread))
	}
}

// getPins fetches the pinned messages of a room, none if there never were any
func (conn *MxConn) getPins(ctx context.Context, roomID id.RoomID) ([]id.EventID, error) {
	var content event.PinnedEventsEventContent
	err := conn.client.StateEvent(ctx, roomID, event.StatePinnedEvents, "", &content)
	if err != nil && !errors.Is(err, mautrix.MNotFound) {
		return nil, err
	}

	return content.Pinned, nil
}

// loadChatSettings fetches what an incremental sync does not repeat: the push
// rules (not kept over a restart), and pins, tags and marks of the rooms known
// from before braids read those (fetched once).
func (conn *MxConn) loadChatSettings() {
	conn.mu.Lock()
	needRules := (conn.pushRules == nil)
	var rooms []id.RoomID
	for roomID, ri := range conn.state.Rooms {
		if !ri.SettingsKnown && !ri.IsInvite {
			rooms = append(rooms, roomID)
		}
	}
	conn.mu.Unlock()

	if needRules {
		ctx, cancel := conn.requestContext()
		rules, err := conn.client.GetPushRules(ctx)
		cancel()
		if err != nil {
			LOG_WARNING(fmt.Sprintf("get push rules failed: %v", err))
		} else {
			conn.mu.Lock()
			// a sync may have brought newer ones meanwhile
			if conn.pushRules == nil {
				conn.pushRules = rules
			}
			conn.mu.Unlock()
			conn.updateAllMuted(true)
		}
	}

	for _, roomID := range rooms {
		if conn.ctx.Err() != nil {
			return
		}
		conn.loadRoomSettings(roomID)
	}
}

func (conn *MxConn) loadRoomSettings(roomID id.RoomID) {
	ctx, cancel := conn.requestContext()
	defer cancel()
	pins, err := conn.getPins(ctx, roomID)
	if err != nil {
		LOG_DEBUG(fmt.Sprintf("get pinned messages failed: %v", err))
		return
	}

	tags, err := conn.client.GetTags(ctx, roomID)
	if err != nil {
		LOG_DEBUG(fmt.Sprintf("get tags failed: %v", err))
		return
	}

	var mark event.MarkedUnreadEventContent
	err = conn.client.GetRoomAccountData(ctx, roomID, event.AccountDataMarkedUnread.Type, &mark)
	if err != nil && !errors.Is(err, mautrix.MNotFound) {
		LOG_DEBUG(fmt.Sprintf("get unread mark failed: %v", err))
		return
	}

	conn.mu.Lock()
	conn.getRoom(roomID).SettingsKnown = true
	conn.stateDirty = true
	conn.mu.Unlock()

	_, isArchived := tags.Tags[event.RoomTagLowPriority]
	conn.setPinned(roomID, pins)
	conn.setArchived(roomID, isArchived)
	conn.setMarkedUnread(roomID, mark.Unread)
}

// MxPinMessage pins or unpins a message for everyone in the room; a failure
// is told with CMxPinMessageFailedNotify.
func MxPinMessage(connId int, chatId string, msgId string, isPinned int) int {
	conn := GetConn(connId)
	if conn == nil || !conn.isReady() {
		CMxPinMessageFailedNotify(connId, chatId, msgId, "The account is not connected.")
		return -1
	}

	if !strings.HasPrefix(msgId, "$") {
		// made by braids, the room does not know it
		CMxPinMessageFailedNotify(connId, chatId, msgId, "This message can't be pinned.")
		return -1
	}

	ctx, cancel := conn.requestContext()
	defer cancel()
	roomID := id.RoomID(chatId)
	eventID := id.EventID(msgId)

	// the list is replaced as a whole: from the server's, not the known one
	current, err := conn.getPins(ctx, roomID)
	if err == nil {
		pins := []id.EventID{}
		for _, pin := range current {
			if pin != eventID {
				pins = append(pins, pin)
			}
		}

		if isPinned == 1 {
			pins = append(pins, eventID)
		}

		_, err = conn.client.SendStateEvent(ctx, roomID, event.StatePinnedEvents, "",
			&event.PinnedEventsEventContent{Pinned: pins})
		if err == nil {
			conn.setPinned(roomID, pins)
			return 0
		}
	}

	LOG_WARNING(fmt.Sprintf("pin message failed: %v", err))
	message := "Could not change the pinned messages."
	if errors.Is(err, mautrix.MForbidden) {
		message = "You are not allowed to pin messages in this room."
	}
	CMxPinMessageFailedNotify(connId, chatId, msgId, message)
	return -1
}

// MxArchiveChat sets or removes the low-priority tag. A room is either that
// or a favourite, as in Element.
func MxArchiveChat(connId int, chatId string, isArchived int) int {
	conn := GetConn(connId)
	if conn == nil || !conn.isReady() {
		return -1
	}

	ctx, cancel := conn.requestContext()
	defer cancel()
	roomID := id.RoomID(chatId)
	var err error
	if isArchived == 1 {
		err = conn.client.AddTag(ctx, roomID, event.RoomTagLowPriority, 0.5)
	} else {
		err = conn.client.RemoveTag(ctx, roomID, event.RoomTagLowPriority)
	}

	if err != nil {
		LOG_WARNING(fmt.Sprintf("archive chat failed: %v", err))
		return -1
	}

	conn.setArchived(roomID, isArchived == 1)
	conn.mu.Lock()
	wasPinned := conn.getRoom(roomID).Pinned
	conn.mu.Unlock()
	if isArchived == 1 && wasPinned {
		return MxPinChat(connId, chatId, 0)
	}

	return 0
}

// isMuteRule: a rule of a room that keeps its messages from notifying
func isMuteRule(rule *pushrules.PushRule, roomID id.RoomID) bool {
	return rule != nil && rule.RuleID == string(roomID) && !rule.Actions.Should().Notify
}

// MxMuteChat mutes a room with a room rule: mentions still notify, as for
// muted chats in braids. Unmuting removes it, and the override rule with which
// Element mutes a room completely.
func MxMuteChat(connId int, chatId string, isMuted int) int {
	conn := GetConn(connId)
	if conn == nil || !conn.isReady() {
		return -1
	}

	ctx, cancel := conn.requestContext()
	defer cancel()
	roomID := id.RoomID(chatId)
	rules, err := conn.client.GetPushRules(ctx)
	if err != nil {
		LOG_WARNING(fmt.Sprintf("get push rules failed: %v", err))
		return -1
	}

	// also before muting: an old rule may be switched off
	if isMuteRule(rules.Room.Map[chatId], roomID) {
		err = conn.client.DeletePushRule(ctx, "global", pushrules.RoomRule, chatId)
	}

	if isMuted == 1 {
		if err == nil {
			err = conn.client.PutPushRule(ctx, "global", pushrules.RoomRule, chatId,
				&mautrix.ReqPutPushRule{Actions: []*pushrules.PushAction{}})
		}
	} else {
		for _, rule := range rules.Override {
			if err == nil && isMuteRule(rule, roomID) {
				err = conn.client.DeletePushRule(ctx, "global", pushrules.OverrideRule, chatId)
			}
		}
	}

	if err == nil {
		rules, err = conn.client.GetPushRules(ctx)
	}

	if err != nil {
		LOG_WARNING(fmt.Sprintf("mute chat failed: %v", err))
		return -1
	}

	conn.mu.Lock()
	conn.pushRules = rules
	conn.mu.Unlock()
	conn.updateAllMuted(true)
	CMxUpdateMuteNotify(connId, chatId, isMuted)
	return 0
}

// MxMarkUnread sets or clears the room's "marked as unread"
func MxMarkUnread(connId int, chatId string, isUnread int) int {
	conn := GetConn(connId)
	if conn == nil || !conn.isReady() {
		return -1
	}

	ctx, cancel := conn.requestContext()
	defer cancel()
	roomID := id.RoomID(chatId)
	err := conn.client.SetRoomAccountData(ctx, roomID, event.AccountDataMarkedUnread.Type,
		&event.MarkedUnreadEventContent{Unread: isUnread == 1})
	if err != nil {
		LOG_WARNING(fmt.Sprintf("mark unread failed: %v", err))
		return -1
	}

	conn.setMarkedUnread(roomID, isUnread == 1)
	return 0
}
