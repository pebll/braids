// groupjoin.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package signalmeow

import (
	"context"
	"encoding/base64"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"strings"

	"github.com/google/uuid"
	"github.com/rs/zerolog"
	"google.golang.org/protobuf/proto"

	"go.mau.fi/mautrix-signal/pkg/libsignalgo"
	"go.mau.fi/mautrix-signal/pkg/signalmeow/protobuf/signalpb"
	"go.mau.fi/mautrix-signal/pkg/signalmeow/types"
	"go.mau.fi/mautrix-signal/pkg/signalmeow/web"
)

var (
	ErrInvalidInviteLink  = errors.New("not a Signal group link")
	ErrInviteLinkInactive = errors.New("the group link is not active")
	ErrBannedFromGroup    = errors.New("an admin removed you from this group")
)

// ParseGroupInviteLink reads https://signal.group/#… (or sgnl://signal.group/#…).
func ParseGroupInviteLink(link string) (types.SerializedGroupMasterKey, []byte, error) {
	link = strings.TrimSpace(link)
	address, encoded, found := strings.Cut(link, "#")
	if !found || !strings.Contains(strings.ToLower(address), "signal.group") {
		return "", nil, ErrInvalidInviteLink
	}
	data, err := base64.RawURLEncoding.DecodeString(strings.TrimRight(encoded, "="))
	if err != nil {
		return "", nil, ErrInvalidInviteLink
	}
	var inviteLink signalpb.GroupInviteLink
	if err = proto.Unmarshal(data, &inviteLink); err != nil {
		return "", nil, ErrInvalidInviteLink
	}
	contents := inviteLink.GetContentsV1()
	if len(contents.GetGroupMasterKey()) != libsignalgo.GroupMasterKeyLength || len(contents.GetInviteLinkPassword()) == 0 {
		return "", nil, ErrInvalidInviteLink
	}
	return masterKeyFromBytes(libsignalgo.GroupMasterKey(contents.GetGroupMasterKey())), contents.GetInviteLinkPassword(), nil
}

// The password is part of the request's URL, which the HTTP client logs and
// puts in its errors: no log, and errors without the URL.
func withoutLog(ctx context.Context) context.Context {
	nop := zerolog.Nop()
	return nop.WithContext(ctx)
}

func withoutURL(err error) error {
	var urlErr *url.Error
	if errors.As(err, &urlErr) {
		return urlErr.Err
	}
	return err
}

func (cli *Client) fetchGroupJoinInfo(ctx context.Context, masterKey types.SerializedGroupMasterKey, password []byte) (*signalpb.GroupJoinInfo, error) {
	groupAuth, err := cli.GetAuthorizationForToday(ctx, masterKeyToBytes(masterKey))
	if err != nil {
		return nil, err
	}
	path := "/v2/groups/join/" + base64.RawURLEncoding.EncodeToString(password)
	resp, err := web.SendHTTPRequest(withoutLog(ctx), web.StorageHostname, http.MethodGet, path, &web.HTTPReqOpt{
		Username:    &groupAuth.Username,
		Password:    &groupAuth.Password,
		ContentType: web.ContentTypeProtobuf,
	})
	defer web.CloseBody(resp)
	if err != nil {
		return nil, withoutURL(err)
	}
	switch resp.StatusCode {
	case http.StatusOK:
	case http.StatusForbidden:
		if resp.Header.Get("X-Signal-Forbidden-Reason") == "banned" {
			return nil, ErrBannedFromGroup
		}
		return nil, ErrInviteLinkInactive
	case http.StatusNotFound:
		return nil, ErrInviteLinkInactive
	default:
		return nil, fmt.Errorf("unexpected response status: %d", resp.StatusCode)
	}
	body, err := io.ReadAll(resp.Body)
	if err != nil {
		return nil, err
	}
	var joinInfo signalpb.GroupJoinInfo
	if err = proto.Unmarshal(body, &joinInfo); err != nil {
		return nil, fmt.Errorf("failed to unmarshal group join info: %w", err)
	}
	return &joinInfo, nil
}

