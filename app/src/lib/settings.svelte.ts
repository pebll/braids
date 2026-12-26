// settings.svelte.ts
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

// GUI settings, persisted per machine in localStorage (the daemon does not
// know about them).

import { EMPHASIS_PRESETS, type Emphasis, type EmphasisPreset } from './format';

export type Theme = 'system' | 'light' | 'dark';
export type TextSize = number;

// chat category set in braids; without one, a chat archived in the
// messenger counts as archived, else as default
export type ChatCategory = 'favorite' | 'default' | 'archived';

export interface AccountMeta {
  name?: string;
  color?: string;
  notify?: boolean;
}

export interface TipState {
  firstDay: string;
  lastDay: string;
  current: string;
  done: string[];
}

const KEY = 'braids.settings.v1';

class Settings {
  theme = $state<Theme>('system');
  textSize = $state<TextSize>(100);
  notifications = $state(true);
  notificationPreview = $state(true);
  securityNotices = $state(false); // changed security numbers do the same (#89)
  groupEvents = $state(false); // group events (joined, left, ...) move a chat up and count as new (#78)
  closeToTray = $state(true);
  sidebarCollapsed = $state(false);
  enterSends = $state(true);
  // bold and italic as typed in the message field (format.ts EMPHASIS_PRESETS)
  emphasisPreset = $state<EmphasisPreset>('markdown');
  customEmphasis = $state<Emphasis>({ bold: '**', italic: '*' });
  linkPreviews = $state(true); // fetch the title and image of linked pages
  videosExternal = $state(false); // play videos in the system's video player, not in braids (#55)
  checkUpdates = $state(true); // ask GitHub for a newer release once a day
  chatListWidth = $state(330); // px, dragged at the divider
  // favorites: their own folder in the sidebar, pinned at the top of the
  // chat lists, or both
  favorites = $state<'folder' | 'top' | 'both'>('folder');
  // grey unread counts on Favorites and the accounts in the sidebar (All
  // chats always shows the total, in the accent color)
  sidebarCounts = $state(true);
  chatPreview = $state(true); // hovering a chat in the list previews its messages
  accounts = $state<Record<string, AccountMeta>>({});
  categories = $state<Record<string, ChatCategory>>({}); // chat key -> category
  noticesSeen = $state<string[]>([]); // protocols whose one-time notice was confirmed (protocols.ts)
  tips = $state(true); // a tip per day below the chat list
  // the tips' progress (tips.svelte.ts): days as local dates; done: shown or
  // already used
  tipState = $state<TipState>({ firstDay: '', lastDay: '', current: '', done: [] });
  keybinds = $state<Partial<Record<string, string[]>>>({}); // action -> combos, only changed ones (keybinds.svelte.ts)

  // the markers in use: a preset's or the custom ones
  get emphasis(): Emphasis {
    return this.emphasisPreset === 'custom' ? this.customEmphasis : (EMPHASIS_PRESETS[this.emphasisPreset] ?? EMPHASIS_PRESETS.markdown);
  }

  constructor() {
    try {
      const saved = JSON.parse(localStorage.getItem(KEY) ?? '{}');
      for (const k of ['theme', 'textSize', 'notifications', 'notificationPreview', 'groupEvents', 'securityNotices', 'closeToTray', 'sidebarCollapsed', 'enterSends', 'emphasisPreset', 'customEmphasis', 'linkPreviews', 'videosExternal', 'checkUpdates', 'chatListWidth', 'favorites', 'sidebarCounts', 'chatPreview', 'accounts', 'categories', 'noticesSeen', 'tips', 'tipState', 'keybinds'] as const) {
        if (saved[k] !== undefined && (k !== 'textSize' || Number.isFinite(saved[k]) && saved[k] >= 50 && saved[k] <= 200)) (this as any)[k] = saved[k];
      }
    } catch {
      // defaults
    }
  }

  save() {
    try {
      localStorage.setItem(KEY, JSON.stringify({
        theme: this.theme,
        textSize: this.textSize,
        notifications: this.notifications,
        notificationPreview: this.notificationPreview,
        groupEvents: this.groupEvents,
        securityNotices: this.securityNotices,
        closeToTray: this.closeToTray,
        sidebarCollapsed: this.sidebarCollapsed,
        enterSends: this.enterSends,
        emphasisPreset: this.emphasisPreset,
        customEmphasis: this.customEmphasis,
        linkPreviews: this.linkPreviews,
        videosExternal: this.videosExternal,
        checkUpdates: this.checkUpdates,
        chatListWidth: this.chatListWidth,
        favorites: this.favorites,
        sidebarCounts: this.sidebarCounts,
        chatPreview: this.chatPreview,
        accounts: this.accounts,
        categories: this.categories,
        noticesSeen: this.noticesSeen,
        tips: this.tips,
        tipState: this.tipState,
        keybinds: this.keybinds,
      }));
    } catch {
      // storage unavailable: settings last for this session
    }
  }

  account(accountId: string): AccountMeta {
    if (!this.accounts[accountId]) this.accounts[accountId] = {};
    return this.accounts[accountId];
  }
}

export const settings = new Settings();
