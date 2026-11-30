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

export function openHelp(topic?: HelpTopic) {
  api.openUrl(helpUrl(topic)).catch((e) => store.toastError(e));
}
