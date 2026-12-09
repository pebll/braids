// gomx_verify.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

// Device verification with the own other devices by comparing emojis (SAS,
// mautrix's verificationhelper), started here or on the other device
// (#62, #63), and the device's security status for braidsd.

package main

import (
	"context"
	"encoding/base64"
	"encoding/json"
	"fmt"
	"time"

	"maunium.net/go/mautrix/crypto/backup"
	"maunium.net/go/mautrix/crypto/verificationhelper"
	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"
)

// verification states sent to braidsd (DeviceSecurityNotify.state)
const (
	verifyRequested = "requested" // another device asks, accept or decline
	verifyWaiting   = "waiting"   // for the other device
	verifyEmojis    = "emojis"    // compare, confirm or mismatch
	verifyDone      = "done"
	verifyCancelled = "cancelled"
)

// mxVerifier gets the verificationhelper's callbacks.
type mxVerifier struct {
	conn *MxConn
}

func (conn *MxConn) initVerification(ctx context.Context) {
	helper := verificationhelper.NewVerificationHelper(conn.client, conn.crypto.Machine(), nil,
		&mxVerifier{conn: conn}, false /*supportsQRShow*/, false /*supportsQRScan*/, true /*supportsSAS*/)
	if err := helper.Init(ctx); err != nil {
		LOG_WARNING(fmt.Sprintf("verification init failed: %v", err))
		return
	}

	conn.mu.Lock()
	conn.verifier = helper
	conn.verifyOwn = make(map[id.VerificationTransactionID]bool)
	conn.mu.Unlock()
}

func (conn *MxConn) deviceName(ctx context.Context, deviceID id.DeviceID) string {
	if deviceID == "" {
		return ""
	}

	device, err := conn.crypto.Machine().GetOrFetchDevice(ctx, conn.session.UserID, deviceID)
	if err == nil && device != nil && device.Name != "" {
		return device.Name
	}

	return string(deviceID)
}

func (v *mxVerifier) VerificationRequested(ctx context.Context, txnID id.VerificationTransactionID,
	from id.UserID, fromDevice id.DeviceID) {
	conn := v.conn
	if from != conn.session.UserID {
		// verifying other users is not offered (yet)
		go func() {
			_ = conn.verifierOrNil().CancelVerification(context.Background(), txnID, event.VerificationCancelCodeUser,
				"braids verifies only its own devices")
		}()
		return
	}

	LOG_INFO(fmt.Sprintf("verification requested by own device %s", fromDevice))
	CMxVerificationNotify(conn.connId, string(txnID), verifyRequested, conn.deviceName(ctx, fromDevice), "", "")
}

func (v *mxVerifier) VerificationReady(ctx context.Context, txnID id.VerificationTransactionID,
	otherDeviceID id.DeviceID, supportsSAS, supportsScanQRCode bool, qrCode *verificationhelper.QRCode) {
	conn := v.conn
	conn.mu.Lock()
	own := conn.verifyOwn[txnID]
	conn.mu.Unlock()
	name := conn.deviceName(ctx, otherDeviceID)
	if !supportsSAS {
		go func() {
			_ = conn.verifierOrNil().CancelVerification(context.Background(), txnID, event.VerificationCancelCodeUnknownMethod,
				"braids compares emojis only")
		}()
		CMxVerificationNotify(conn.connId, string(txnID), verifyCancelled, name, "",
			"The other device cannot compare emojis.")
		return
	}

	// the side that asked starts comparing emojis (as Element does)
	if own {
		go func() {
			if err := conn.verifierOrNil().StartSAS(context.Background(), txnID); err != nil {
				LOG_WARNING(fmt.Sprintf("start sas failed: %v", err))
			}
		}()
	}

	CMxVerificationNotify(conn.connId, string(txnID), verifyWaiting, name, "", "")
}

func (v *mxVerifier) ShowSAS(ctx context.Context, txnID id.VerificationTransactionID, emojis []rune,
	emojiDescriptions []string, decimals []int) {
	list := make([][2]string, 0, len(emojis))
	for i, e := range emojis {
		desc := ""
		if i < len(emojiDescriptions) {
			desc = emojiDescriptions[i]
		}
		list = append(list, [2]string{string(e), desc})
	}

	data, _ := json.Marshal(list)
	CMxVerificationNotify(v.conn.connId, string(txnID), verifyEmojis, "", string(data), "")
}

func (v *mxVerifier) VerificationCancelled(ctx context.Context, txnID id.VerificationTransactionID,
	code event.VerificationCancelCode, reason string) {
	conn := v.conn
	conn.mu.Lock()
	delete(conn.verifyOwn, txnID)
	conn.mu.Unlock()
	LOG_INFO(fmt.Sprintf("verification cancelled: %s", code))
	CMxVerificationNotify(conn.connId, string(txnID), verifyCancelled, "", "", cancelText(code, reason))
}

func cancelText(code event.VerificationCancelCode, reason string) string {
	switch code {
	case event.VerificationCancelCodeUser:
		return "The verification was cancelled."
	case event.VerificationCancelCodeTimeout:
		return "The verification timed out."
	case event.VerificationCancelCodeSASMismatch, event.VerificationCancelCodeKeyMismatch:
		return "The emojis did not match."
	case event.VerificationCancelCodeAccepted:
		return "The verification was accepted on another device."
	}

	if reason != "" {
		return reason
	}

	return "The verification was cancelled (" + string(code) + ")."
}

func (v *mxVerifier) VerificationDone(ctx context.Context, txnID id.VerificationTransactionID,
	method event.VerificationMethod) {
	conn := v.conn
	conn.mu.Lock()
	delete(conn.verifyOwn, txnID)
	conn.mu.Unlock()
	LOG_INFO("device verification done")
	CMxVerificationNotify(conn.connId, string(txnID), verifyDone, "", "", "")
	go conn.afterVerified()
}

