<!--
  TipText.svelte

  Copyright (c) 2026 braids contributors

  braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

  The text of a tip, with shortcuts as keys.
-->
<script lang="ts">
  import { bindings, comboKeys } from '../lib/keybinds.svelte';
  import type { Tip } from '../lib/tips.svelte';

  let { tip }: { tip: Tip } = $props();
</script>

<!-- on one line: spaces between the parts are part of the text -->
{#each tip.text() as part}{#if typeof part === 'string'}{part}{:else if 'code' in part}<code>{part.code}</code>{:else}{@const combo = bindings(part.keys)[0]}{#if combo}<span class="combo">{#each comboKeys(combo) as k}<kbd>{k}</kbd>{/each}</span>{:else}(no shortcut set){/if}{/if}{/each}

<style>
  .combo { display: inline-flex; gap: 3px; vertical-align: 1px; }
  kbd { font-family: var(--mono); font-size: 11px; line-height: 16px; border: 1px solid var(--border-strong); border-bottom-width: 2px; border-radius: 4px; padding: 0 5px; min-width: 20px; text-align: center; color: var(--text); }
  code { font-family: var(--mono); font-size: 0.92em; color: var(--text); }
</style>
