// main.go
//
// Copyright (c) 2026 nchat contributors
// All rights reserved.
//
// nchat is distributed under the MIT license, see LICENSE for details.

// peer is a scriptable Matrix client used as the "other side" when testing
// mxchat. It reads one command per line on stdin and prints events and command
// results as JSON lines on stdout. It uses mautrix-go with e2ee, so it can
// stand in for Element in automated tests.
//
// Usage: peer -hs http://localhost:8008 -user bob -pass test-bob-pw -store DIR
//
// Commands:
//   create <invitee> [encrypted]      create room, prints room id (invitee "-": nobody)
//   publicroom <alias> [name...]      create a public room #alias:server, prints room id
//   join <room>                       join room
//   send <room> <text...>             send text (markdown)
//   reply <room> <event> <text...>    send reply
//   edit <room> <event> <text...>     edit own message
//   react <room> <event> <key>        send reaction
//   redact <room> <event>             redact event
//   topic <room> <text...>            set the room topic (a state event)
//   avatar <path>                     set own avatar from an image file
//   roomavatar <room> <path>          set the room avatar from an image file
//   pin <room> [event]                pins only this message (without: none)
//   pinned <room>                     the pinned messages
//   typing <room> on|off              typing notification
//   read <room> <event>               send read receipt
//   sendfile <room> <path>            send attachment (encrypted in e2ee rooms)
//   bootstrap                         set up cross-signing, secret storage and key
//                                     backup; prints the recovery key
//   backup                            upload all megolm sessions to key backup
//   verified <user> <device>          check if a device is cross-signed by its owner
//   verifystart                       ask the own other devices to verify (emojis),
//                                     events verify_requested, verify_ready, verify_sas,
//                                     verify_done, verify_cancelled
//   verifyaccept <txn>                accept a verification request
//   verifyconfirm <txn>               the emojis match
//   verifycancel <txn>                cancel a verification
//   logout                            log out this device
//   sleep <seconds>
//   quit

package main

import (
	"bufio"
	"context"
	"encoding/base64"
	"encoding/json"
	"flag"
	"fmt"
	"net/http"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"time"

	"github.com/rs/zerolog"
	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/crypto/attachment"
	"maunium.net/go/mautrix/crypto/backup"
	"maunium.net/go/mautrix/crypto/cryptohelper"
	"maunium.net/go/mautrix/crypto/verificationhelper"
	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/format"
	"maunium.net/go/mautrix/id"
)

var outMutex sync.Mutex

// whether invites are joined at once (flag -autojoin, command autojoin)
var autojoin atomic.Bool

func out(v map[string]any) {
	outMutex.Lock()
	defer outMutex.Unlock()
	data, _ := json.Marshal(v)
	fmt.Println(string(data))
}

type peer struct {
	client    *mautrix.Client
	helper    *cryptohelper.CryptoHelper
	password  string
	backupKey *backup.MegolmBackupKey
	backupVer id.KeyBackupVersion
	verifier  *verificationhelper.VerificationHelper
	verifyOwn sync.Map // txn id -> true: started here
}

// verification callbacks: printed as events; the side that asked starts
// comparing emojis when the other is ready, as Element does
func (p *peer) VerificationRequested(ctx context.Context, txnID id.VerificationTransactionID, from id.UserID, fromDevice id.DeviceID) {
	out(map[string]any{"type": "verify_requested", "txn": txnID, "from": from, "device": fromDevice})
}

func (p *peer) VerificationReady(ctx context.Context, txnID id.VerificationTransactionID, otherDeviceID id.DeviceID, supportsSAS, supportsScanQRCode bool, qrCode *verificationhelper.QRCode) {
	out(map[string]any{"type": "verify_ready", "txn": txnID, "device": otherDeviceID, "sas": supportsSAS})
	if _, own := p.verifyOwn.Load(txnID); own && supportsSAS {
		go func() {
			if err := p.verifier.StartSAS(context.Background(), txnID); err != nil {
				out(map[string]any{"type": "verify_error", "txn": txnID, "error": err.Error()})
			}
		}()
	}
}

