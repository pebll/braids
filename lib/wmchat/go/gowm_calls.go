// gowm_calls.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"fmt"
	"strings"
	"sync"
	"time"

	"go.mau.fi/whatsmeow/proto/waE2E"
	"go.mau.fi/whatsmeow/types"
	"go.mau.fi/whatsmeow/types/events"
)

// Calls as messages for braidsd (#51): "[Call:<voice|video>:<status>:<seconds>]".
//
// A call this device sees ring (CallOffer) becomes a local message "call:<id>"
// in the caller's chat, first "ringing", sent again with the outcome when the
// call is accepted (on any device) and ends. Call log messages (CallLogMessage,
// sent by the phone) are turned into the same text.

type wmCallState struct {
	chatId   string
	senderId string
	msgId    string
	video    bool
	start    time.Time
	accepted time.Time
}

var (
	wmCallsMutex sync.Mutex
	wmCalls      = make(map[string]*wmCallState) // connId/call id -> state
)

const wmCallPrefix = "call:"

// IsLocalCallMsgId: a call message or security notice made here, unknown to WhatsApp (no read
// receipts, reactions or deletes are sent for it)
func IsLocalCallMsgId(msgId string) bool {
	return strings.HasPrefix(msgId, wmCallPrefix) || strings.HasPrefix(msgId, wmSecurityPrefix)
}

func wmCallKey(connId int, callId string) string {
	return fmt.Sprintf("%d/%s", connId, callId)
}

func (handler *WmEventHandler) HandleCallOffer(meta types.BasicCallMeta, video bool) {
	client := GetClient(handler.connId)
	if client == nil || meta.CallID == "" {
		return
	}

	caller := meta.CallCreator
	if caller.IsEmpty() {
		caller = meta.From
	}

	chatJid := caller
	if !meta.GroupJID.IsEmpty() {
		chatJid = meta.GroupJID
	}

	st := &wmCallState{
		chatId:   GetChatId(client, &chatJid, &caller),
		senderId: GetUserId(client, &chatJid, &caller),
		msgId:    wmCallPrefix + meta.CallID,
		video:    video,
		start:    meta.Timestamp,
	}
	if st.start.IsZero() {
		st.start = time.Now()
	}

	wmCallsMutex.Lock()
	if len(wmCalls) > 500 {
		wmCalls = make(map[string]*wmCallState)
	}
	wmCalls[wmCallKey(handler.connId, meta.CallID)] = st
	wmCallsMutex.Unlock()

	handler.emitCall(st, "ringing", 0)
}

func (handler *WmEventHandler) HandleCallAccept(meta types.BasicCallMeta) {
	wmCallsMutex.Lock()
	st := wmCalls[wmCallKey(handler.connId, meta.CallID)]
	if st != nil && st.accepted.IsZero() {
		st.accepted = meta.Timestamp
		if st.accepted.IsZero() {
			st.accepted = time.Now()
		}
	}
	wmCallsMutex.Unlock()

	if st != nil {
		handler.emitCall(st, "answered", 0)
	}
}

// HandleCallEnd: terminated (reason as sent, e.g. "timeout") or rejected
func (handler *WmEventHandler) HandleCallEnd(meta types.BasicCallMeta, rejected bool, reason string) {
	key := wmCallKey(handler.connId, meta.CallID)
	wmCallsMutex.Lock()
	st := wmCalls[key]
	delete(wmCalls, key)
	wmCallsMutex.Unlock()
	if st == nil {
		return
	}

	end := meta.Timestamp
	if end.IsZero() {
		end = time.Now()
	}

	switch {
	case !st.accepted.IsZero():
		seconds := int64(0)
		if end.After(st.accepted) {
			seconds = int64(end.Sub(st.accepted).Round(time.Second).Seconds())
		}
		handler.emitCall(st, "answered", seconds)
	case rejected:
		handler.emitCall(st, "declined", 0)
	case strings.Contains(strings.ToLower(reason), "timeout"):
		handler.emitCall(st, "missed", 0)
	default:
		// the caller hung up before anyone answered
		handler.emitCall(st, "cancelled", 0)
	}
}

func (handler *WmEventHandler) emitCall(st *wmCallState, status string, seconds int64) {
	kind := "voice"
	if st.video {
		kind = "video"
	}

	text := fmt.Sprintf("[Call:%s:%s:%d]", kind, status, seconds)
	LOG_TRACE(fmt.Sprintf("call %s %s %s", st.chatId, st.msgId, text))
	CWmNewMessagesNotify(handler.connId, st.chatId, st.msgId, st.senderId, text, 0 /*fromMe*/, "", "", "",
		FileStatusNone, int(st.start.Unix()), 0 /*isRead*/, 0 /*isEdited*/)
}

// CallLogText: a call log message as "[Call:...]" ("" if it is none)
func CallLogText(msg *waE2E.Message) string {
	callLog := msg.GetCallLogMesssage()
	if callLog == nil {
		return ""
	}

	kind := "voice"
	if callLog.GetIsVideo() {
		kind = "video"
	}

	status := "missed"
	seconds := callLog.GetDurationSecs()
	switch callLog.GetCallOutcome() {
	case waE2E.CallLogMessage_CONNECTED, waE2E.CallLogMessage_ACCEPTED_ELSEWHERE:
		status = "answered"
	case waE2E.CallLogMessage_REJECTED:
		status = "declined"
	case waE2E.CallLogMessage_FAILED:
		status = "failed"
	case waE2E.CallLogMessage_ONGOING:
		status = "ringing"
	}

	if status != "answered" || seconds < 0 {
		seconds = 0
	}

	return fmt.Sprintf("[Call:%s:%s:%d]", kind, status, seconds)
}

// callOfferIsVideo: a 1:1 offer has a <video> element for video calls
func callOfferIsVideo(evt *events.CallOffer) bool {
	if evt.Data == nil {
		return false
	}

	_, ok := evt.Data.GetOptionalChildByTag("video")
	return ok
}
