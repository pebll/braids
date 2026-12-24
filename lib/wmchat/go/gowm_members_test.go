// gowm_members_test.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"testing"

	"go.mau.fi/whatsmeow/types"
)

func TestGroupPermissions(t *testing.T) {
	jid := func(user string) types.JID { return types.NewJID(user, types.DefaultUserServer) }
	group := func(selfAdmin bool, mode types.GroupMemberAddMode) *types.GroupInfo {
		return &types.GroupInfo{
			MemberAddMode: mode,
			Participants: []types.GroupParticipant{
				{JID: jid("1"), IsAdmin: selfAdmin},
				{JID: jid("2"), IsAdmin: true, IsSuperAdmin: true},
				{JID: jid("3"), IsAdmin: true},
				{JID: jid("4")},
			},
		}
	}
	isSelf := func(j types.JID) bool { return j.User == "1" }
	others := "3@s.whatsapp.net\n4@s.whatsapp.net"
	for _, c := range []struct {
		admin  bool
		mode   types.GroupMemberAddMode
		add    bool
		remove string
	}{
		{true, types.GroupMemberAddModeAdmin, true, others},
		{false, types.GroupMemberAddModeAdmin, false, ""},
		{false, types.GroupMemberAddModeAllMember, true, ""},
	} {
		add, remove := groupPermissions(group(c.admin, c.mode), isSelf)
		if add != c.add || remove != c.remove {
			t.Errorf("admin %v, mode %s: got %v, %q", c.admin, c.mode, add, remove)
		}
	}

	add, remove := groupPermissions(group(true, types.GroupMemberAddModeAllMember), func(types.JID) bool { return false })
	if add || remove != "" {
		t.Error("someone who is not in the group may change nothing")
	}
}

func TestParticipantError(t *testing.T) {
	for _, ok := range []struct {
		code   int
		remove bool
	}{{0, false}, {200, true}, {409, false}, {404, true}} {
		if e := participantError("Pam", ok.code, ok.remove); e != "" {
			t.Errorf("code %d: %s", ok.code, e)
		}
	}
	for _, code := range []int{401, 403, 404, 408, 500} {
		if participantError("Pam", code, false) == "" {
			t.Errorf("code %d not reported", code)
		}
	}
}
