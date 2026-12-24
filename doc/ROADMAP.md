braids — Roadmap to 1.0
=======================

Agreed with the maintainer on 2026-11-20. Each milestone is a release.
The milestones M0–M3 in [ARCHITECTURE.md](ARCHITECTURE.md) are done; this
plan replaces M4.

What 1.0 means
--------------

braids 1.0 is ready for **any Linux desktop user with several messengers**,
not only power users: installing, the first run and error messages work
without reading docs. From 0.3.x on, updates never require logging in again
and never lose settings, chats or unsent messages.

Linux only (x86_64 and aarch64). Every messenger covers
[REQUIREMENTS.md](REQUIREMENTS.md) section 2 wherever the messenger itself
supports the feature; what it cannot do is explained on the help page. No
messenger ships as "beta".

Milestones
----------

| Version | Theme | Contents |
| --- | --- | --- |
| **0.3.7** | Fixes (released) | New-message count on the "scroll to latest" button (#6); calls shown in the chat: missed, incoming, outgoing (#51); reply privately to a group message (#52); core restarted after updates (#53); Matrix reconnects at once (#54); videos stream from braids, optional external player (#55) |
| **0.3.8** | Fixes (released) | Keyboard: Ctrl+J/K and Ctrl+↑/↓ move the chat list highlight (was Alt), Alt+J/K and Alt+↑/↓ scroll the open chat; an older braids still in the tray offers a restart into the update (#53) |
| **0.4** | First run & trust (released, #58–#65) | Welcome flow on first start: choose messengers → log in to each → "loading your chats" → chat list. One-time WhatsApp notice when adding an account (unofficial client, ban risk), confirmed by the user. Matrix: device verification by comparing emojis with another signed-in device, "Skip" / "Don't ask again" buttons instead of typing `never`, a plain "these messages can't be unlocked" state. Help/FAQ page on the website, linked from Settings and from error messages. |
| **0.5** | Messenger parity (done; Telegram, WhatsApp and Signal parts to be verified with real accounts) | Add/remove group members (Telegram, WhatsApp, Signal); pin messages (WhatsApp, Signal, Matrix); archive chats (Matrix via low-priority tag); join Signal groups by invite link (riskiest: no signalmeow API, start first); sync mute and "mark unread" with the messengers |
| **0.6** | Polish | Tips: one tip at a time over the first days, all of them in Settings → Tips. UI text prepared for translation (English only in 1.0). Accessibility floor: full keyboard use, visible focus, contrast in both themes, labels on icon buttons |
| **0.7** | Organize | Custom folders and custom muting rules (design session first) |
| **0.8** | Security | Review of the local socket, link previews, received files and media, the Tauri settings (CSP, allowed commands), secrets on disk, logs, dependencies. Findings become issues, all fixed before the RC |
| **0.9** | Contacts | One contact across messengers (#35, design session first) |
| **1.0-rc** | Freeze | Fixes only, two weeks. Automated upgrade test from a 0.3.x profile (no new login, settings and outbox kept). Flathub submission |
| **1.0** | | First stable release |

Not in 1.0
----------

- Vim mode (dropped; keyboard shortcuts cover navigation).
- Signal: pin and archive chats, and setting mute and "mark unread" from
  braids. signalmeow only reads Signal's storage service; these need writing
  to it (the user's contacts and settings live there: a wrong write can
  damage them).
- Voice and video calls (calls are shown in the chat since 0.3.7).
- Web version, mobile apps, hosted service.
- Translations (strings are prepared), full screen-reader support.
- macOS, Windows.
- In-app updater: Flathub, apt and Nix update braids; other installs show
  how to update.

Work items
----------

The milestones broken into tickets (vertical slices, each testable on its
own), agreed on 2026-11-20. "after" names the items that must be done
first. To be published as GitHub issues with `/to-tickets` (label per
version, `ready-for-agent` unless marked human).

**0.4 First run & trust**

1. Welcome flow: choose messengers → log in to each → "loading your chats" → chat list.
2. WhatsApp: one-time notice about the unofficial client and ban risk when adding an account.
3. Matrix: "Skip" and "Don't ask again" buttons for the recovery key (instead of typing `never`).
4. Matrix: a final, explained "can't be unlocked" state for messages whose keys exist nowhere.
5. Matrix: device verification started in braids (compare emojis with another device; mautrix has it, mxchat not yet).
6. Matrix: accept a device verification started on another device. After 5.
7. Help/FAQ page on the website, linked from Settings.
8. Login and connection errors link to their FAQ entry. After 7.

**0.5 Messenger parity**

9. Signal: join a group by invite link (riskiest: no signalmeow API; start first). Written, to be verified with a real account.
10. Telegram: add and remove group members. Written, to be verified with a real account.
11. WhatsApp: add and remove group members. Written, to be verified with a real account.
12. Signal: add and remove group members. Written, to be verified with a real account.
13. WhatsApp: pin messages. Written, to be verified with a real account.
14. Signal: pin messages. Written, to be verified with a real account.
15. Matrix: pin messages. Done.
16. Signal: pin and archive chats. Moved after 1.0, see "Not in 1.0".
17. Matrix: archive chats (low-priority tag). Done.
18. Sync mute with Telegram, both ways (core plumbing included). Written, to be verified with a real account.
19. Sync mute with WhatsApp and Matrix. After 18. Matrix done; WhatsApp to be verified with a real account.
20. Sync "mark unread" with Telegram. After 18. Written, to be verified with a real account.
21. Sync "mark unread" with WhatsApp and Matrix. After 20. Matrix done; WhatsApp to be verified with a real account.

**0.6 Polish**

22. Tips: after 1–2 days, one dismissible tip at a time; all in Settings → Tips.
23. Translation groundwork: translation function and English strings, the sidebar migrated.
24–27. UI text into the strings, one batch each: chat list; conversation and composer; settings; login and dialogs. After 23.
28. A check that fails the build on new hard-coded UI text. After 24–27.
29. Accessibility: everything reachable by keyboard, visible focus.
30. Accessibility: labels on icon buttons, contrast in both themes.

**0.7 Organize** and **0.9 Contacts**: design session first, then tickets.

**0.8 Security** (each review files its findings as issues)

31. Local socket and API: who can connect, file permissions.
32. Link previews and opening URLs.
33. Received files and media, the media server, the Tauri settings (CSP, allowed commands).
34. Secrets on disk and logs.
35. Dependencies: known vulnerabilities, update policy.

**1.0-rc**

36. Automated upgrade test: a 0.3.x profile opens without a new login, settings and outbox kept.
37. Flathub submission (human). After 31–35.
38. Cut 1.0-rc, two weeks of fixes only (human). After all of the above.
