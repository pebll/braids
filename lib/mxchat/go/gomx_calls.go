// gomx_calls.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"fmt"
	"strings"

	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"
)

// Calls (VoIP v1, m.call.*) as messages for braidsd (#51): the invite is the
// message, "[Call:<voice|video>:<status>:<seconds>]", first "ringing"; answer,
// reject and hangup send it again with the outcome. History pages may bring
// the end of a call before its invite, so the state is kept per call id
// either way.

type callState struct {
	inviteID   id.EventID
	inviter    id.UserID
	inviteTs   int64
	video      bool
	answerTs   int64
	endTs      int64
	endSender  id.UserID
	endReason  string
	rejected   bool
	haveInvite bool
}

type callContent struct {
	CallID string `json:"call_id"`
	Reason string `json:"reason"`
	Offer  struct {
		SDP string `json:"sdp"`
	} `json:"offer"`
}

const maxCallStates = 500

func (conn *MxConn) callEvent(evt *event.Event) *OutMsg {
	var content callContent
	if err := rawContent(evt, &content); err != nil || content.CallID == "" {
		return nil
	}

	ts := int64(evt.Timestamp)
	key := string(evt.RoomID) + "\x01" + content.CallID

	conn.mu.Lock()
	defer conn.mu.Unlock()
	if conn.calls == nil || len(conn.calls) > maxCallStates {
		conn.calls = make(map[string]*callState)
	}

	st := conn.calls[key]
	if st == nil {
		st = &callState{}
		conn.calls[key] = st
	}

	switch evt.Type {
	case event.CallInvite:
		st.haveInvite = true
		st.inviteID = evt.ID
		st.inviter = evt.Sender
		st.inviteTs = ts
		st.video = strings.Contains(content.Offer.SDP, "m=video")
	case event.CallAnswer:
		if st.answerTs == 0 || ts < st.answerTs {
			st.answerTs = ts
		}
	case event.CallReject:
		st.rejected = true
		st.endTs = ts
		st.endSender = evt.Sender
	case event.CallHangup:
		st.endTs = ts
		st.endSender = evt.Sender
		st.endReason = content.Reason
	}

	if !st.haveInvite {
		return nil
	}

	status, seconds := st.outcome()
	kind := "voice"
	if st.video {
		kind = "video"
	}

	fromMe := st.inviter == conn.session.UserID
	isRead := fromMe || conn.isReadLocked(evt.RoomID, st.inviter, st.inviteTs)
	return &OutMsg{
		ChatID:   string(evt.RoomID),
		MsgID:    string(st.inviteID),
		SenderID: string(st.inviter),
		Text:     fmt.Sprintf("[Call:%s:%s:%d]", kind, status, seconds),
		TimeSent: st.inviteTs,
		FromMe:   fromMe,
		IsRead:   isRead,
	}
}

// outcome: ringing (not ended yet), answered (with its length), declined,
// missed (nobody answered in time) or cancelled (the caller hung up first)
func (st *callState) outcome() (string, int64) {
	if st.endTs == 0 {
		if st.answerTs > 0 {
			return "answered", 0
		}
		return "ringing", 0
	}

	if st.answerTs > 0 {
		seconds := int64(0)
		if st.endTs > st.answerTs {
			seconds = (st.endTs - st.answerTs + 500) / 1000
		}
		return "answered", seconds
	}

	switch {
	case st.rejected:
		return "declined", 0
	case st.endReason == string(event.CallHangupInviteTimeout):
		return "missed", 0
	case st.endSender != "" && st.endSender != st.inviter:
		return "declined", 0
	default:
		return "cancelled", 0
	}
}
