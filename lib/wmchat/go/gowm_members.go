// gowm_members.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"context"
	"errors"
	"fmt"
	"strings"
	"time"

	"go.mau.fi/whatsmeow"
	"go.mau.fi/whatsmeow/types"
)

// groupPermissions: whether self may add members, and whom it may remove
// (ids one per line).
func groupPermissions(group *types.GroupInfo, isSelf func(types.JID) bool) (bool, string) {
	isMember, isAdmin := false, false
	for _, member := range group.Participants {
		if isSelf(member.JID) {
			isMember = true
			isAdmin = member.IsAdmin || member.IsSuperAdmin
		}
	}

	canAdd := isAdmin || (isMember && group.MemberAddMode == types.GroupMemberAddModeAllMember)
	var canRemove []string
	if isAdmin {
		for _, member := range group.Participants {
			// nobody can remove the group's creator
			if !isSelf(member.JID) && !member.IsSuperAdmin {
				canRemove = append(canRemove, StrFromJid(member.JID))
			}
		}
	}

	return canAdd, strings.Join(canRemove, "\n")
}

// participantError: why a member could not be added or removed, "" if it worked
func participantError(name string, code int, remove bool) string {
	switch {
	case code == 0 || code == 200:
		return ""
	case !remove && code == 409: // is a member already
		return ""
	case remove && code == 404: // is no member anymore
		return ""
	case !remove && code == 403:
		return name + " can only be invited with the group's link (their privacy settings)."
	case !remove && code == 408:
		return name + " left the group recently and can't be added yet."
	case !remove && code == 401:
		return name + " has blocked you."
	case code == 406:
		return name + " is the group's creator."
	case remove:
		return fmt.Sprintf("Could not remove %s (error %d).", name, code)
	default:
		return fmt.Sprintf("Could not add %s (error %d).", name, code)
	}
}

// WmEditMembers adds users to a group (ids one per line) or removes them;
// answers with CWmEditMembersNotify, then sends the member list again.
func WmEditMembers(connId int, chatId string, userIds string, remove bool) int {
	go func() {
		client := GetClient(connId)
		if (client == nil) || (GetState(connId) != Connected) {
			CWmEditMembersNotify(connId, chatId, userIds, remove, false, "The account is not connected.")
			return
		}

		chatJid, err := types.ParseJID(chatId)
		if err != nil || chatJid.Server != types.GroupServer {
			CWmEditMembersNotify(connId, chatId, userIds, remove, false, "Not a WhatsApp group.")
			return
		}

		var users []types.JID
		for _, userId := range strings.Split(userIds, "\n") {
			userId = strings.TrimSpace(userId)
			if userId == "" {
				continue
			}
			jid, err := types.ParseJID(userId)
			if err != nil {
				CWmEditMembersNotify(connId, chatId, userIds, remove, false, "Not a WhatsApp user: "+userId)
				return
			}
			users = append(users, jid)
		}

		ctx, cancel := context.WithTimeout(context.Background(), 50*time.Second)
		defer cancel()
		action := whatsmeow.ParticipantChangeAdd
		if remove {
			action = whatsmeow.ParticipantChangeRemove
		}
		results, err := client.UpdateGroupParticipants(ctx, chatJid, users, action)
		if err != nil {
			LOG_WARNING(fmt.Sprintf("edit members failed: %v", err))
			errText := "Could not add the members: "
			if remove {
				errText = "Could not remove the member: "
			}
			if errors.Is(err, whatsmeow.ErrIQForbidden) || errors.Is(err, whatsmeow.ErrIQNotAuthorized) {
				errText += "only group admins can do this."
			} else {
				errText += err.Error()
			}
			CWmEditMembersNotify(connId, chatId, userIds, remove, false, errText)
			return
		}

		var failed []string
		for _, result := range results {
			// known by the phone number or by the LID
			id := StrFromJid(result.JID)
			name := GetContactName(connId, id)
			if name == id && !result.PhoneNumber.IsEmpty() {
				name = GetContactName(connId, StrFromJid(result.PhoneNumber))
			}
			if errText := participantError(name, result.Error, remove); errText != "" {
				failed = append(failed, errText)
			}
		}

		CWmEditMembersNotify(connId, chatId, userIds, remove, len(failed) == 0, strings.Join(failed, " "))
		if len(failed) < len(users) {
			WmGetGroupMembers(connId, chatId)
		}
	}()

	return 0
}