func (p *peer) VerificationCancelled(ctx context.Context, txnID id.VerificationTransactionID, code event.VerificationCancelCode, reason string) {
	out(map[string]any{"type": "verify_cancelled", "txn": txnID, "code": code, "reason": reason})
}

func (p *peer) VerificationDone(ctx context.Context, txnID id.VerificationTransactionID, method event.VerificationMethod) {
	out(map[string]any{"type": "verify_done", "txn": txnID})
}

func (p *peer) ShowSAS(ctx context.Context, txnID id.VerificationTransactionID, emojis []rune, emojiDescriptions []string, decimals []int) {
	list := make([]string, 0, len(emojis))
	for _, e := range emojis {
		list = append(list, string(e))
	}
	out(map[string]any{"type": "verify_sas", "txn": txnID, "emojis": list, "names": emojiDescriptions})
}

func main() {
	hs := flag.String("hs", "http://localhost:8008", "homeserver url")
	user := flag.String("user", "bob", "username")
	pass := flag.String("pass", "", "password")
	store := flag.String("store", "", "store directory")
	autojoinFlag := flag.Bool("autojoin", true, "auto-join invites")
	flag.Parse()
	autojoin.Store(*autojoinFlag)

	_ = os.MkdirAll(*store, 0700)
	ctx := context.Background()
	client, err := mautrix.NewClient(*hs, "", "")
	if err != nil {
		panic(err)
	}

	logFile, _ := os.OpenFile(filepath.Join(*store, "peer.log"), os.O_CREATE|os.O_WRONLY|os.O_APPEND, 0600)
	client.Log = zerolog.New(logFile).With().Timestamp().Logger().Level(zerolog.DebugLevel)

	syncer := client.Syncer.(*mautrix.DefaultSyncer)
	helper, err := cryptohelper.NewCryptoHelper(client, []byte("peer-pickle-key"), filepath.Join(*store, "crypto.db"))
	if err != nil {
		panic(err)
	}

	helper.LoginAs = &mautrix.ReqLogin{
		Type:                     mautrix.AuthTypePassword,
		Identifier:               mautrix.UserIdentifier{Type: mautrix.IdentifierTypeUser, User: *user},
		Password:                 *pass,
		InitialDeviceDisplayName: "peer",
	}
	if err := helper.Init(ctx); err != nil {
		panic(err)
	}
	client.Crypto = helper

	p := &peer{client: client, helper: helper, password: *pass}
	p.verifier = verificationhelper.NewVerificationHelper(client, helper.Machine(), nil, p, false, false, true)
	if err := p.verifier.Init(ctx); err != nil {
		panic(err)
	}
	out(map[string]any{"type": "ready", "user": client.UserID, "device": client.DeviceID})

	syncer.OnEventType(event.EventMessage, func(ctx context.Context, evt *event.Event) {
		content := evt.Content.AsMessage()
		m := map[string]any{"type": "message", "room": evt.RoomID, "id": evt.ID, "sender": evt.Sender,
			"body": content.Body, "msgtype": content.MsgType,
			"encrypted": evt.Mautrix.WasEncrypted}
		if content.FormattedBody != "" {
			m["html"] = content.FormattedBody
		}
		if content.RelatesTo != nil {
			m["relates"] = content.RelatesTo
		}
		if content.NewContent != nil {
			m["new_body"] = content.NewContent.Body
		}
		if content.Mentions != nil && len(content.Mentions.UserIDs) > 0 {
			m["mentions"] = content.Mentions.UserIDs
		}
		if content.MSC3245Voice != nil {
			m["voice"] = true
		}
		if content.Info != nil && content.Info.Duration > 0 {
			m["duration"] = content.Info.Duration
		}
		if content.URL != "" || content.File != nil {
			m["file"] = true
			m["file_encrypted"] = (content.File != nil)
			data, err := p.download(ctx, content)
			if err == nil {
				m["file_size"] = len(data)
			} else {
				m["file_error"] = err.Error()
			}
		}
		out(m)
	})
	syncer.OnEventType(event.EventReaction, func(ctx context.Context, evt *event.Event) {
		content := evt.Content.AsReaction()
		out(map[string]any{"type": "reaction", "room": evt.RoomID, "id": evt.ID, "sender": evt.Sender,
			"target": content.RelatesTo.EventID, "key": content.RelatesTo.Key})
	})
	syncer.OnEventType(event.EventRedaction, func(ctx context.Context, evt *event.Event) {
		redacts := evt.Redacts
		if redacts == "" {
			redacts = evt.Content.AsRedaction().Redacts
		}
		out(map[string]any{"type": "redaction", "room": evt.RoomID, "id": evt.ID, "sender": evt.Sender,
			"redacts": redacts})
	})
	syncer.OnEventType(event.EphemeralEventReceipt, func(ctx context.Context, evt *event.Event) {
		for eventID, receipts := range *evt.Content.AsReceipt() {
			for rtype, users := range receipts {
				for userID := range users {
					if userID != client.UserID {
						out(map[string]any{"type": "receipt", "room": evt.RoomID, "event": eventID,
							"user": userID, "rtype": rtype})
					}
				}
			}
		}
	})
	syncer.OnEventType(event.EphemeralEventTyping, func(ctx context.Context, evt *event.Event) {
		out(map[string]any{"type": "typing", "room": evt.RoomID, "users": evt.Content.AsTyping().UserIDs})
	})
	syncer.OnEventType(event.StateMember, func(ctx context.Context, evt *event.Event) {
		content := evt.Content.AsMember()
		if autojoin.Load() && content.Membership == event.MembershipInvite && evt.GetStateKey() == client.UserID.String() {
			_, err := client.JoinRoomByID(ctx, evt.RoomID)
			out(map[string]any{"type": "autojoin", "room": evt.RoomID, "ok": err == nil})
		}
	})
	helper.DecryptErrorCallback = func(evt *event.Event, err error) {
		out(map[string]any{"type": "utd", "room": evt.RoomID, "id": evt.ID, "error": err.Error()})
	}

	go func() {
		for {
			if err := client.SyncWithContext(ctx); err != nil {
				out(map[string]any{"type": "sync_error", "error": err.Error()})
				time.Sleep(2 * time.Second)
			}
		}
	}()

	scanner := bufio.NewScanner(os.Stdin)
	scanner.Buffer(make([]byte, 1024*1024), 1024*1024)
	for scanner.Scan() {
		line := strings.TrimSpace(scanner.Text())
		if line == "" || strings.HasPrefix(line, "#") {
			continue
		}

		if line == "quit" {
			break
		}

		res, err := p.command(ctx, line)
		r := map[string]any{"type": "result", "cmd": strings.Fields(line)[0]}
		if err != nil {
			r["error"] = err.Error()
		}
		for k, v := range res {
			r[k] = v
		}
		out(r)
	}

	client.StopSync()
	_ = helper.Close()
}

