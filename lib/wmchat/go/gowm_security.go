// gowm_security.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"fmt"
	"time"

	"go.mau.fi/whatsmeow/types/events"
)

// The id of a local security notice (#82), see IsLocalCallMsgId.
const wmSecurityPrefix = "security:"

// HandleIdentityChange tells that a contact's security code changed (new
// phone, app reinstalled), in the chat with them; braidsd leaves it out when
// there is no such chat.
func (handler *WmEventHandler) HandleIdentityChange(evt *events.IdentityChange) {
	// noticed on a message of a linked device: not the contact's phone
	if evt.Implicit && evt.JID.Device != 0 {
		return
	}

	client := GetClient(handler.connId)
	if client == nil {
		return
	}

	jid := evt.JID.ToNonAD()
	userId := GetUserId(client, nil, &jid)
	if userId == "" || IsSelfUser(client, userId) {
		return
	}

	timestamp := evt.Timestamp
	if timestamp.IsZero() {
		timestamp = time.Now()
	}

	// the server's notice and a message with the new key may both tell: one
	// message per hour
	msgId := fmt.Sprintf("%s%s:%d", wmSecurityPrefix, userId, timestamp.Unix()/3600)
	CWmNewMessagesNotify(handler.connId, userId, msgId, userId, "[Security number changed]", BoolToInt(false), "", "", "",
		FileStatusNone, int(timestamp.Unix()), BoolToInt(false), BoolToInt(false))
}
