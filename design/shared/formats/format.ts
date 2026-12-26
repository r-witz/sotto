import { formatBitsAndRate, formatDecibels, formatHours, formatLong, formatLongLossy, formatMinutes, formatShort, formatShortLossy } from './texts';

const two = (n: number) => String(n).padStart(2, '0');

/** Milliseconds as 3:42 or 1:11:11. */
export function time(ms: number): string {
  const s = Math.max(0, Math.floor(ms / 1000)), hours = Math.floor(s / 3600), minutes = Math.floor(s / 60) % 60;
  return hours ? hours + ':' + two(minutes) + ':' + two(s % 60) : minutes + ':' + two(s % 60);
}

export const timeLeft = (ms: number) => '−' + time(ms);

/** The length of an album or a queue: 42 min or 1 h 04. */
export function length(ms: number): string {
  const minutes = ms > 0 ? Math.max(1, Math.round(ms / 60000)) : 0;
  return minutes < 60 ? formatMinutes(minutes) : formatHours(String(Math.floor(minutes / 60)), two(minutes % 60));
}

export const decibels = (db: number) => formatDecibels((db > 0 ? '+' : db < 0 ? '−' : '') + Math.abs(db));

/** 44100 as 44.1. */
export const kilohertz = (rate: number) => String(rate / 1000);

export type Quality = { codec: string; bits: number; rate: number; kbps: number };
const dsd = (q: Quality) => q.codec + Math.round(q.rate / 44100);

/** FLAC 24/96, MP3 320 or DSD64. */
export function quality(q: Quality): string {
  if (q.codec === 'DSD') return dsd(q);
  if (q.bits) return formatShort(q.codec, q.bits, kilohertz(q.rate));
  return q.kbps ? formatShortLossy(q.codec, q.kbps) : q.codec;
}

/** FLAC, 24-bit, 96 kHz or MP3, 320 kbps. */
export function qualityLong(q: Quality): string {
  if (q.codec === 'DSD') return dsd(q);
  if (q.bits) return formatLong(q.codec, q.bits, kilohertz(q.rate));
  return q.kbps ? formatLongLossy(q.codec, q.kbps) : q.codec;
}

/** What is sent to the output: 24-bit, 96 kHz. */
export const bitsAndRate = (bits: number, rate: number) => formatBitsAndRate(bits, kilohertz(rate));
