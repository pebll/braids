// tips.svelte.ts
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

// Tips: features worth knowing, one per day in a card below the chat list
// (TipCard.svelte), all of them in Settings → Tips. The first one comes the
// day after the first start. A tip shown once does not come back in the card;
// features already used are left out.
//
// A release with a new feature worth a tip adds it at the top of TIPS (at most
// one per release): it is then the next one everybody gets.

import * as api from './api';
import { chatMenu } from './actions';
import { bindings, type Action } from './keybinds.svelte';
import { settings } from './settings.svelte';
import { splitKey, store } from './store.svelte';
import { ui } from './ui.svelte';

export type TipId =
  | 'nextUnread' | 'search' | 'chatMenu' | 'media' | 'preview' | 'forward' | 'tray' | 'emphasis' | 'replyPrivately' | 'findDate' | 'shortcuts';

// text, the keys of a shortcut (as the user set it), or something to type
export type TipPart = string | { keys: Action } | { code: string };

export interface Tip {
  id: TipId;
  text: () => TipPart[];
  show?: () => void; // "Show me"
  when?: () => boolean; // else not shown in the card (for now)
}

const mark = (kind: 'bold' | 'italic') => ({ code: `${settings.emphasis[kind]}${kind}${settings.emphasis[kind]}` });

function canPoll(chatKey: string): boolean {
  const caps = store.accounts[splitKey(chatKey)[0]]?.capabilities;
  return !!caps?.polls && (!caps.pollsInGroupsOnly || !!store.chats[chatKey]?.isGroup);
}

function openSetting(name: string) {
  ui.settingsAccount = '';
  ui.settingsSection = 'general';
  ui.settingsTarget = name;
  ui.settingsOpen = true;
}

export const TIPS: Tip[] = [
  {
    id: 'nextUnread',
    text: () => [{ keys: 'nextUnread' }, ' jumps to the next unread chat.'],
    show: () => {
      store.setFilter({ kind: 'all' });
      if (store.chatList.some((c) => store.isUnread(c))) ui.runAction?.('nextUnread');
      else store.toast('You have no unread chats right now.');
    },
    when: () => bindings('nextUnread').length > 0,
  },
  {
    id: 'search',
    text: () => [{ keys: 'searchChats' }, ' searches your chats and messages, in every messenger.'],
    show: () => {
      store.setFilter({ kind: 'all' });
      ui.runAction?.('searchChats');
    },
    when: () => bindings('searchChats').length > 0,
  },
  {
    id: 'chatMenu',
    text: () => ['Right-click a chat to add it to Favorites, mute it or archive it.'],
    show: () => {
      if (ui.narrow) store.closeChat();
      store.search = '';
      const chat = store.chatList[0];
      if (!chat) return;
      requestAnimationFrame(() => {
        const row = document.querySelector('.chatlist .row')?.getBoundingClientRect();
        if (row) ui.openMenu({ x: row.left + row.width / 2, y: row.top + row.height / 2 }, chatMenu(chat));
      });
    },
    when: () => !Object.keys(settings.categories).length,
  },
  {
    id: 'media',
    text: () => ['See the photos, videos and files from all your messengers in one place.'],
    show: () => {
      ui.media = { chatKey: '' };
    },
  },
  {
    id: 'preview',
    text: () => ['Rest the mouse on a chat to read its latest messages without opening it.'],
    when: () => settings.chatPreview,
  },
  {
    id: 'forward',
    text: () => ['Forward a message from any messenger to any other: right-click it and choose “Forward…”.'],
    when: () => store.accountList.length > 1,
  },
  {
    id: 'tray',
    text: () => ['Closing the window keeps braids in the tray, so messages still arrive.'],
    show: () => openSetting('tray'),
    when: () => api.isTauri && settings.closeToTray,
  },
  {
    id: 'emphasis',
    text: () => [mark('bold'), ' and ', mark('italic'), ' work in every messenger. You can choose other markers.'],
    show: () => openSetting('emphasis'),
    when: () => settings.emphasisPreset === 'markdown',
  },
  {
    id: 'replyPrivately',
    text: () => ['Right-click a message in a group to reply privately to the person who wrote it.'],
    when: () => Object.values(store.chats).some((c) => c.isGroup),
  },
  {
    id: 'findDate',
    text: () => ['“Find a date” in a new poll makes the options from a sentence, like “every Sat at 18:00”.'],
    show: () => {
      if (store.current && canPoll(store.current)) {
        ui.pollDates = true;
        ui.pollFor = store.current;
      } else {
        store.toast('Open a group first, then click the poll button next to the message field.');
      }
    },
    when: () => Object.keys(store.chats).some(canPoll),
  },
  {
    id: 'shortcuts',
    text: () => ['Every keyboard shortcut can be changed. ', { keys: 'shortcuts' }, ' shows them all.'],
    show: () => {
      ui.shortcuts = true;
    },
    when: () => !Object.keys(settings.keybinds).length && bindings('shortcuts').length > 0,
  },
];

function day(time = Date.now()): string {
  const d = new Date(time);
  return `${d.getFullYear()}-${d.getMonth() + 1}-${d.getDate()}`;
}

class Tips {
  // the tip in the card
  get current(): Tip | undefined {
    if (!settings.tips) return undefined;
    return TIPS.find((t) => t.id === settings.tipState.current);
  }

  // Today's tip, if it is time for one. Only called while the window has the
  // focus: a tip nobody could see does not count as shown.
  refresh() {
    const s = settings.tipState;
    const today = day();
    if (!s.firstDay) {
      settings.tipState = { ...s, firstDay: today };
      settings.save();
      return;
    }
    if (!settings.tips || s.firstDay === today || s.lastDay === today) return;
    const next = TIPS.find((t) => !s.done.includes(t.id) && (t.when?.() ?? true));
    if (!next && !s.current) return;
    settings.tipState = next
      ? { ...s, lastDay: today, current: next.id, done: [...s.done, next.id] }
      : { ...s, current: '' };
    settings.save();
  }

  // The card's tip is done with; the next one comes tomorrow at the earliest.
  dismiss() {
    settings.tipState.current = '';
    settings.save();
  }

  // The feature was used: no tip about it any more.
  used(id: TipId) {
    const s = settings.tipState;
    if (s.done.includes(id) && s.current !== id) return;
    settings.tipState = { ...s, done: s.done.includes(id) ? s.done : [...s.done, id], current: s.current === id ? '' : s.current };
    settings.save();
  }
}

export const tips = new Tips();
