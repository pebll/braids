<!--
  VerifyDialog.svelte

  Copyright (c) 2026 braids contributors

  braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

  Verifying this device (Matrix) with another signed-in device by comparing
  emojis: started in Settings or by the other device (store.verification,
  account.verification events).
-->
<script lang="ts">
  import { CircleCheck, CircleX, LoaderCircle, ShieldCheck, Smartphone } from '@lucide/svelte';
  import { openHelp } from '../lib/help';
  import { store } from '../lib/store.svelte';

  const v = $derived(store.verification!);
  const name = $derived(store.accountName(v.accountId));
  const device = $derived(v.otherDevice || 'your other device');
  const finished = $derived(v.state === 'done' || v.state === 'cancelled');

  const title = $derived(
    v.state === 'requested' ? 'Verify this device?'
    : v.state === 'emojis' ? 'Compare the emojis'
    : v.state === 'done' ? 'This device is verified'
    : v.state === 'cancelled' ? 'Verification stopped'
    : 'Verify this device',
  );

  function close() {
    if (!finished) store.verify(v.accountId, 'cancel');
    store.verification = null;
  }

  function onKey(e: KeyboardEvent) {
    if (e.key === 'Escape' && !e.defaultPrevented) close();
  }
</script>

<svelte:window onkeydown={onKey} />

<div class="scrim" role="presentation">
  <div class="dialog verify" role="dialog" aria-modal="true" aria-labelledby="verify-title">
    <div class="dialog-head"><h2 id="verify-title">{title}</h2></div>
    <div class="dialog-body">
      {#if v.state === 'requested'}
        <div class="lead"><Smartphone size={20} /><p><b>{device}</b> wants to verify braids ({name}). Accept only if you started this yourself.</p></div>
        <div class="foot">
          <button class="btn ghost" onclick={() => { store.verify(v.accountId, 'cancel'); store.verification = null; }}>Decline</button>
          <button class="btn primary" onclick={() => store.verify(v.accountId, 'accept')}>Accept</button>
        </div>
      {:else if v.state === 'emojis'}
        <p class="sub">Check that <b>{device}</b> shows the same emojis in the same order.</p>
        <ol class="emojis" aria-label="Emojis to compare">
          {#each v.emojis as e}
            <li><span class="emoji" aria-hidden="true">{e.emoji}</span><span class="name">{e.name}</span></li>
          {/each}
        </ol>
        <div class="foot">
          <button class="btn ghost" onclick={() => store.verify(v.accountId, 'mismatch')}>They don’t match</button>
          <button class="btn primary" onclick={() => store.verify(v.accountId, 'confirm')}>They match</button>
        </div>
      {:else if v.state === 'done'}
        <div class="result ok"><CircleCheck size={36} /><p>braids is now trusted by your other devices. Older encrypted messages unlock in the background.</p></div>
        <div class="foot"><button class="btn primary" onclick={() => (store.verification = null)}>Done</button></div>
      {:else if v.state === 'cancelled'}
        <div class="result"><CircleX size={36} /><p>{v.reason || 'The verification was cancelled.'}</p></div>
        <div class="foot">
          <button class="btn ghost" onclick={() => openHelp('verify-matrix')}>Help</button>
          <button class="btn ghost" onclick={() => (store.verification = null)}>Close</button>
          <button class="btn primary" onclick={() => store.verify(v.accountId, 'verify')}>Try again</button>
        </div>
      {:else}
        <div class="lead"><ShieldCheck size={20} /><p>Open Element (or another Matrix app where you are signed in as {name}) and accept the verification request there.</p></div>
        <div class="waiting"><LoaderCircle size={16} class="spin" />Waiting for {device}…</div>
        <div class="foot"><button class="btn ghost" onclick={close}>Cancel</button></div>
      {/if}
    </div>
  </div>
</div>

<style>
  .verify { width: 460px; }
  .lead { display: flex; gap: 12px; align-items: flex-start; color: var(--text-2); }
  .lead :global(svg) { flex-shrink: 0; margin-top: 2px; color: var(--accent); }
  .lead p { margin: 0; }
  .waiting { display: flex; align-items: center; gap: 8px; color: var(--text-muted); font-size: 13px; margin-top: 16px; }
  .emojis { list-style: none; margin: 16px 0 4px; padding: 0; display: grid; grid-template-columns: repeat(4, 1fr); gap: 12px 8px; }
  .emojis li { display: flex; flex-direction: column; align-items: center; gap: 4px; }
  .emoji { font-size: 34px; line-height: 40px; }
  .name { font-size: 12px; color: var(--text-2); }
  .result { display: flex; flex-direction: column; align-items: center; gap: 10px; text-align: center; padding: 8px 0; color: var(--text-muted); }
  .result.ok { color: var(--success, var(--accent)); }
  .result p { margin: 0; color: var(--text-2); }
  .foot { display: flex; justify-content: flex-end; gap: 8px; margin: 16px -20px -20px; padding: 14px 20px; border-top: 1px solid var(--border); }
</style>