func (conn *MxConn) verifierOrNil() *verificationhelper.VerificationHelper {
	conn.mu.Lock()
	defer conn.mu.Unlock()
	return conn.verifier
}

// afterVerified gets the key backup key from the other device (secret
// sharing), so older messages unlock, and reports the new status.
func (conn *MxConn) afterVerified() {
	ctx, cancel := context.WithTimeout(context.Background(), 90*time.Second)
	defer cancel()
	mach := conn.crypto.Machine()

	conn.mu.Lock()
	hasBackup := (conn.backupKey != nil)
	conn.mu.Unlock()
	if !hasBackup {
		err := mach.GetOrRequestSecret(ctx, id.SecretMegolmBackupV1, func(secret string) (bool, error) {
			keyBytes, err := base64.StdEncoding.DecodeString(secret)
			if err != nil {
				return false, nil
			}

			return conn.enableBackup(ctx, keyBytes), nil
		}, 60*time.Second)
		if err != nil {
			LOG_INFO(fmt.Sprintf("no key backup key from the other device: %v", err))
		}
	}

	// the other device signs this one after its own check: wait for it
	for i := 0; i < 20; i++ {
		if signed, err := conn.isOwnDeviceCrossSigned(ctx); err == nil && signed {
			break
		}

		select {
		case <-ctx.Done():
		case <-time.After(time.Second):
		}
	}

	conn.sendSecurityStatus()
	conn.retryAllPending()
}

// enableBackup checks a key backup key against the account's latest backup,
// stores it and restores the backed up keys in the background.
func (conn *MxConn) enableBackup(ctx context.Context, keyBytes []byte) bool {
	mach := conn.crypto.Machine()
	backupKey, err := backup.MegolmBackupKeyFromBytes(keyBytes)
	if err != nil {
		LOG_WARNING(fmt.Sprintf("invalid backup key: %v", err))
		return false
	}

	versionInfo, err := mach.GetAndVerifyLatestKeyBackupVersion(ctx, backupKey)
	if err != nil || versionInfo == nil {
		LOG_WARNING(fmt.Sprintf("key backup verification failed: %v", err))
		return false
	}

	if err := mach.CryptoStore.PutSecret(ctx, id.SecretMegolmBackupV1,
		base64.StdEncoding.EncodeToString(keyBytes)); err != nil {
		LOG_WARNING(fmt.Sprintf("store backup key failed: %v", err))
	}

	conn.mu.Lock()
	conn.backupKey = backupKey
	conn.backupVersion = versionInfo.Version
	conn.mu.Unlock()
	LOG_INFO(fmt.Sprintf("key backup version %s enabled", versionInfo.Version))

	// restore old keys and back up local ones in the background
	go func() {
		bgCtx := context.Background()
		if err := mach.GetAndStoreKeyBackup(bgCtx, versionInfo.Version, backupKey); err != nil {
			LOG_WARNING(fmt.Sprintf("key backup restore failed: %v", err))
		}

		conn.retryAllPending()
		conn.uploadAllSessions(backupKey, versionInfo.Version)
	}()

	return true
}

// sendSecurityStatus tells braidsd whether this device is verified.
func (conn *MxConn) sendSecurityStatus() {
	if !conn.isReady() {
		return
	}

	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	signed, err := conn.isOwnDeviceCrossSigned(ctx)
	if err != nil {
		LOG_WARNING(fmt.Sprintf("device verification check failed: %v", err))
		return
	}

	CMxSecurityStatus(conn.connId, signed)
}

// MxVerify runs a verification action from braidsd: "verify" (ask the own
// other devices), "accept", "confirm" (the emojis match), "mismatch",
// "cancel". Returns an error text, empty on success.
func MxVerify(connId int, action string, txnId string) string {
	conn := GetConn(connId)
	if conn == nil || !conn.isReady() {
		return "not connected"
	}

	helper := conn.verifierOrNil()
	if helper == nil {
		return "verification is not available"
	}

	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), 60*time.Second)
		defer cancel()
		txnID := id.VerificationTransactionID(txnId)
		var err error
		switch action {
		case "verify":
			txnID, err = helper.StartVerification(ctx, conn.session.UserID)
			if err == nil {
				conn.mu.Lock()
				conn.verifyOwn[txnID] = true
				conn.mu.Unlock()
				CMxVerificationNotify(connId, string(txnID), verifyWaiting, "", "", "")
			}
		case "accept":
			err = helper.AcceptVerification(ctx, txnID)
			if err == nil {
				CMxVerificationNotify(connId, string(txnID), verifyWaiting, "", "", "")
			}
		case "confirm":
			err = helper.ConfirmSAS(ctx, txnID)
			if err == nil {
				CMxVerificationNotify(connId, string(txnID), verifyWaiting, "", "", "")
			}
		case "mismatch", "cancel":
			// the helper reports only cancellations from the other side
			code := event.VerificationCancelCodeUser
			if action == "mismatch" {
				code = event.VerificationCancelCodeSASMismatch
			}
			err = helper.CancelVerification(ctx, txnID, code, "Cancelled in braids")
			if err == nil {
				conn.mu.Lock()
				delete(conn.verifyOwn, txnID)
				conn.mu.Unlock()
				CMxVerificationNotify(connId, string(txnId), verifyCancelled, "", "", cancelText(code, ""))
			}
		default:
			err = fmt.Errorf("unknown action %s", action)
		}

		if err != nil {
			LOG_WARNING(fmt.Sprintf("verification %s failed: %v", action, err))
			CMxVerificationNotify(connId, string(txnID), verifyCancelled, "", "", "The verification failed: "+err.Error())
		}
	}()

	return ""
}
