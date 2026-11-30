// gowm_quotes.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"fmt"
	"sync"

	"go.mau.fi/whatsmeow/proto/waE2E"
	"go.mau.fi/whatsmeow/types"
)

// A WhatsApp reply carries what it quotes (ContextInfo): the quoted text and,
// for a private reply to a group message, the group (RemoteJID) and the
// sender there (Participant). braids passes them on with the message, so a
// quote shows its text without the quoted message being loaded, and the app
// can open the group at the quoted message (#52). Kept per quoted message id
// between parsing the message (ProcessContextInfo) and handing it to C++
// (CWmNewMessagesNotify); the same quoted id always means the same quote.

type quoteInfo struct {
	text   string
	sender string
	chatId string
}

var (
	quotesMutex sync.Mutex
	quotes      = make(map[string]quoteInfo)
)

const maxQuotes = 2000

func quoteKey(connId int, quotedId string) string {
	return fmt.Sprintf("%d/%s", connId, quotedId)
}

// quotedMessageText: the text of a quoted message, or a caption / file name
func quotedMessageText(msg *waE2E.Message) string {
	switch {
	case msg == nil:
		return ""
	case msg.GetConversation() != "":
		return msg.GetConversation()
	case msg.GetExtendedTextMessage().GetText() != "":
		return msg.GetExtendedTextMessage().GetText()
	case msg.GetImageMessage().GetCaption() != "":
		return msg.GetImageMessage().GetCaption()
	case msg.GetVideoMessage().GetCaption() != "":
		return msg.GetVideoMessage().GetCaption()
	case msg.GetDocumentMessage().GetFileName() != "":
		return msg.GetDocumentMessage().GetFileName()
	}
	return ""
}

func RememberQuote(connId int, contextInfo *waE2E.ContextInfo) {
	quotedId := contextInfo.GetStanzaID()
	if quotedId == "" {
		return
	}

	info := quoteInfo{text: quotedMessageText(contextInfo.GetQuotedMessage())}
	// a private reply: the group and the sender there (as group senders are
	// named: the jid as it is)
	if remote := contextInfo.GetRemoteJID(); remote != "" {
		if remoteJid, err := types.ParseJID(remote); err == nil && remoteJid.Server == types.GroupServer {
			info.chatId = StrFromJid(remoteJid)
			if participant, err := types.ParseJID(contextInfo.GetParticipant()); err == nil && !participant.IsEmpty() {
				info.sender = StrFromJid(participant)
			}
		}
	}

	quotesMutex.Lock()
	if len(quotes) > maxQuotes {
		quotes = make(map[string]quoteInfo)
	}
	quotes[quoteKey(connId, quotedId)] = info
	quotesMutex.Unlock()
}

func LookupQuote(connId int, quotedId string) quoteInfo {
	if quotedId == "" {
		return quoteInfo{}
	}

	quotesMutex.Lock()
	defer quotesMutex.Unlock()
	return quotes[quoteKey(connId, quotedId)]
}