func (p *peer) download(ctx context.Context, content *event.MessageEventContent) ([]byte, error) {
	urlStr := content.URL
	if content.File != nil {
		urlStr = content.File.URL
	}

	uri, err := urlStr.Parse()
	if err != nil {
		return nil, err
	}

	data, err := p.client.DownloadBytes(ctx, uri)
	if err != nil {
		return nil, err
	}

	if content.File != nil {
		if err := content.File.DecryptInPlace(data); err != nil {
			return nil, err
		}
	}

	return data, nil
}

func (p *peer) command(ctx context.Context, line string) (map[string]any, error) {
	f := strings.Fields(line)
	arg := func(i int) string {
		if i < len(f) {
			return f[i]
		}
		return ""
	}
	rest := func(i int) string {
		if i >= len(f) {
			return ""
		}
		return strings.Join(f[i:], " ")
	}
	cli := p.client

	switch f[0] {
	case "autojoin":
		// autojoin on|off: whether invites are joined at once
		autojoin.Store(arg(1) != "off")
		return nil, nil

	case "publicroom":
		resp, err := cli.CreateRoom(ctx, &mautrix.ReqCreateRoom{Preset: "public_chat", RoomAliasName: arg(1), Name: rest(2)})
		if err != nil {
			return nil, err
		}
		return map[string]any{"room": resp.RoomID.String()}, nil

	case "create":
		req := &mautrix.ReqCreateRoom{Preset: "private_chat"}
		if arg(1) != "-" {
			req.Invite = []id.UserID{id.UserID(arg(1))}
		}
		if arg(2) == "encrypted" {
			req.InitialState = []*event.Event{{Type: event.StateEncryption,
				Content: event.Content{Parsed: &event.EncryptionEventContent{Algorithm: id.AlgorithmMegolmV1}}}}
		}
		if arg(3) != "" {
			req.Name = rest(3)
		}
		resp, err := cli.CreateRoom(ctx, req)
		if err != nil {
			return nil, err
		}
		return map[string]any{"room": resp.RoomID}, nil

	case "displayname":
		// displayname <name...>
		if err := cli.SetDisplayName(ctx, rest(1)); err != nil {
			return nil, err
		}
		return map[string]any{}, nil

	case "invite":
		// invite <room> <user>
		if _, err := cli.InviteUser(ctx, id.RoomID(arg(1)), &mautrix.ReqInviteUser{UserID: id.UserID(arg(2))}); err != nil {
			return nil, err
		}
		return map[string]any{}, nil

	case "join":
		_, err := cli.JoinRoomByID(ctx, id.RoomID(arg(1)))
		return nil, err

	case "send", "reply", "edit":
		var content event.MessageEventContent
		switch f[0] {
		case "send":
			content = format.RenderMarkdown(rest(2), true, false)
		case "reply":
			content = format.RenderMarkdown(rest(3), true, false)
			content.RelatesTo = &event.RelatesTo{InReplyTo: &event.InReplyTo{EventID: id.EventID(arg(2))}}
		case "edit":
			content = format.RenderMarkdown(rest(3), true, false)
			content.SetEdit(id.EventID(arg(2)))
		}
		resp, err := cli.SendMessageEvent(ctx, id.RoomID(arg(1)), event.EventMessage, &content)
		if err != nil {
			return nil, err
		}
		return map[string]any{"event": resp.EventID}, nil

	case "callinvite", "callanswer", "callreject", "callhangup":
		// callinvite <room> <call id> [video]; callanswer|callreject <room> <call id>;
		// callhangup <room> <call id> <reason> (VoIP v1 events, no media)
		base := event.BaseCallEventContent{CallID: arg(2), PartyID: "peer", Version: "1"}
		var content any
		evtType := event.CallInvite
		switch f[0] {
		case "callinvite":
			sdp := "v=0\r\nm=audio 9 UDP/TLS/RTP/SAVPF 111\r\n"
			if arg(3) == "video" {
				sdp += "m=video 9 UDP/TLS/RTP/SAVPF 96\r\n"
			}
			content = &event.CallInviteEventContent{BaseCallEventContent: base, Lifetime: 60000,
				Offer: event.CallData{Type: "offer", SDP: sdp}}
		case "callanswer":
			evtType = event.CallAnswer
			content = &event.CallAnswerEventContent{BaseCallEventContent: base, Answer: event.CallData{Type: "answer", SDP: "v=0\r\n"}}
		case "callreject":
			evtType = event.CallReject
			content = &event.CallRejectEventContent{BaseCallEventContent: base}
		case "callhangup":
			evtType = event.CallHangup
			content = &event.CallHangupEventContent{BaseCallEventContent: base, Reason: event.CallHangupReason(arg(3))}
		}
		resp, err := cli.SendMessageEvent(ctx, id.RoomID(arg(1)), evtType, content)
		if err != nil {
			return nil, err
		}
		return map[string]any{"event": resp.EventID}, nil

	case "poll":
		// poll <room> <question>|<answer>|<answer>...: answers get ids a0, a1, ...
		parts := strings.Split(rest(2), "|")
		start := event.PollStart{Kind: "org.matrix.msc3381.poll.disclosed", MaxSelections: 1}
		start.Question.Text = parts[0]
		for i, text := range parts[1:] {
			answer := event.PollOption{ID: fmt.Sprintf("a%d", i)}
			answer.Text = text
			start.Answers = append(start.Answers, answer)
		}
		resp, err := cli.SendMessageEvent(ctx, id.RoomID(arg(1)), event.EventUnstablePollStart,
			&event.PollStartEventContent{PollStart: start})
		if err != nil {
			return nil, err
		}
		return map[string]any{"event": resp.EventID}, nil

	case "vote", "endpoll":
		// vote <room> <poll event> <answer id>...; endpoll <room> <poll event>
		rel := event.RelatesTo{Type: event.RelReference, EventID: id.EventID(arg(2))}
		var content any = &event.PollResponseEventContent{RelatesTo: rel, Response: event.PollResponse{Answers: f[3:]}}
		evtType := event.EventUnstablePollResponse
		if f[0] == "endpoll" {
			content = map[string]any{"m.relates_to": rel, "org.matrix.msc3381.poll.end": map[string]any{}}
			evtType = event.EventUnstablePollEnd
		}
		resp, err := cli.SendMessageEvent(ctx, id.RoomID(arg(1)), evtType, content)
		if err != nil {
			return nil, err
		}
		return map[string]any{"event": resp.EventID}, nil

	case "react":
		resp, err := cli.SendReaction(ctx, id.RoomID(arg(1)), id.EventID(arg(2)), arg(3))
		if err != nil {
			return nil, err
		}
		return map[string]any{"event": resp.EventID}, nil

	case "redact":
		resp, err := cli.RedactEvent(ctx, id.RoomID(arg(1)), id.EventID(arg(2)))
		if err != nil {
			return nil, err
		}
		return map[string]any{"event": resp.EventID}, nil

	case "avatar", "roomavatar":
		file := arg(1)
		if f[0] == "roomavatar" {
			file = arg(2)
		}
		data, err := os.ReadFile(file)
		if err != nil {
			return nil, err
		}
		up, err := cli.UploadMedia(ctx, mautrix.ReqUploadMedia{ContentBytes: data, ContentType: http.DetectContentType(data)})
		if err != nil {
			return nil, err
		}
		if f[0] == "avatar" {
			return map[string]any{"uri": up.ContentURI.String()}, cli.SetAvatarURL(ctx, up.ContentURI)
		}
		_, err = cli.SendStateEvent(ctx, id.RoomID(arg(1)), event.StateRoomAvatar, "",
			&event.RoomAvatarEventContent{URL: up.ContentURI.CUString()})
		return map[string]any{"uri": up.ContentURI.String()}, err

	case "topic":
		_, err := cli.SendStateEvent(ctx, id.RoomID(arg(1)), event.StateTopic, "", &event.TopicEventContent{Topic: rest(2)})
		return nil, err

	case "pin": // pins only this message, "pin <room>": none
		pins := []id.EventID{}
		if arg(2) != "" {
			pins = append(pins, id.EventID(arg(2)))
		}
		_, err := cli.SendStateEvent(ctx, id.RoomID(arg(1)), event.StatePinnedEvents, "",
			&event.PinnedEventsEventContent{Pinned: pins})
		return nil, err

	case "pinned":
		var content event.PinnedEventsEventContent
		err := cli.StateEvent(ctx, id.RoomID(arg(1)), event.StatePinnedEvents, "", &content)
		return map[string]any{"pinned": content.Pinned}, err

	case "typing":
		_, err := cli.UserTyping(ctx, id.RoomID(arg(1)), arg(2) == "on", 20*time.Second)
		return nil, err

	case "read":
		err := cli.SendReceipt(ctx, id.RoomID(arg(1)), id.EventID(arg(2)), event.ReceiptTypeRead, nil)
		return nil, err

	case "sendfile":
		data, err := os.ReadFile(arg(2))
		if err != nil {
			return nil, err
		}
		mimeType := http.DetectContentType(data)
		content := event.MessageEventContent{MsgType: event.MsgFile, Body: filepath.Base(arg(2)),
			FileName: filepath.Base(arg(2)), Info: &event.FileInfo{MimeType: mimeType, Size: len(data)}}
		if strings.HasPrefix(mimeType, "image/") {
			content.MsgType = event.MsgImage
		}
		encrypted, _ := cli.StateStore.IsEncrypted(ctx, id.RoomID(arg(1)))
		uploadType := mimeType
		var ef *attachment.EncryptedFile
		if encrypted {
			ef = attachment.NewEncryptedFile()
			ef.EncryptInPlace(data)
			uploadType = "application/octet-stream"
		}
		up, err := cli.UploadMedia(ctx, mautrix.ReqUploadMedia{ContentBytes: data, ContentType: uploadType})
		if err != nil {
			return nil, err
		}
		if ef != nil {
			content.File = &event.EncryptedFileInfo{EncryptedFile: *ef, URL: up.ContentURI.CUString()}
		} else {
			content.URL = up.ContentURI.CUString()
		}
		resp, err := cli.SendMessageEvent(ctx, id.RoomID(arg(1)), event.EventMessage, &content)
		if err != nil {
			return nil, err
		}
		return map[string]any{"event": resp.EventID}, nil

	case "bootstrap":
		return p.bootstrap(ctx)

	case "resetidentity": // new cross-signing keys, as after losing the recovery key
		mach := p.helper.Machine()
		if _, _, err := mach.GenerateAndUploadCrossSigningKeysWithPassword(ctx, p.password, ""); err != nil {
			return nil, err
		}
		return map[string]any{}, mach.SignOwnDevice(ctx, mach.OwnIdentity())

	case "backup":
		count, err := p.uploadBackup(ctx)
		return map[string]any{"count": count}, err

	case "verified":
		userID := id.UserID(arg(1))
		deviceID := id.DeviceID(arg(2))
		resp, err := cli.QueryKeys(ctx, &mautrix.ReqQueryKeys{DeviceKeys: map[id.UserID]mautrix.DeviceIDList{userID: {deviceID}}})
		if err != nil {
			return nil, err
		}
		signed := false
		if ssk, ok := resp.SelfSigningKeys[userID]; ok {
			if dev, ok := resp.DeviceKeys[userID][deviceID]; ok {
				for keyID := range ssk.Keys {
					if _, ok := dev.Signatures[userID][keyID]; ok {
						signed = true
					}
				}
			}
		}
		return map[string]any{"signed": signed}, nil

	case "verifystart":
		txn, err := p.verifier.StartVerification(ctx, cli.UserID)
		if err == nil {
			p.verifyOwn.Store(txn, true)
		}
		return map[string]any{"txn": txn}, err

	case "verifyaccept":
		return nil, p.verifier.AcceptVerification(ctx, id.VerificationTransactionID(arg(1)))

	case "verifyconfirm":
		return nil, p.verifier.ConfirmSAS(ctx, id.VerificationTransactionID(arg(1)))

	case "verifycancel":
		_ = p.verifier.CancelVerification(ctx, id.VerificationTransactionID(arg(1)), event.VerificationCancelCodeUser, "cancelled by the peer")
		return nil, nil

	case "logout":
		_, err := cli.Logout(ctx)
		return nil, err

	case "sleep":
		secs, _ := strconv.ParseFloat(arg(1), 64)
		time.Sleep(time.Duration(secs * float64(time.Second)))
		return nil, nil
	}

	return nil, fmt.Errorf("unknown command")
}

