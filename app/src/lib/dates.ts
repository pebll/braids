// dates.ts
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

// Poll options for finding a date (#84): every chosen weekday at each chosen
// time, for some weeks from today or between two dates.

export interface DateChoice {
  days: number[]; // 0 Sunday .. 6 Saturday, as Date.getDay()
  times: string[]; // "18:00"; none: the days only
  range: 'weeks' | 'dates';
  weeks: number;
  from: string; // "2026-01-31", inclusive
  to: string;
}

const pad = (n: number) => String(n).padStart(2, '0');

// a day as <input type="date"> has it, in local time
export function dateInput(d: Date): string {
  return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())}`;
}

export function addDays(d: Date, n: number): Date {
  return new Date(d.getFullYear(), d.getMonth(), d.getDate() + n);
}

function parseDay(s: string): Date | null {
  const m = /^(\d{4})-(\d{2})-(\d{2})$/.exec(s);
  return m ? new Date(Number(m[1]), Number(m[2]) - 1, Number(m[3])) : null;
}

function label(d: Date, time: string, year: boolean): string {
  const day = d.toLocaleDateString([], { weekday: 'short', day: 'numeric', month: 'short', ...(year ? { year: 'numeric' } : {}) });
  return time ? `${day}, ${d.toLocaleTimeString([], { hour: 'numeric', minute: '2-digit' })}` : day;
}

// The dates as option texts, earliest first, without those already past; at
// most `max` + 1, so that callers can tell there are too many.
export function dateOptions(c: DateChoice, max: number, now = new Date()): string[] {
  const today = addDays(now, 0);
  const start = c.range === 'weeks' ? today : parseDay(c.from);
  const end = c.range === 'weeks' ? addDays(today, Math.max(1, Math.floor(c.weeks) || 1) * 7 - 1) : parseDay(c.to);
  if (!start || !end || !c.days.length) return [];

  const times = [...new Set(c.times.filter((t) => /^\d{2}:\d{2}$/.test(t)))].sort();
  const options: string[] = []; // the year only where it could be mistaken
  for (let day = start < today ? today : start; day <= end; day = addDays(day, 1)) {
    if (!c.days.includes(day.getDay())) continue;
    for (const time of times.length ? times : ['']) {
      const [h, m] = time ? time.split(':').map(Number) : [23, 59];
      const at = new Date(day.getFullYear(), day.getMonth(), day.getDate(), h, m);
      if (at <= now) continue;
      options.push(label(at, time, day > addDays(now, 300)));
      if (options.length > max) return options;
    }
  }
  return options;
}
