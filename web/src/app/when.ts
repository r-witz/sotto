// When something was played, in words: "This morning", "Monday", "March".
import * as text from '$/shared/texts';

const weekdays = [text.weekdaySunday, text.weekdayMonday, text.weekdayTuesday, text.weekdayWednesday, text.weekdayThursday, text.weekdayFriday, text.weekdaySaturday];
const months = [
  text.monthJanuary, text.monthFebruary, text.monthMarch, text.monthApril, text.monthMay, text.monthJune, text.monthJuly, text.monthAugust, text.monthSeptember, text.monthOctober,
  text.monthNovember, text.monthDecember,
];

/** Midnight before a moment. A day later is not always 24 hours later, so days are counted by the calendar. */
const day = (date: Date, back = 0) => new Date(date.getFullYear(), date.getMonth(), date.getDate() - back).getTime();

/** seconds: since 1970. 0: not known. */
export function when(seconds: number, now = new Date()): string {
  if (!seconds) return '';
  const date = new Date(seconds * 1000), time = date.getTime();
  if (time >= day(now)) return date.getHours() < 12 ? text.whenThisMorning : date.getHours() < 18 ? text.whenThisAfternoon : text.whenThisEvening;
  if (time >= day(now, 1)) return text.whenYesterday;
  if (time >= day(now, 6)) return weekdays[date.getDay()]!;
  if (time >= day(now, 13)) return text.whenLastWeek;
  const month = months[date.getMonth()]!;
  return date.getFullYear() === now.getFullYear() ? month : text.monthInYear(month, String(date.getFullYear()));
}