// bootstrap sets up cross-signing, secret storage and key backup, as Element
// does on first login.
func (p *peer) bootstrap(ctx context.Context) (map[string]any, error) {
	mach := p.helper.Machine()
	recoveryKey, _, err := mach.GenerateAndUploadCrossSigningKeysWithPassword(ctx, p.password, "")
	if err != nil {
		return nil, fmt.Errorf("cross-signing: %w", err)
	}

	if err := mach.SignOwnDevice(ctx, mach.OwnIdentity()); err != nil {
		return nil, fmt.Errorf("sign device: %w", err)
	}

	if err := mach.SignOwnMasterKey(ctx); err != nil {
		return nil, fmt.Errorf("sign master: %w", err)
	}

	keyID, keyData, err := mach.SSSS.GetDefaultKeyData(ctx)
	if err != nil {
		return nil, err
	}

	ssssKey, err := keyData.VerifyRecoveryKey(keyID, recoveryKey)
	if err != nil {
		return nil, err
	}

	backupKey, err := backup.NewMegolmBackupKey()
	if err != nil {
		return nil, err
	}

	resp, err := p.client.CreateKeyBackupVersion(ctx, &mautrix.ReqRoomKeysVersionCreate[backup.MegolmAuthData]{
		Algorithm: id.KeyBackupAlgorithmMegolmBackupV1,
		AuthData: backup.MegolmAuthData{
			PublicKey: id.Ed25519(base64.RawStdEncoding.EncodeToString(backupKey.PublicKey().Bytes())),
		},
	})
	if err != nil {
		return nil, fmt.Errorf("create backup: %w", err)
	}

	if err := mach.SSSS.SetEncryptedAccountData(ctx, event.AccountDataMegolmBackupKey, backupKey.Bytes(), ssssKey); err != nil {
		return nil, fmt.Errorf("store backup key: %w", err)
	}

	// kept locally, as Element does: shared with the own verified devices
	if err := mach.CryptoStore.PutSecret(ctx, id.SecretMegolmBackupV1, base64.StdEncoding.EncodeToString(backupKey.Bytes())); err != nil {
		return nil, fmt.Errorf("keep backup key: %w", err)
	}

	p.backupKey = backupKey
	p.backupVer = resp.Version
	count, err := p.uploadBackup(ctx)
	return map[string]any{"recovery_key": recoveryKey, "backup_version": resp.Version, "count": count}, err
}

