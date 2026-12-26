//! The month in which something was added.
use crate::shared::texts;

/// "March 2025", from seconds since 1970. The month of the world's time is close enough for a place in a long list. `None` when the date is unknown.
pub fn month(seconds: i64) -> Option<String> {
    if seconds <= 0 {
        return None;
    }
    let (year, month) = year_and_month(seconds.div_euclid(86_400));
    let names = [
        texts::month_january,
        texts::month_february,
        texts::month_march,
        texts::month_april,
        texts::month_may,
        texts::month_june,
        texts::month_july,
        texts::month_august,
        texts::month_september,
        texts::month_october,
        texts::month_november,
        texts::month_december,
    ];
    Some(texts::month_in_year(names[month](), &year.to_string()))
}

/// The year, and the month from 0 to 11, of a day counted from 1970.
fn year_and_month(day: i64) -> (i64, usize) {
    // Counted from 1 March 2000, so that a leap day is the last day of its year. 400 years always have the same number of days.
    let day = day - 11_017;
    let (cycle, day) = (day.div_euclid(146_097), day.rem_euclid(146_097));
    let year = (day - day / 1_460 + day / 36_524 - day / 146_096) / 365;
    let day = day - (365 * year + year / 4 - year / 100);
    // From March on, five months in a row always have 153 days.
    let month = (5 * day + 2) / 153;
    let year = 2000 + 400 * cycle + year;
    if month < 10 { (year, month as usize + 2) } else { (year + 1, month as usize - 10) }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn finds_the_month_of_a_day() {
        let day = |seconds: i64| year_and_month(seconds / 86_400);
        assert_eq!(day(0), (1970, 0));
        assert_eq!(day(951_782_400), (2000, 1), "29 February 2000");
        assert_eq!(day(951_868_800), (2000, 2), "1 March 2000");
        assert_eq!(day(1_741_000_000), (2025, 2));
        assert_eq!(day(1_798_675_200), (2026, 11), "31 December 2026");
        assert_eq!(day(1_798_761_600), (2027, 0), "1 January 2027");
    }

    #[test]
    fn names_the_month() {
        assert_eq!(month(1_741_000_000).as_deref(), Some("March 2025"));
        assert_eq!(month(0), None);
    }
}
