<!--
  PollDialog.svelte

  Copyright (c) 2026 braids contributors

  braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

  Create a poll in the open chat: a question, 2 to 12 options (a new empty
  one appears while typing in the last), single or multiple choice. The
  preset "Find a date" fills the options from a sentence (#84).
-->
<script lang="ts">
  import { Plus, X } from '@lucide/svelte';
  import { onMount, tick } from 'svelte';
  import * as api from '../lib/api';
  import { addDays, dateInput, dateOptions } from '../lib/dates';
  import { splitKey, store } from '../lib/store.svelte';
  import { tips } from '../lib/tips.svelte';
  import { ui } from '../lib/ui.svelte';

  let { chatKey }: { chatKey: string } = $props();

  const MAX = 12;
  let question = $state('');
  let options = $state(['', '']);
  let multiple = $state(false);
  let busy = $state(false);
  let questionInput: HTMLInputElement | undefined = $state();
  let list: HTMLDivElement | undefined = $state();

  // ---- presets: options made from a sentence ----
  const DAYS = [1, 2, 3, 4, 5, 6, 0].map((d) => {
    const date = new Date(2026, 1, 1 + d); // 1 Feb 2026 is a Sunday
    return { d, short: date.toLocaleDateString([], { weekday: 'short' }), long: date.toLocaleDateString([], { weekday: 'long' }) };
  });
  const NO_DATE = 'I can’t on any of these dates';
  const NO_INTEREST = 'I’m not interested';
  let preset = $state<'' | 'dates'>('');
  let days = $state([6, 0]);
  let times = $state(['18:00']);
  let range = $state<'weeks' | 'dates'>('weeks');
  let weeks = $state(3);
  let from = $state(dateInput(new Date()));
  let to = $state(dateInput(addDays(new Date(), 20)));
  let noDate = $state(true);
  let noInterest = $state(false);
  const answers = $derived([...(noDate ? [NO_DATE] : []), ...(noInterest ? [NO_INTEREST] : [])]);
  const dates = $derived(preset === 'dates' ? dateOptions({ days, times, range, weeks, from, to }, MAX - answers.length) : []);
  const tooMany = $derived(dates.length > MAX - answers.length);

  // the sentence changed: its options replace the list (which can then be
  // edited by hand)
  $effect(() => {
    if (preset !== 'dates') return;
    const made = [...dates.slice(0, MAX - answers.length), ...(dates.length ? answers : [])];
    while (made.length < 2) made.push('');
    options = made;
  });

  function setPreset(p: '' | 'dates') {
    if (p === preset) return;
    preset = p;
    if (p === 'dates') {
      tips.used('findDate');
      multiple = true;
      if (!question.trim()) question = 'When can you make it?';
    } else {
      options = ['', ''];
    }
  }

  // opened from the tip about it
  if (ui.pollDates) {
    ui.pollDates = false;
    setPreset('dates');
  }

  function toggleDay(d: number) {
    days = days.includes(d) ? days.filter((x) => x !== d) : [...days, d];
  }

  const filled = $derived(options.map((o) => o.trim()).filter(Boolean));
  const valid = $derived(!!question.trim() && filled.length >= 2 && !tooMany);

  onMount(() => questionInput?.focus());

  function close() {
    ui.pollFor = '';
    ui.focusComposer++;
  }

  // a new empty option once the last one is used
  $effect(() => {
    if (options[options.length - 1].trim() && options.length < MAX) options.push('');
  });

  async function addOption() {
    if (options.length >= MAX) return;
    options.push('');
    await tick();
    list?.querySelectorAll('input')[options.length - 1]?.focus();
  }

  function removeOption(i: number) {
    options.splice(i, 1);
    if (options.length < 2) options.push('');
  }

  async function send() {
    if (!valid || busy) return;
    busy = true;
    const [accountId, chatId] = splitKey(chatKey);
    try {
      await api.call('messages.send', { accountId, chatId, poll: { question: question.trim(), options: filled, multiple } });
      close();
    } catch (e) {
      store.toastError(e);
    } finally {
      busy = false;
    }
  }

  function onKey(e: KeyboardEvent) {
    if (e.key === 'Escape') {
      e.preventDefault();
      close();
    } else if (e.key === 'Enter' && (e.ctrlKey || e.metaKey)) {
      e.preventDefault();
      send();
    }
  }
</script>

<svelte:window onkeydown={onKey} />

<div class="scrim" role="presentation" onclick={(e) => e.target === e.currentTarget && close()}>
  <div class="dialog" role="dialog" aria-modal="true" aria-labelledby="poll-title">
    <div class="dialog-head">
      <h2 id="poll-title">New poll</h2>
      <button class="icon-btn" aria-label="Close" onclick={close}><X size={18} /></button>
    </div>
    <div class="dialog-body">
      <div class="field">
        <label for="poll-question">Question</label>
        <input id="poll-question" class="input" bind:this={questionInput} bind:value={question} maxlength="255" placeholder="Ask something" />
      </div>
      <div class="field">
        <span class="label" id="poll-preset">Preset</span>
        <div class="segmented" role="group" aria-labelledby="poll-preset">
          <button aria-pressed={preset === ''} onclick={() => setPreset('')}>None</button>
          <button aria-pressed={preset === 'dates'} onclick={() => setPreset('dates')}>Find a date</button>
        </div>
      </div>
      {#if preset === 'dates'}
        <div class="sentence">
          <div class="part">
            <span>Every</span>
            <span class="days" role="group" aria-label="Days">
              {#each DAYS as day (day.d)}
                <button class="pill" aria-pressed={days.includes(day.d)} aria-label={day.long} onclick={() => toggleDay(day.d)}>{day.short}</button>
              {/each}
            </span>
          </div>
          <div class="part">
            <span>at</span>
            {#each times as _, i (i)}
              <span class="time">
                <input class="input small" type="time" aria-label={`Time ${i + 1}`} bind:value={times[i]} />
                <button class="icon-btn sm" aria-label={`Remove time ${i + 1}`} onclick={() => times.splice(i, 1)}><X size={14} /></button>
              </span>
            {:else}
              <span class="any">any time</span>
            {/each}
            <button class="add" onclick={() => times.push(times.length ? '20:00' : '18:00')}><Plus size={14} />Add a time</button>
          </div>
          <div class="part">
            <select class="input small" aria-label="Period" bind:value={range}>
              <option value="weeks">for the next</option>
              <option value="dates">from</option>
            </select>
            {#if range === 'weeks'}
              <input class="input small weeks" type="number" min="1" max="52" aria-label="Weeks" bind:value={weeks} />
              <span>{weeks === 1 ? 'week' : 'weeks'}</span>
            {:else}
              <input class="input small" type="date" aria-label="From" bind:value={from} />
              <span>to</span>
              <input class="input small" type="date" aria-label="To" min={from} bind:value={to} />
            {/if}
          </div>
          <label class="check"><input type="checkbox" bind:checked={noDate} />Include “{NO_DATE}”</label>
          <label class="check"><input type="checkbox" bind:checked={noInterest} />Include “{NO_INTEREST}”</label>
          {#if tooMany}
            <p class="note" role="alert">Too many dates: a poll takes {MAX} options. Pick fewer days, times or weeks.</p>
          {:else if !dates.length}
            <p class="note" role="alert">No dates to come match this.</p>
          {/if}
        </div>
      {/if}
      <div class="field">
        <span class="label">Options</span>
        <div class="options" bind:this={list}>
          {#each options as _, i (i)}
            <div class="opt">
              <input class="input" aria-label={`Option ${i + 1}`} bind:value={options[i]} maxlength="100" placeholder={`Option ${i + 1}`}
                onkeydown={(e) => { if (e.key === 'Enter' && !e.ctrlKey && !e.metaKey) { e.preventDefault(); (e.currentTarget.parentElement?.nextElementSibling?.querySelector('input') as HTMLInputElement | null)?.focus(); } }} />
              {#if options.length > 2}
                <button class="icon-btn sm" aria-label={`Remove option ${i + 1}`} onclick={() => removeOption(i)}><X size={16} /></button>
              {/if}
            </div>
          {/each}
        </div>
        {#if options.length < MAX}
          <button class="add" onclick={addOption}><Plus size={16} />Add an option</button>
        {/if}
      </div>
      <label class="check"><input type="checkbox" bind:checked={multiple} />Allow multiple answers</label>
    </div>
    <div class="dialog-foot">
      <button class="btn" onclick={close}>Cancel</button>
      <button class="btn primary" class:working={busy} disabled={!valid || busy} onclick={send}>Send poll</button>
    </div>
  </div>
</div>

<style>
  .label { font-size: 13px; font-weight: 600; color: var(--text); }
  .options { display: flex; flex-direction: column; gap: 6px; max-height: 320px; overflow-y: auto; }
  .opt { display: flex; align-items: center; gap: 6px; }
  .opt .input { flex: 1; }
  .add { align-self: flex-start; display: inline-flex; align-items: center; gap: 6px; border: 0; background: none; padding: 4px 0; color: var(--accent); font-size: 13px; }
  .add:hover { text-decoration: underline; }
  .sentence { display: flex; flex-direction: column; gap: 10px; padding: 12px; border: 1px solid var(--border); border-radius: 10px; font-size: 14px; }
  .part { display: flex; flex-wrap: wrap; align-items: center; gap: 8px; }
  .days, .time { display: flex; flex-wrap: wrap; align-items: center; gap: 4px; }
  .pill { height: 30px; padding: 0 9px; border: 1px solid var(--border-strong); border-radius: 15px; background: transparent; color: var(--text); font-size: 13px; cursor: pointer; }
  .pill:hover { border-color: var(--accent); }
  .pill[aria-pressed='true'] { background: var(--accent); border-color: var(--accent); color: var(--on-accent); }
  .sentence .small { width: auto; height: 32px; padding: 0 8px; }
  .sentence .weeks { width: 60px; }
  .any { color: var(--text-muted); }
  .note { margin: 0; font-size: 13px; color: var(--danger); }
  .check { display: flex; align-items: center; gap: 8px; font-size: 14px; }
</style>
