// gowm_chatsync_test.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"testing"
	"time"

	"go.mau.fi/whatsmeow"
	"go.mau.fi/whatsmeow/proto/waE2E"
	"go.mau.fi/whatsmeow/proto/waSyncAction"
	"go.mau.fi/whatsmeow/store"
	"go.mau.fi/whatsmeow/types"
	"google.golang.org/protobuf/proto"
)

func TestBuildPinMessage(t *testing.T) {
	self := types.NewJID("111", types.DefaultUserServer)
	other := types.NewJID("222", types.DefaultUserServer)
	group := types.NewJID("333", types.GroupServer)
	client := whatsmeow.NewClient(&store.Device{ID: &self}, nil)
	now := time.UnixMilli(1700000000000)

	pin := buildPinMessage(client, group, other, "ID1", true, now)
	key := pin.GetPinInChatMessage().GetKey()
	if key.GetID() != "ID1" || key.GetFromMe() || key.GetParticipant() != other.String() ||
		key.GetRemoteJID() != group.String() {
		t.Errorf("unexpected key %v", key)
	}
	if pin.GetPinInChatMessage().GetType() != waE2E.PinInChatMessage_PIN_FOR_ALL {
		t.Error("not a pin")
	}
	if want := now.Add(pinDuration).UnixMilli(); pinnedUntil(now, pin) != want {
		t.Errorf("pinned until %d, want %d", pinnedUntil(now, pin), want)
	}

	unpin := buildPinMessage(client, group, self, "ID2", false, now)
	if !unpin.GetPinInChatMessage().GetKey().GetFromMe() ||
		unpin.GetPinInChatMessage().GetType() != waE2E.PinInChatMessage_UNPIN_FOR_ALL || pinnedUntil(now, unpin) != 0 {
		t.Errorf("unexpected unpin %v", unpin)
	}
}

func TestIsMutedNow(t *testing.T) {
	now := time.UnixMilli(1000)
	for _, test := range []struct {
		muted bool
		end   int64
		want  bool
	}{{true, -1, true}, {true, 0, true}, {true, 2000, true}, {true, 500, false}, {false, 2000, false}} {
		mute := &waSyncAction.MuteAction{Muted: proto.Bool(test.muted), MuteEndTimestamp: proto.Int64(test.end)}
		if got := isMutedNow(mute, now); got != test.want {
			t.Errorf("%v until %d: %v", test.muted, test.end, got)
		}
	}
}

func TestMayEditGroup(t *testing.T) {
	self := types.NewJID("111", types.DefaultUserServer)
	isSelf := func(jid types.JID) bool { return jid == self }
	group := &types.GroupInfo{Participants: []types.GroupParticipant{{JID: self}}}
	if !mayEditGroup(group, isSelf) {
		t.Error("open group: everyone may")
	}
	group.IsLocked = true
	if mayEditGroup(group, isSelf) {
		t.Error("locked group: members may not")
	}
	group.Participants[0].IsAdmin = true
	if !mayEditGroup(group, isSelf) {
		t.Error("locked group: admins may")
	}
}
