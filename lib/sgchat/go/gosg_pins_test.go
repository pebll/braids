// gosg_pins_test.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"bytes"
	"testing"
	"time"

	"github.com/google/uuid"
	"go.mau.fi/mautrix-signal/pkg/signalmeow"
	"go.mau.fi/mautrix-signal/pkg/signalmeow/protobuf/signalpb"
)

func TestBuildPinMessage(t *testing.T) {
	author := uuid.New()
	now := time.UnixMilli(5000)
	msg := buildPinMessage(author, 1234, true, now)
	pin := msg.GetPinMessage()
	if pin == nil || msg.GetUnpinMessage() != nil || !bytes.Equal(pin.GetTargetAuthorAciBinary(), author[:]) ||
		pin.GetTargetSentTimestamp() != 1234 || msg.GetTimestamp() != 5000 || pinnedUntil(5, pin) != 0 {
		t.Errorf("unexpected pin %v", msg)
	}

	msg = buildPinMessage(author, 1234, false, now)
	if msg.GetPinMessage() != nil || msg.GetUnpinMessage().GetTargetSentTimestamp() != 1234 {
		t.Errorf("unexpected unpin %v", msg)
	}

	timed := &signalpb.DataMessage_PinMessage{
		PinDuration: &signalpb.DataMessage_PinMessage_PinDurationSeconds{PinDurationSeconds: 60}}
	if got := pinnedUntil(100, timed); got != 160000 {
		t.Errorf("pinned until %d", got)
	}
}

func TestMayEditGroup(t *testing.T) {
	self := uuid.New()
	group := &signalmeow.Group{
		AccessControl: &signalmeow.GroupAccessControl{Attributes: signalmeow.AccessControl_MEMBER},
		Members:       []*signalmeow.GroupMember{{ACI: self, Role: signalmeow.GroupMember_DEFAULT}},
	}
	if !mayEditGroup(group, self) {
		t.Error("open group: everyone may")
	}
	group.AccessControl.Attributes = signalmeow.AccessControl_ADMINISTRATOR
	if mayEditGroup(group, self) {
		t.Error("restricted group: members may not")
	}
	group.Members[0].Role = signalmeow.GroupMember_ADMINISTRATOR
	if !mayEditGroup(group, self) {
		t.Error("restricted group: admins may")
	}
}
