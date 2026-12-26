//! When something was played, in words: "This morning", "Monday", "March".
use crate::shared::texts;
use gpui::SharedString;
use jiff::civil::{DateTime, Weekday};
use jiff::{Timestamp, tz::TimeZone};

/// The date and the time by the calendar of this computer.
pub fn now() -> DateTime {
    Timestamp::now().to_zoned_datetime(TimeZone::system()).datetime()
}

/// Words for a time in seconds since 1970. Empty when it is not known.
pub fn when(played: i64, now: DateTime) -> SharedString {
    if played == 0 {
        return SharedString::default();
    }
    let Ok(played) = Timestamp::from_second(played) else { return SharedString::default() };
    words(played.to_zoned_datetime(TimeZone::system()).datetime(), now)
}

fn words(played: DateTime, now: DateTime) -> SharedString {
    let days = played.date().until(now.date()).map_or(0, |span| span.get_days());
    match days {
        // A clock that was wrong may give a time that is still to come.
        ..=0 => match played.hour() {
            ..=11 => texts::when_this_morning(),
            12..=17 => texts::when_this_afternoon(),
            _ => texts::when_this_evening(),
        }
        .into(),
        1 => texts::when_yesterday().into(),
        2..=6 => weekday(played.weekday()).into(),
        7..=13 => texts::when_last_week().into(),
        _ if played.year() == now.year() => month(played.month()).into(),
        _ => texts::month_in_year(month(played.month()), &played.year().to_string()).into(),
    }
}

fn weekday(day: Weekday) -> &'static str {
    match day {
        Weekday::Monday => texts::weekday_monday(),
        Weekday::Tuesday => texts::weekday_tuesday(),
        Weekday::Wednesday => texts::weekday_wednesday(),
        Weekday::Thursday => texts::weekday_thursday(),
        Weekday::Friday => texts::weekday_friday(),
        Weekday::Saturday => texts::weekday_saturday(),
        Weekday::Sunday => texts::weekday_sunday(),
    }
}

fn month(month: i8) -> &'static str {
    match month {
        1 => texts::month_january(),
        2 => texts::month_february(),
        3 => texts::month_march(),
        4 => texts::month_april(),
        5 => texts::month_may(),
        6 => texts::month_june(),
        7 => texts::month_july(),
        8 => texts::month_august(),
        9 => texts::month_september(),
        10 => texts::month_october(),
        11 => texts::month_november(),
        _ => texts::month_december(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use jiff::civil::date;

    #[test]
    fn the_calendar_decides_not_the_hours_between() {
        // A Saturday, shortly after midnight.
        let now = date(2026, 12, 26).at(0, 30, 0, 0);
        let at = |year, month, day, hour| words(date(year, month, day).at(hour, 0, 0, 0), now).to_string();
        assert_eq!(at(2026, 12, 26, 0), "This morning");
        assert_eq!(at(2026, 12, 25, 23), "Yesterday");
        assert_eq!(at(2026, 12, 24, 9), "Thursday");
        assert_eq!(at(2026, 12, 20, 9), "Sunday");
        assert_eq!(at(2026, 12, 19, 9), "Last week");
        assert_eq!(at(2026, 12, 13, 9), "Last week");
        assert_eq!(at(2026, 12, 12, 9), "December");
        assert_eq!(at(2025, 12, 26, 9), "December 2025");
        let evening = date(2026, 12, 26).at(22, 0, 0, 0);
        assert_eq!(words(date(2026, 12, 26).at(12, 0, 0, 0), evening), "This afternoon");
        assert_eq!(words(date(2026, 12, 26).at(18, 0, 0, 0), evening), "This evening");
        assert_eq!(words(date(2026, 12, 27).at(9, 0, 0, 0), evening), "This morning", "a clock that was wrong");
    }
}
