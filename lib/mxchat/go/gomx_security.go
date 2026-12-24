// gomx_security.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"context"
	"fmt"
	"strings"
	"time"

	"maunium.net/go/mautrix/id"
)

// A contact's encryption identity is their cross-signing master key. When it
// changes (identity reset, or someone else took over the account), the direct
// chats with them get a local message (#82).

const mxSecurityPrefix = "security:"

func isSecurityMsgId(msgId string) bool {
	return strings.HasPrefix(msgId, mxSecurityPrefix)
}

// identityChanged compares a master key with the one known before; without
// one (known ""), with the first key seen when useFirst is set.
func identityChanged(known id.Ed25519, key id.CrossSigningKey, useFirst bool) bool {
	if known == "" {
		return useFirst && key.First != "" && key.First != key.Key
	}

	return known != key.Key
}

// checkIdentities looks at the master keys of the given users that have a
// direct chat, after the sync has updated them.
func (conn *MxConn) checkIdentities(ctx context.Context, userIDs []id.UserID, initial bool) {
	for _, userID := range userIDs {
		if userID == conn.session.UserID {
			continue
		}

		var rooms []id.RoomID
		conn.mu.Lock()
		for roomID, ri := range conn.state.Rooms {
			if conn.directPartner(roomID, ri) == userID {
				rooms = append(rooms, roomID)
			}
		}
		conn.mu.Unlock()
		if len(rooms) == 0 {
			continue
		}

		keys, err := conn.crypto.Machine().CryptoStore.GetCrossSigningKeys(ctx, userID)
		if err != nil {
			LOG_WARNING(fmt.Sprintf("get identity failed: %v", err))
			continue
		}

		master, ok := keys[id.XSUsageMaster]
		if !ok || master.Key == "" {
			continue
		}

		conn.mu.Lock()
		if conn.state.MasterKeys == nil {
			conn.state.MasterKeys = make(map[id.UserID]id.Ed25519)
		}
		known := conn.state.MasterKeys[userID]
		if known != master.Key {
			conn.state.MasterKeys[userID] = master.Key
			conn.stateDirty = true
		}
		conn.mu.Unlock()

		if !identityChanged(known, master, !initial) {
			continue
		}

		LOG_INFO("the identity of a contact changed")
		now := time.Now().UnixMilli()
		for _, roomID := range rooms {
			conn.emitMessage(&OutMsg{
				ChatID:     string(roomID),
				MsgID:      fmt.Sprintf("%s%s:%d", mxSecurityPrefix, roomID, now),
				SenderID:   string(userID),
				Text:       "[Security number changed]",
				FileStatus: FileStatusNone,
				TimeSent:   now,
			}, 0)
		}
	}
}

// directPartner returns the other person of a direct chat, "" for groups.
// A chat may be direct by its invite only, not in the account's list. Caller
// holds conn.mu.
func (conn *MxConn) directPartner(roomID id.RoomID, ri *RoomInfo) id.UserID {
	if userID, ok := conn.directs[roomID]; ok {
		return userID
	}

	if ri.IsDirect && len(ri.Heroes) == 1 {
		return ri.Heroes[0]
	}

	return ""
}

// directUsers returns the users with a direct chat.
func (conn *MxConn) directUsers() []id.UserID {
	conn.mu.Lock()
	defer conn.mu.Unlock()
	seen := make(map[id.UserID]bool)
	var users []id.UserID
	for roomID, ri := range conn.state.Rooms {
		userID := conn.directPartner(roomID, ri)
		if userID != "" && !seen[userID] {
			seen[userID] = true
			users = append(users, userID)
		}
	}
	return users
}
