// gosg_members.go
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

	"github.com/google/uuid"

	"go.mau.fi/mautrix-signal/pkg/signalmeow"
	"go.mau.fi/mautrix-signal/pkg/signalmeow/types"
)

// SgJoinChat joins a group by its link (https://signal.group/#…) and answers
// with CSgJoinChatNotify; without a chat id when an admin has to approve.
func SgJoinChat(connId int, link string) int {
	go func() {
		if _, _, err := signalmeow.ParseGroupInviteLink(link); err != nil {
			CSgJoinChatNotify(connId, link, false, "", "Not a Signal group link (https://signal.group/#…).")
			return
		}

		client := GetClient(connId)
		if (client == nil) || (GetState(connId) != Connected) {
			CSgJoinChatNotify(connId, link, false, "", "The account is not connected.")
			return
		}

		ctx, cancel := context.WithTimeout(context.Background(), 50*time.Second)
		defer cancel()
		group, err := client.JoinGroupWithLink(ctx, link)
		if err != nil {
			LOG_WARNING(fmt.Sprintf("join failed: %v", err))
			CSgJoinChatNotify(connId, link, false, "", "Could not join: "+err.Error())
			return
		}

		if group == nil {
			CSgJoinChatNotify(connId, link, true, "", "")
			return
		}

		chatId := string(group.GroupIdentifier)
		CSgNewContactsNotify(connId, chatId, group.Title, "", 0, 0, 0)
		CSgNewChatsNotify(connId, chatId, 0, 0, 0, 0, int(time.Now().Unix()))
		CSgJoinChatNotify(connId, link, true, chatId, "")
	}()

	return 0
}

// groupPermissions: whether self may add members, and whom it may remove
// (ids one per line).
func groupPermissions(group *signalmeow.Group, self uuid.UUID) (bool, string) {
	isMember, isAdmin := false, false
	for _, member := range group.Members {
		if member.ACI == self {
			isMember = true
			isAdmin = member.Role == signalmeow.GroupMember_ADMINISTRATOR
		}
	}

	canAdd := isAdmin || (isMember && group.AccessControl != nil &&
		group.AccessControl.Members == signalmeow.AccessControl_MEMBER)
	var canRemove []string
	if isAdmin {
		for _, member := range group.Members {
			if member.ACI != self {
				canRemove = append(canRemove, UUIDToString(member.ACI))
			}
		}
	}

	return canAdd, strings.Join(canRemove, "\n")
}

// SgEditMembers adds users to a group (ids one per line) or removes them;
// answers with CSgEditMembersNotify, then on success sends the member list
// again.
func SgEditMembers(connId int, chatId string, userIds string, remove bool) int {
	go func() {
		client := GetClient(connId)
		if (client == nil) || (GetState(connId) != Connected) {
			CSgEditMembersNotify(connId, chatId, userIds, remove, false, "The account is not connected.")
			return
		}

		var acis []uuid.UUID
		for _, userId := range strings.Split(userIds, "\n") {
			userId = strings.TrimSpace(userId)
			if userId == "" {
				continue
			}
			aci := StringToUUID(userId)
			if aci == uuid.Nil {
				CSgEditMembersNotify(connId, chatId, userIds, remove, false, "Not a Signal user: "+userId)
				return
			}
			acis = append(acis, aci)
		}

		ctx, cancel := context.WithTimeout(context.Background(), 50*time.Second)
		defer cancel()
		groupId := types.GroupIdentifier(chatId)
		var err error
		for attempt := 0; attempt < 3; attempt++ {
			change := &signalmeow.GroupChange{}
			for i := range acis {
				if remove {
					change.DeleteMembers = append(change.DeleteMembers, &acis[i])
				} else {
					change.AddMembers = append(change.AddMembers, &signalmeow.AddMember{
						GroupMember: signalmeow.GroupMember{ACI: acis[i], Role: signalmeow.GroupMember_DEFAULT}})
				}
			}
			_, err = client.UpdateGroup(ctx, change, groupId)
			// the cached group can be outdated (a conflict), and holds people
			// who were only invited as members: fetch it anew
			client.GroupCache.Delete(groupId)
			if !errors.Is(err, signalmeow.ContactManifestMismatchError) {
				break
			}
		}

		if err != nil {
			LOG_WARNING(fmt.Sprintf("edit members failed: %v", err))
			errText := "Could not add the members: "
			if remove {
				errText = "Could not remove the member: "
			}
			if errors.Is(err, signalmeow.AuthorizationFailedError) {
				errText += "only group admins can do this."
			} else {
				errText += err.Error()
			}
			CSgEditMembersNotify(connId, chatId, userIds, remove, false, errText)
			return
		}

		CSgEditMembersNotify(connId, chatId, userIds, remove, true, "")
		SgGetGroupMembers(connId, chatId)
	}()

	return 0
}