// joinActions is the change that adds self to the group, or, when admins
// approve new members, asks them to (needsApproval).
func joinActions(joinInfo *signalpb.GroupJoinInfo, presentation []byte) (actions *signalpb.GroupChange_Actions, needsApproval bool, err error) {
	actions = &signalpb.GroupChange_Actions{Version: joinInfo.GetVersion() + 1}
	switch AccessControl(joinInfo.GetAddFromInviteLink()) {
	case AccessControl_ANY:
		actions.AddMembers = []*signalpb.GroupChange_Actions_AddMemberAction{{
			Added:              &signalpb.Member{Presentation: presentation, Role: signalpb.Member_Role(GroupMember_DEFAULT)},
			JoinFromInviteLink: true,
		}}
		return actions, false, nil
	case AccessControl_ADMINISTRATOR:
		actions.AddMembersPendingAdminApproval = []*signalpb.GroupChange_Actions_AddMemberPendingAdminApprovalAction{{
			Added: &signalpb.MemberPendingAdminApproval{Presentation: presentation},
		}}
		return actions, true, nil
	default:
		return nil, false, ErrInviteLinkInactive
	}
}

// JoinGroupWithLink joins a group by its link. The group is nil when an
// admin has to approve first; it then arrives with the group's next message.
func (cli *Client) JoinGroupWithLink(ctx context.Context, link string) (*Group, error) {
	log := zerolog.Ctx(ctx).With().Str("action", "join group with link").Logger()
	masterKey, password, err := ParseGroupInviteLink(link)
	if err != nil {
		return nil, err
	}

	// a member already: only members can fetch the group
	if group, err := cli.fetchGroupWithMasterKey(ctx, masterKey); err == nil && group.findMemberOrEmpty(cli.Store.ACI).ACI != uuid.Nil {
		_, err = cli.StoreMasterKey(ctx, masterKey)
		return group, err
	}

	masterKeyBytes := masterKeyToBytes(masterKey)
	groupSecretParams, err := libsignalgo.DeriveGroupSecretParamsFromMasterKey(masterKeyBytes)
	if err != nil {
		return nil, err
	}
	credential, err := cli.FetchExpiringProfileKeyCredentialById(ctx, cli.Store.ACI)
	if err != nil {
		return nil, fmt.Errorf("failed to get own profile key credential: %w", err)
	}

	for attempt := 0; ; attempt++ {
		joinInfo, err := cli.fetchGroupJoinInfo(ctx, masterKey, password)
		if err != nil {
			return nil, err
		} else if joinInfo.GetPendingAdminApproval() {
			return nil, nil // asked before
		}
		presentation, err := groupSecretParams.CreateExpiringProfileKeyCredentialPresentation(prodServerPublicParams, *credential)
		if err != nil {
			return nil, fmt.Errorf("failed to create profile key credential presentation: %w", err)
		}
		actions, needsApproval, err := joinActions(joinInfo, *presentation)
		if err != nil {
			return nil, err
		}
		change, err := cli.patchGroup(withoutLog(ctx), actions, masterKey, password)
		if (errors.Is(err, ConflictError) || errors.Is(err, ContactManifestMismatchError)) && attempt < 3 {
			continue // the group changed in the meantime
		} else if errors.Is(err, AuthorizationFailedError) {
			return nil, ErrInviteLinkInactive
		} else if err != nil {
			return nil, withoutURL(err)
		} else if needsApproval {
			return nil, nil
		}

		if _, err = cli.StoreMasterKey(ctx, masterKey); err != nil {
			return nil, err
		}
		group, err := cli.fetchGroupWithMasterKey(ctx, masterKey)
		if err != nil {
			return nil, fmt.Errorf("joined, but failed to fetch the group: %w", err)
		}

		// tell the members; they would find out with the next message anyway
		changeBytes, err := proto.Marshal(change.GetGroupChange())
		if err == nil {
			_, err = cli.SendGroupUpdate(ctx, group, &signalpb.GroupContextV2{
				Revision:    &actions.Version,
				GroupChange: changeBytes,
				MasterKey:   masterKeyBytes[:],
			}, nil)
		}
		if err != nil {
			log.Err(err).Msg("Failed to tell the group about joining")
		}
		return group, nil
	}
}
