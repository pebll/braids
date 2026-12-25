<!--
  TipCard.svelte

  Copyright (c) 2026 braids contributors

  braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

  The tip of the day, below the chat list (lib/tips.svelte.ts).
-->
<script lang="ts">
  import { Lightbulb, X } from '@lucide/svelte';
  import { untrack } from 'svelte';
  import { settings } from '../lib/settings.svelte';
  import { store } from '../lib/store.svelte';
  import { tips } from '../lib/tips.svelte';
  import TipText from './TipText.svelte';

  const tip = $derived(tips.current);

  // looks for today's tip when the window gets the focus, and now and then
  // while it has it (braids runs for days)
  $effect(() => {
    if (!settings.tips || !store.focused || !store.synced || !store.accountList.length) return;
    untrack(() => tips.refresh());
    const timer = setInterval(() => tips.refresh(), 10 * 60 * 1000);
    return () => clearInterval(timer);
  });

  function show() {
    const t = tip;
    tips.dismiss();
    t?.show?.();
  }

  function off() {
    tips.dismiss();
    settings.tips = false;
    settings.save();
    store.toast('No more tips. They are all in Settings → Tips.');
  }
</script>

{#if tip && !store.search}
  <aside class="tip" aria-label="Tip">
    <div class="top">
      <Lightbulb size={14} />Tip
      <button class="icon-btn sm" aria-label="Dismiss tip" title="Dismiss" onclick={() => tips.dismiss()}><X size={14} /></button>
    </div>
    <p><TipText {tip} /></p>
    <div class="acts">
      {#if tip.show}<button class="btn primary sm" onclick={show}>Show me</button>{/if}
      <button class="off" onclick={off}>No more tips</button>
    </div>
  </aside>
{/if}

<style>
  .tip {
    flex-shrink: 0; margin: 8px 10px 10px; padding: 8px 8px 10px 14px; border: 1px solid var(--border); border-radius: var(--radius-lg);
    background: var(--bg-2); font-size: 13.5px; line-height: 1.45; color: var(--text-2);
  }
  .top { display: flex; align-items: center; gap: 6px; font-size: 12px; font-weight: 600; color: var(--accent); }
  .top button { margin-left: auto; }
  p { margin: 0 6px 0 0; }
  .acts { display: flex; align-items: center; gap: 12px; margin-top: 8px; }
  .off { border: 0; background: none; padding: 4px 0; font-size: 12.5px; color: var(--text-muted); }
  .off:hover { color: var(--text); text-decoration: underline; }
</style>
