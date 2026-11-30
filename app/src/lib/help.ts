// help.ts
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

// The help page on the website (site/help.html) and its entries.

import * as api from './api';
import { store } from './store.svelte';

export const HELP_URL = 'https://pebll.github.io/braids/help.html';

// an entry's anchor in site/help.html
export type HelpTopic =
  | 'locked-messages'
  | 'verify-matrix'
  | 'recovery-key'
  | 'whatsapp-ban'
  | 'login-failed'
  | 'connection'
  | 'telegram-login'
  | 'whatsapp-login'
  | 'signal-login'
  | 'matrix-login';

export function helpUrl(topic?: HelpTopic): string {
  return topic ? `${HELP_URL}#${topic}` : HELP_URL;
}

const LOGIN_TOPICS: Record<string, HelpTopic> = {
  Telegram: 'telegram-login',
  WhatsAppMd: 'whatsapp-login',
  Signal: 'signal-login',
  Matrix: 'matrix-login',
};

// The FAQ entry for an error: a failed login (setup), or an account's error
// at runtime (a session that ended needs a new login, else the connection).
export function errorTopic(protocol: string, message: string, login = false): HelpTopic {
  const relogin = /logged out|no longer valid|token|unlinked|log ?in again|link .* again|session/i.test(message);
  if (login || relogin) return LOGIN_TOPICS[protocol] ?? 'login-failed';
  return 'connection';
}

export function openHelp(topic?: HelpTopic) {
  api.openUrl(helpUrl(topic)).catch((e) => store.toastError(e));
}