func (p *peer) uploadBackup(ctx context.Context) (int, error) {
	if p.backupKey == nil {
		return 0, fmt.Errorf("no backup, run bootstrap")
	}

	mach := p.helper.Machine()
	sessions, err := mach.CryptoStore.GetGroupSessionsWithoutKeyBackupVersion(ctx, p.backupVer).AsList()
	if err != nil {
		return 0, err
	}

	count := 0
	for _, igs := range sessions {
		first := igs.Internal.FirstKnownIndex()
		exported, err := igs.Internal.Export(first)
		if err != nil {
			continue
		}
		data := backup.MegolmSessionData{
			Algorithm:          id.AlgorithmMegolmV1,
			ForwardingKeyChain: []string{},
			SenderClaimedKeys:  backup.SenderClaimedKeys{Ed25519: igs.SigningKey},
			SenderKey:          igs.SenderKey,
			SessionKey:         string(exported),
		}
		enc, err := backup.EncryptSessionData(p.backupKey, data)
		if err != nil {
			continue
		}
		encJSON, _ := json.Marshal(enc)
		_, err = p.client.PutKeysInBackupForRoomAndSession(ctx, p.backupVer, igs.RoomID, igs.ID(), &mautrix.ReqKeyBackupData{
			FirstMessageIndex: int(first), SessionData: encJSON,
		})
		if err != nil {
			return count, err
		}
		igs.KeyBackupVersion = p.backupVer
		_ = mach.CryptoStore.PutGroupSession(ctx, igs)
		count++
	}

	return count, nil
}
