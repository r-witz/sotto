#![allow(dead_code)]
use super::texts;

/// Milliseconds as "3:42" or "1:11:11".
pub fn time(ms: u64) -> String {
    let s = ms / 1000;
    let (hours, minutes, seconds) = (s / 3600, s / 60 % 60, s % 60);
    if hours > 0 { format!("{hours}:{minutes:02}:{seconds:02}") } else { format!("{minutes}:{seconds:02}") }
}

pub fn time_left(ms: u64) -> String {
    format!("−{}", time(ms))
}

/// The length of an album or a queue: "42 min" or "1 h 04".
pub fn length(ms: u64) -> String {
    let minutes = if ms > 0 { ((ms + 30_000) / 60_000).max(1) } else { 0 };
    if minutes < 60 {
        texts::format_minutes(minutes)
    } else {
        texts::format_hours(&(minutes / 60).to_string(), &format!("{:02}", minutes % 60))
    }
}

pub fn decibels(db: i32) -> String {
    let sign = if db > 0 { "+" } else if db < 0 { "−" } else { "" };
    texts::format_decibels(&format!("{sign}{}", db.abs()))
}

/// 44100 as "44.1".
pub fn kilohertz(rate: u32) -> String {
    (f64::from(rate) / 1000.0).to_string()
}

#[derive(Clone, Copy, Debug)]
pub struct Quality<'a> {
    pub codec: &'a str,
    pub bits: u32,
    pub rate: u32,
    pub kbps: u32,
}

fn dsd(q: Quality) -> String {
    format!("{}{}", q.codec, (f64::from(q.rate) / 44_100.0).round())
}

/// "FLAC 24/96", "MP3 320" or "DSD64".
pub fn quality(q: Quality) -> String {
    if q.codec == "DSD" {
        dsd(q)
    } else if q.bits > 0 {
        texts::format_short(q.codec, q.bits.into(), &kilohertz(q.rate))
    } else if q.kbps > 0 {
        texts::format_short_lossy(q.codec, q.kbps.into())
    } else {
        q.codec.to_owned()
    }
}

/// "FLAC, 24-bit, 96 kHz" or "MP3, 320 kbps".
pub fn quality_long(q: Quality) -> String {
    if q.codec == "DSD" {
        dsd(q)
    } else if q.bits > 0 {
        texts::format_long(q.codec, q.bits.into(), &kilohertz(q.rate))
    } else if q.kbps > 0 {
        texts::format_long_lossy(q.codec, q.kbps.into())
    } else {
        q.codec.to_owned()
    }
}

/// What is sent to the output: "24-bit, 96 kHz".
pub fn bits_and_rate(bits: u32, rate: u32) -> String {
    texts::format_bits_and_rate(bits.into(), &kilohertz(rate))
}
