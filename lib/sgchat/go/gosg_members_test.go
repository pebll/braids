// gosg_members_test.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"encoding/base64"
	"errors"
	"strings"
	"testing"

	"github.com/google/uuid"

	"go.mau.fi/mautrix-signal/pkg/signalmeow"
	"go.mau.fi/mautrix-signal/pkg/signalmeow/types"
)

func TestParseGroupInviteLink(t *testing.T) {
	key := types.SerializedGroupMasterKey(base64.StdEncoding.EncodeToString([]byte(strings.Repeat("k", 32))))
	password := []byte("\xff\xfe\xfdpassword1234") // + and / in plain base64
	serialized := signalmeow.InviteLinkPasswordFromBytes(password)
	link, err := (&signalmeow.Group{GroupMasterKey: key, InviteLinkPassword: &serialized}).GetInviteLink()
	if err != nil {
		t.Fatal(err)
	}

	for _, l := range []string{link, strings.TrimRight(link, "="), " " + link + "\n",
		strings.Replace(link, "https://", "sgnl://", 1)} {
		gotKey, gotPassword, err := signalmeow.ParseGroupInviteLink(l)
		if err != nil || gotKey != key || string(gotPassword) != string(password) {
			t.Errorf("%q: %v", l, err)
		}
	}

	for _, l := range []string{"", "https://signal.group/", "https://signal.group/#", "https://signal.group/#!!",
		"https://signal.group/#AAAA", "https://example.org/#" + strings.SplitN(link, "#", 2)[1]} {
		if _, _, err := signalmeow.ParseGroupInviteLink(l); !errors.Is(err, signalmeow.ErrInvalidInviteLink) {
			t.Errorf("%q accepted: %v", l, err)
		}
	}
}

func TestGroupPermissions(t *testing.T) {
	self, other := uuid.New(), uuid.New()
	group := func(role signalmeow.GroupMemberRole, access signalmeow.AccessControl) *signalmeow.Group {
		return &signalmeow.Group{
			Members: []*signalmeow.GroupMember{{ACI: self, Role: role},
				{ACI: other, Role: signalmeow.GroupMember_ADMINISTRATOR}},
			AccessControl: &signalmeow.GroupAccessControl{Members: access},
		}
	}
	for _, c := range []struct {
		role   signalmeow.GroupMemberRole
		access signalmeow.AccessControl
		add    bool
		remove string
	}{
		{signalmeow.GroupMember_ADMINISTRATOR, signalmeow.AccessControl_ADMINISTRATOR, true, other.String()},
		{signalmeow.GroupMember_DEFAULT, signalmeow.AccessControl_ADMINISTRATOR, false, ""},
		{signalmeow.GroupMember_DEFAULT, signalmeow.AccessControl_MEMBER, true, ""},
	} {
		add, remove := groupPermissions(group(c.role, c.access), self)
		if add != c.add || remove != c.remove {
			t.Errorf("role %d, access %d: got %v, %q", c.role, c.access, add, remove)
		}
	}
}
