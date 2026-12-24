#!/usr/bin/env python3
# test_matrix_chatsync.py
#
# Copyright (c) 2026 braids contributors
#
# braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

"""braidsd Matrix chat settings and pinned messages, against the local Synapse
from lib/mxchat/test/homeserver.sh and the scripted peer from
lib/mxchat/test/peer. Each is changed in braids and seen by alice's other
client (plain HTTP), and the other way round:

- muted (push rules), also after a restart,
- marked as unread, archived (low-priority tag),
- pinned messages, and a pin the room does not allow,
- settings made before braids read them are fetched once.

Exits with 77 (skipped) without the homeserver (fails instead when
BRAIDS_REQUIRE_HOMESERVER is set).
"""

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from braidsclient import Braidsd  # noqa: E402
from test_matrix import SKIP, Peer, check, register_user, setup_account, wait_until  # noqa: E402


class Client:
    """alice's other client, as far as account data goes"""

    def __init__(self, hs, user, password):
        self.hs = hs
        self.token = ""
        login = self.call("POST", "login", {"type": "m.login.password", "password": password,
                                            "identifier": {"type": "m.id.user", "user": user}})
        self.token = login["access_token"]
        self.user = "user/" + urllib.parse.quote(login["user_id"], safe="")

    def call(self, method, path, body=None):
        request = urllib.request.Request(f"{self.hs}/_matrix/client/v3/{path}", method=method,
                                         data=None if body is None else json.dumps(body).encode(),
                                         headers={"Authorization": "Bearer " + self.token,
                                                  "Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(request, timeout=20) as response:
                return json.load(response)
        except urllib.error.HTTPError as error:
            if error.code == 404:
                return None
            raise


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

    tmp = tempfile.mkdtemp(prefix="braidsd-mxsync-")
    procs = []
    try:
        peer_bin = os.path.join(tmp, "peer")
        subprocess.run(["go", "build", "-tags", "goolm", "-o", peer_bin, "."], cwd=args.peer_src, check=True)

        # other names than in the other Matrix tests, which may run at the same time
        suffix = str(int(time.time()))
        alice, bob = f"alicesync{suffix}", f"bobsync{suffix}"
        alice_id = f"@{alice}:localhost"
        register_user(args.container, args.hs, alice, "pw-alice")
        register_user(args.container, args.hs, bob, "pw-bob")
        element = Peer(peer_bin, args.hs, alice, "pw-alice", os.path.join(tmp, "element"))
        procs.append(element)
        recovery_key = element.cmd("bootstrap")["recovery_key"]
        bob_peer = Peer(peer_bin, args.hs, bob, "pw-bob", os.path.join(tmp, "bob"))
        procs.append(bob_peer)
        other = Client(args.hs, alice, "pw-alice")

        confdir = os.path.join(tmp, "conf")
        d = Braidsd(args.braidsd, confdir)
        account = setup_account(d, alice_id, args.hs, "pw-alice", recovery_key)
        account_id = account["accountId"]
        check(account["capabilities"]["pinMessage"] and account["capabilities"]["archiveChat"], "capabilities")
        wait_until(lambda: d.call("accounts.list")[0]["state"] == "online", "account online")

        room = bob_peer.cmd(f"create {alice_id} plain settings test")["room"]
        element.wait("autojoin", lambda m: m["room"] == room)
        wait_until(lambda: any(c["id"] == room and not c["isInvite"] for c in d.call("chats.list")), "room listed")
        first = bob_peer.cmd(f"send {room} first")["event"]
        second = bob_peer.cmd(f"send {room} second")["event"]
        d.wait_event("message.added", lambda p: p["id"] == second, timeout=60)
        chat = {"accountId": account_id, "chatId": room}
        quoted = urllib.parse.quote(room, safe="")
        tag = f"{other.user}/rooms/{quoted}/tags/m.lowpriority"
        favourite = f"{other.user}/rooms/{quoted}/tags/m.favourite"
        unread_mark = f"{other.user}/rooms/{quoted}/account_data/m.marked_unread"
        room_rule = f"pushrules/global/room/{quoted}"
        override_rule = f"pushrules/global/override/{quoted}"

        def shown(field, value, msg):
            nonlocal d
            wait_until(lambda: d.call("chats.get", chat)[field] == value, msg, timeout=30)
            check(True, msg)

        def tags():
            return other.call("GET", f"{other.user}/rooms/{quoted}/tags")["tags"]

        # muted
        d.call("chats.mute", {**chat, "isMuted": True})
        wait_until(lambda: (other.call("GET", room_rule) or {}).get("actions") == [], "mute rule", timeout=30)
        shown("isMuted", True, "muted in braids: muted on the server")
        chats_file = os.path.join(confdir, "profiles", account_id, "braids-chats.json")
        wait_until(lambda: json.load(open(chats_file))["muted"] == {}, "no setting only in braids")
        d.call("chats.mute", {**chat, "isMuted": False})
        wait_until(lambda: other.call("GET", room_rule) is None, "mute rule removed", timeout=30)
        shown("isMuted", False, "unmuted in braids: unmuted on the server")
        other.call("PUT", override_rule, {"actions": [], "conditions": [
            {"kind": "event_match", "key": "room_id", "pattern": room}]})
        shown("isMuted", True, "muted in Element")
        d.call("chats.mute", {**chat, "isMuted": False})
        wait_until(lambda: other.call("GET", override_rule) is None, "Element's rule removed", timeout=30)
        shown("isMuted", False, "Element's mute taken back in braids")

        # marked as unread
        d.call("messages.markRead", {**chat, "msgId": second})
        shown("isUnread", False, "read")
        d.call("chats.markUnread", chat)
        wait_until(lambda: (other.call("GET", unread_mark) or {}).get("unread"), "mark on the server", timeout=30)
        check(d.call("chats.get", chat)["isUnread"], "marked unread in braids: marked on the server")
        d.call("messages.markRead", {**chat, "msgId": second})
        wait_until(lambda: not other.call("GET", unread_mark)["unread"], "mark cleared", timeout=30)
        shown("isUnread", False, "read in braids: mark cleared on the server")
        other.call("PUT", unread_mark, {"unread": True})
        shown("isUnread", True, "marked unread in Element")
        other.call("PUT", unread_mark, {"unread": False})
        shown("isUnread", False, "mark cleared in Element")

        # archived: low priority, and no favourite any more
        d.call("chats.pin", chat)
        shown("isPinned", True, "chat pinned")
        d.call("chats.archive", chat)
        wait_until(lambda: "m.lowpriority" in tags() and "m.favourite" not in tags(), "tags", timeout=30)
        shown("isArchived", True, "archived in braids: low priority on the server")
        shown("isPinned", False, "archived: not pinned any more")
        d.call("chats.archive", {**chat, "isArchived": False})
        wait_until(lambda: "m.lowpriority" not in tags(), "tag removed", timeout=30)
        shown("isArchived", False, "unarchived")
        other.call("PUT", tag, {"order": 0.5})
        shown("isArchived", True, "low priority in Element: archived")
        other.call("DELETE", tag)
        shown("isArchived", False, "low priority removed in Element")
        check(other.call("PUT", favourite, {"order": 0.5}) == {}, "favourite in Element")
        shown("isPinned", True, "favourite in Element: pinned")
        other.call("DELETE", favourite)

        # pinned messages
        def pinned():
            items = d.call("media.list", {**chat, "kind": "pinned"})["items"]
            return {m["id"] for m in items}

        bob_peer.cmd(f"pin {room} {first}")
        d.wait_event("message.updated", lambda p: p["id"] == first and p["isPinned"], timeout=30)
        wait_until(lambda: pinned() == {first}, "pinned by bob", timeout=30)
        check(True, "pinned by bob")
        # bob's room: only bob may change its state
        d.call("messages.pin", {**chat, "msgId": second})
        failed = d.wait_event("message.pinFailed", timeout=30)
        check(failed["msgId"] == second and "not allowed" in failed["error"], "a pin not allowed is told")
        edited = bob_peer.cmd(f"edit {room} {first} first, edited")["event"]
        check(edited, "pinned message edited")
        d.wait_event("message.updated", lambda p: p["id"] == first and p["isEdited"], timeout=30)
        check(pinned() == {first}, "still pinned after an edit")
        bob_peer.cmd(f"pin {room}")
        d.wait_event("message.updated", lambda p: p["id"] == first and not p["isPinned"], timeout=30)
        wait_until(lambda: pinned() == set(), "unpinned by bob", timeout=30)
        check(True, "unpinned by bob")

        # own room: braids may pin, and keeps the others' pins
        d.call("chats.createGroup", {"accountId": account_id, "name": "own room", "userIds": [f"@{bob}:localhost"]})
        own = d.wait_event("chat.groupCreated", timeout=60)["chatId"]
        ids = []
        for text in ("one", "two"):
            d.call("messages.send", {"accountId": account_id, "chatId": own, "text": text})
            ids.append(d.wait_event("message.added", lambda p: p["text"] == text and not p.get("pending"),
                                    timeout=60)["id"])
        own_path = "rooms/" + urllib.parse.quote(own, safe="") + "/state/m.room.pinned_events/"

        def server_pins():
            return (other.call("GET", own_path) or {}).get("pinned")
        for msg_id in ids:
            d.call("messages.pin", {"accountId": account_id, "chatId": own, "msgId": msg_id})
        wait_until(lambda: server_pins() == ids, "pins on the server", timeout=30)
        check(True, "pinned in braids, one after the other")
        d.call("messages.pin", {"accountId": account_id, "chatId": own, "msgId": ids[0], "isPinned": False})
        wait_until(lambda: server_pins() == ids[1:], "unpinned on the server", timeout=30)
        check(True, "unpinned in braids")

        # restart: muted stays muted when a message arrives; what was set
        # before braids knew these settings (older versions) is fetched
        d.call("chats.mute", {**chat, "isMuted": True})
        wait_until(lambda: other.call("GET", room_rule), "muted", timeout=30)
        shown("isMuted", True, "muted again")
        other.call("PUT", tag, {"order": 0.5})
        shown("isArchived", True, "archived again")
        bob_peer.cmd(f"pin {room} {first}")
        wait_until(lambda: pinned() == {first}, "pinned again", timeout=30)
        check(d.close() == 0, "clean exit")
        state_file = os.path.join(confdir, "profiles", account_id, "state.json")
        with open(state_file) as f:
            state = json.load(f)
        for key in ("archived", "pinned_msgs", "settings_known"):
            check(key in state["rooms"][room] or key == "settings_known", f"{key} saved")
            state["rooms"][room].pop(key, None)
        with open(state_file, "w") as f:
            json.dump(state, f)

        d = Braidsd(args.braidsd, confdir)
        wait_until(lambda: d.call("accounts.list")[0]["state"] == "online", "online after restart")
        third = bob_peer.cmd(f"send {room} third")["event"]
        d.wait_event("message.added", lambda p: p["id"] == third, timeout=60)
        shown("isArchived", True, "archived after restart, fetched")
        wait_until(lambda: "settings_known" in json.load(open(state_file))["rooms"][room], "settings read once",
                   timeout=60)
        check(json.load(open(state_file))["rooms"][room].get("pinned_msgs") == [first], "pins fetched")
        check(d.call("chats.get", chat)["isMuted"], "still muted after restart and a new message")
        check(d.close() == 0, "clean exit")
    finally:
        for proc in procs:
            proc.close()
        shutil.rmtree(tmp, ignore_errors=True)

    print("all tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
