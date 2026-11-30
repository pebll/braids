#!/usr/bin/env python3
# test_matrix_security.py
#
# Copyright (c) 2026 braids contributors
#
# braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

"""braidsd Matrix device security, against the local Synapse from
lib/mxchat/test/homeserver.sh and the scripted peer from lib/mxchat/test/peer:

- "Don't ask again" for the recovery key, and asking again (accounts.security
  askRecovery),
- verifying braids with alice's other device by comparing emojis, started in
  braids (#62) and on the other device (#63); afterwards the key backup key
  comes from the other device and older messages unlock,
- a message whose keys exist nowhere ends as "can't be unlocked" (#61).

Exits with 77 (skipped) without the homeserver (fails instead when
BRAIDS_REQUIRE_HOMESERVER is set).
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from braidsclient import Braidsd  # noqa: E402
from test_matrix import SKIP, Peer, check, register_user, wait_until  # noqa: E402

UTD = "🔒 waiting for keys"
UTD_FINAL = "🔒 can't be unlocked"


def setup_without_recovery(d, user_id, hs, password):
    """Adds the account, answering the recovery key prompt with "Don't ask again"."""
    setup_id = d.call("accounts.add", {"protocol": "Matrix"})["setupId"]
    answers = {"userId": user_id, "homeserver": hs, "password": password, "recoveryKey": "never"}
    while True:
        step = d.wait_event(("account.auth", "account.added"),
                            lambda p: p.get("setupId") == setup_id and (p.get("step") == "input" or "account" in p),
                            timeout=120)
        if "account" in step:
            return step["account"]
        d.call("accounts.authInput", {"setupId": setup_id, "field": step["field"], "value": answers[step["field"]]})


def verify(d, account_id, element, started_by_braids):
    """Verifies braids with the peer (alice's other device); returns the emojis."""
    if started_by_braids:
        d.call("accounts.security", {"accountId": account_id, "action": "verify"})
        req = element.wait("verify_requested", timeout=60)
        txn = d.wait_event("account.verification", lambda p: p["state"] == "waiting", timeout=60)["txnId"]
        check(req["txn"] == txn, "verification: the other device gets braids' request")
        element.cmd(f"verifyaccept {txn}")
    else:
        txn = element.cmd("verifystart")["txn"]
        req = d.wait_event("account.verification", lambda p: p["state"] == "requested", timeout=60)
        check(req["txnId"] == txn and req["otherDevice"], "verification: request from the other device shown")
        d.call("accounts.security", {"accountId": account_id, "action": "accept", "txnId": txn})

    ours = d.wait_event("account.verification", lambda p: p["txnId"] == txn and p["state"] == "emojis", timeout=60)
    theirs = element.wait("verify_sas", lambda m: m["txn"] == txn, timeout=60)
    emojis = [e["emoji"] for e in ours["emojis"]]
    check(len(emojis) == 7 and emojis == theirs["emojis"], "verification: both devices show the same seven emojis")
    check(all(e["name"] for e in ours["emojis"]), "verification: emojis with names")
    d.call("accounts.security", {"accountId": account_id, "action": "confirm", "txnId": txn})
    element.cmd(f"verifyconfirm {txn}")
    d.wait_event("account.verification", lambda p: p["txnId"] == txn and p["state"] == "done", timeout=60)
    element.wait("verify_done", lambda m: m["txn"] == txn, timeout=60)
    check(True, "verification: done on both devices")
    return emojis


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--braidsd", required=True)
    parser.add_argument("--peer-src", required=True, help="lib/mxchat/test/peer")
    parser.add_argument("--hs", default="http://localhost:8008")
    parser.add_argument("--container", default="nchat-mx-synapse")
    args = parser.parse_args()

    try:
        urllib.request.urlopen(args.hs + "/_matrix/client/versions", timeout=2)
    except Exception:
        print(f"skip: no homeserver at {args.hs} (lib/mxchat/test/homeserver.sh start)")
        return 1 if os.environ.get("BRAIDS_REQUIRE_HOMESERVER") else SKIP

    tmp = tempfile.mkdtemp(prefix="braidsd-mxsec-")
    procs = []
    try:
        peer_bin = os.path.join(tmp, "peer")
        subprocess.run(["go", "build", "-tags", "goolm", "-o", peer_bin, "."], cwd=args.peer_src, check=True)

        suffix = str(int(time.time()))
        alice, bob = f"alice{suffix}", f"bob{suffix}"
        alice_id = f"@{alice}:localhost"
        register_user(args.container, args.hs, alice, "pw-alice")
        register_user(args.container, args.hs, bob, "pw-bob")

        # alice's other device (Element): cross-signing, key backup
        element = Peer(peer_bin, args.hs, alice, "pw-alice", os.path.join(tmp, "element"))
        procs.append(element)
        element.cmd("bootstrap")
        bob_peer = Peer(peer_bin, args.hs, bob, "pw-bob", os.path.join(tmp, "bob"))
        procs.append(bob_peer)

        # a message from before braids, its key in the key backup only
        room = bob_peer.cmd(f"create {alice_id} encrypted security test")["room"]
        element.wait("autojoin", lambda m: m["room"] == room)
        old = bob_peer.cmd(f"send {room} sent before braids")["event"]
        element.wait("message", lambda m: m["id"] == old)
        check(element.cmd("backup")["count"] >= 1, "the old message's key is in the key backup")

        # braids: "Don't ask again" for the recovery key
        d = Braidsd(args.braidsd, os.path.join(tmp, "conf"))
        account = setup_without_recovery(d, alice_id, args.hs, "pw-alice")
        account_id = account["accountId"]
        status = d.wait_event("account.security", lambda p: p["accountId"] == account_id, timeout=120)
        check(not status["verified"] and not status["askRecovery"], "unverified, recovery key not asked again")
        check(d.call("accounts.list")[0]["security"] == {"verified": False, "askRecovery": False},
              "accounts.list has the device status")
        d.call("accounts.security", {"accountId": account_id, "action": "askRecovery", "value": "1"})
        d.wait_event("account.security", lambda p: p["askRecovery"], timeout=30)
        check(True, "recovery key asked again (setting)")

        # the old message: locked, and not final while the key backup may still help
        d.call("chats.setCurrent", {"accountId": account_id, "chatId": room})
        msgs = wait_until(lambda: [m for m in d.call("messages.get", {"accountId": account_id, "chatId": room,
                                                                      "limit": 20})["messages"] if m["id"] == old],
                          "old message listed", timeout=120)
        check(msgs[0]["text"] == UTD, "the old message waits for its key")

        # verification started in braids (#62)
        verify(d, account_id, element, started_by_braids=True)
        wait_until(lambda: d.call("accounts.list")[0]["security"]["verified"], "status verified", timeout=60)
        check(True, "braids is verified (cross-signed by the other device)")
        unlocked = d.wait_event("message.updated", lambda p: p["id"] == old and p["text"] != UTD, timeout=120)
        check(unlocked["text"] == "sent before braids", "the old message unlocks (key backup key from the other device)")

        # verification started on the other device (#63)
        verify(d, account_id, element, started_by_braids=False)

        # a mismatch cancels on both sides
        d.call("accounts.security", {"accountId": account_id, "action": "verify"})
        req = element.wait("verify_requested", timeout=60)
        element.cmd(f"verifyaccept {req['txn']}")
        d.wait_event("account.verification", lambda p: p["txnId"] == req["txn"] and p["state"] == "emojis", timeout=60)
        d.call("accounts.security", {"accountId": account_id, "action": "mismatch", "txnId": req["txn"]})
        d.wait_event("account.verification", lambda p: p["txnId"] == req["txn"] and p["state"] == "cancelled", timeout=60)
        element.wait("verify_cancelled", lambda m: m["txn"] == req["txn"], timeout=60)
        check(True, "verification: emojis don't match, cancelled on both devices")

        # #61: a message sent before alice was invited has its key nowhere: final once the backup was checked and nobody answered
        element.cmd("autojoin off")
        late = bob_peer.cmd("create - encrypted nobody had the key")["room"]
        lost = bob_peer.cmd(f"send {late} lost forever")["event"]
        bob_peer.cmd(f"invite {late} {alice_id}")
        wait_until(lambda: [c for c in d.call("chats.list") if c["id"] == late], "invite listed", timeout=60)
        d.call("chats.join", {"accountId": account_id, "link": late})
        d.wait_event("chat.joined", lambda p: p["link"] == late, timeout=60)
        d.call("chats.setCurrent", {"accountId": account_id, "chatId": late})

        def lost_text():
            got = [m for m in d.call("messages.get", {"accountId": account_id, "chatId": late, "limit": 20})["messages"]
                   if m["id"] == lost]
            return got and got[0]["text"]

        first = wait_until(lost_text, "the lost message listed", timeout=120)
        check(first in (UTD, UTD_FINAL), f"the lost message is locked ({first!r})")
        wait_until(lambda: lost_text() == UTD_FINAL, "the lost message becomes final", timeout=120)
        check(True, "a message whose key exists nowhere: can't be unlocked")

        log = open(os.path.join(tmp, "conf", "log.txt")).read()
        check("pw-alice" not in log, "no password in the log")
        check(d.close() == 0, "clean exit")
    finally:
        for proc in procs:
            try:
                proc.close()
            except Exception:
                pass
        if os.environ.get("BRAIDS_KEEP_TMP"):
            print(f"kept {tmp}")
        else:
            shutil.rmtree(tmp, ignore_errors=True)

    print("all tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
