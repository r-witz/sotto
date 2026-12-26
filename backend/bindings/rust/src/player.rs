//! Snapshots of the state of the library: the player, scans, downloads, sound settings, the source and outputs.
use crate::ids::*;
use crate::{Format, sys, text};
use std::marker::PhantomData;

/// The state of the player.
#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Player {
    /// Whether the play button shows "pause".
    pub playing: bool,
    /// Waiting for data from a server.
    pub waiting: bool,
    /// `None` when nothing plays.
    pub track: Option<TrackId>,
    /// The queue entry of the track.
    pub entry: Option<EntryId>,
    /// The length of the track in ms, or 0 when unknown.
    pub length: u32,
    /// The position in ms at the time [`at`](Player::at). Use [`position_now`](Player::position_now) for the position now.
    pub position: f64,
    /// The time at which `position` was right, in ms on the library's own clock.
    pub at: f64,
    /// The volume of the output in use, from 0 to 1 as a slider shows it.
    pub volume: f32,
    /// Whether the output in use is muted.
    pub muted: bool,
    /// What happens after the last track.
    pub repeat: Repeat,
    /// Whether the queue is shuffled.
    pub shuffle: bool,
    /// Whether to show the button for the next track.
    pub can_next: bool,
    /// Whether to show the button for the previous track.
    pub can_previous: bool,
    /// Where playback was started from.
    pub from: Option<Item>,
}
impl Player {
    pub(crate) fn new(p: sys::sotto_player) -> Self {
        Player { playing: p.playing != 0, waiting: p.waiting != 0, track: TrackId::new(p.track), entry: EntryId::new(p.entry), length: p.length, position: p.position, at: p.at, volume: p.volume,
            muted: p.muted != 0, repeat: Repeat(p.repeat), shuffle: p.shuffle != 0, can_next: p.can_next != 0, can_previous: p.can_previous != 0, from: Item::from_raw(p.from_kind, p.from) }
    }
    /// The playing position now, in ms. A `Player` stays valid until [`Event::Player`](crate::Event::Player) or [`Event::Track`](crate::Event::Track), so do
    /// not request it again only for this.
    pub fn position_now(&self) -> f64 {
        // SAFETY: sotto_now takes no arguments.
        let now = if self.playing && !self.waiting { self.position + (unsafe { sys::sotto_now() } - self.at).max(0.0) } else { self.position };
        if self.length == 0 { now } else { now.min(self.length.into()) }
    }
}

/// The progress of a scan, or the result of the last one.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[allow(missing_docs)]
pub struct Scan { pub running: bool, pub done: u32, /** Grows while folders are still being listed. */ pub total: u32, pub added: u32, pub changed: u32, pub removed: u32, pub unreadable: u32,
    /** Why the last scan failed, for example because a folder is missing. */ pub problem: Option<Problem> }
impl Scan {
    pub(crate) fn new(s: sys::sotto_scan_state) -> Self {
        Scan { running: s.running != 0, done: s.done, total: s.total, added: s.added, changed: s.changed, removed: s.removed, unreadable: s.unreadable, problem: check(s.problem).err() }
    }
}

/// The progress of a download.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[allow(missing_docs)]
pub struct Download { pub tracks: u32, pub done: u32, pub bytes: u64, pub bytes_done: u64, pub running: bool, pub problem: Option<Problem>,
    /** It is running, but waits for a connection that is not metered. */ pub waiting: bool }
impl Download {
    pub(crate) fn new(d: sys::sotto_download_state) -> Self { Download { tracks: d.tracks, done: d.done, bytes: d.bytes, bytes_done: d.bytes_done, running: d.running != 0, problem: check(d.problem).err(), waiting: d.waiting != 0 } }
}

/// Settings that apply to all outputs.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Sound {
    /// Plays every track equally loud. An album that is played as an album keeps the differences between its tracks.
    pub same_volume: bool,
    /// The length of the crossfade in ms. 0 plays without crossfade and without a gap.
    pub crossfade: u32,
    /// The maximum kbps for streaming, or 0 for the original file.
    pub quality: u32,
    /// The same for a metered connection.
    pub quality_mobile: u32,
    /// Uses the output exclusively and sends the samples unchanged, on outputs that [allow it](Output::can_direct).
    pub direct: bool,
}
impl Sound {
    pub(crate) fn new(s: sys::sotto_sound) -> Self { Sound { same_volume: s.same_volume != 0, crossfade: s.crossfade, quality: s.quality, quality_mobile: s.quality_mobile, direct: s.direct != 0 } }
    pub(crate) fn raw(self) -> sys::sotto_sound {
        sys::sotto_sound { same_volume: self.same_volume.into(), crossfade: self.crossfade, quality: self.quality, quality_mobile: self.quality_mobile, direct: self.direct.into() }
    }
}

/// How DSD files are sent to an output.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub enum Dsd {
    /// Converted to PCM.
    #[default]
    Convert,
    /// Unchanged, packed as DoP, as long as the volume is 1 and nothing else changes the sound. This also needs [`Sound::direct`].
    ///
    /// The converter must understand DoP. Any other converter plays quiet noise instead of music, and no system can detect that, so ask the user first.
    Dop,
}

/// How the sound of the current track reaches the output.
#[derive(Clone, Copy, PartialEq, Debug)]
pub struct SoundPath {
    /// The format of the file.
    pub file: Format,
    /// The rate sent to the output, in Hz.
    pub rate: u32,
    /// The number of bits sent to the output.
    pub bits: u32,
    /// The number of channels sent to the output.
    pub channels: u32,
    /// What changed the sound on the way.
    pub steps: Steps,
    /// Whether every sample reaches the output as it is in the file. If not, `steps` says why.
    pub exact: bool,
}
impl SoundPath {
    pub(crate) fn new(p: sys::sotto_path) -> Self { SoundPath { file: p.file.into(), rate: p.rate, bits: p.bits, channels: p.channels, steps: Steps(p.steps), exact: p.exact != 0 } }
}
macro_rules! steps { ($($name:ident = $c:ident)*) => {
    /// A set of steps.
    #[derive(Clone, Copy, PartialEq, Eq)]
    pub struct Steps(u32);
    #[allow(missing_docs)]
    impl Steps { $(pub const $name: Self = Self(sys::$c);)* }
    impl std::fmt::Debug for Steps {
        fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result { f.debug_set().entries([$((Self::$name, stringify!($name))),*].iter().filter(|(step, _)| self.contains(*step)).map(|(_, name)| name)).finish() }
    }
} }
steps! {
    LOSSY = SOTTO_PATH_LOSSY CONVERTED = SOTTO_PATH_CONVERTED VOLUME = SOTTO_PATH_VOLUME SAME_VOLUME = SOTTO_PATH_SAME_VOLUME EQUALISER = SOTTO_PATH_EQUALISER
    CROSSFADE = SOTTO_PATH_CROSSFADE RESAMPLED = SOTTO_PATH_RESAMPLED CHANNELS = SOTTO_PATH_CHANNELS FEWER_BITS = SOTTO_PATH_FEWER_BITS MIXER = SOTTO_PATH_MIXER
    DAMAGED = SOTTO_PATH_DAMAGED NOT_KNOWN = SOTTO_PATH_NOT_KNOWN DOP = SOTTO_PATH_DOP FROM_DSD = SOTTO_PATH_FROM_DSD DSD_REFUSED = SOTTO_PATH_DSD_REFUSED
}
impl Steps {
    /// Whether this set has all steps of `other`.
    pub fn contains(self, other: Steps) -> bool { self.0 & other.0 == other.0 }
    /// Whether the set is empty.
    pub fn is_empty(self) -> bool { self.0 == 0 }
}

/// The source of the music, and what it can do.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct SourceState<'l> {
    /// The type of the source.
    pub source: Source,
    /// The name of the server, or "" for local files.
    pub name: &'l str,
    /// The address of the server, or "" for local files.
    pub address: &'l str,
    /// The name of the user who is signed in.
    pub user: &'l str,
    /// The app should offer downloads.
    pub can_download: bool,
    /// The app should offer a choice of streaming quality.
    pub can_choose_quality: bool,
    /// The server has liked albums: show the heart on them. The list of all albums then holds only liked ones.
    pub saves_albums: bool,
    /// Whether the last request to the server was answered.
    pub connected: bool,
}
impl SourceState<'_> {
    pub(crate) fn new(s: sys::sotto_source) -> Self {
        // SAFETY: the texts belong to the library, and the callers bind '_ to a borrow of it.
        unsafe { SourceState { source: Source(s.r#type), name: text(s.name), address: text(s.address), user: text(s.user), can_download: s.can_download != 0,
            can_choose_quality: s.can_choose_quality != 0, saves_albums: s.saves_albums != 0, connected: s.connected != 0 } }
    }
}

/// The progress of signing in. Some servers give a `code` that the user enters in a browser at `link`. Both are "" when none is needed.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[allow(missing_docs)]
pub struct SignIn<'l> { pub source: Source, pub running: bool, pub problem: Option<Problem>, pub code: &'l str, pub link: &'l str }

/// A device that plays sound.
#[derive(Clone, Copy)]
pub struct Output<'l> { raw: sys::sotto_output, of: PhantomData<&'l str> }
// SAFETY: the texts do not change during 'l.
unsafe impl Send for Output<'_> {}
// SAFETY: as above.
unsafe impl Sync for Output<'_> {}
impl<'l> Output<'l> {
    pub(crate) fn new(raw: sys::sotto_output) -> Self { Output { raw, of: PhantomData } }
    /// The id for [`use_output`](crate::Sotto::use_output). "" stands for the output that the system chooses.
    pub fn id(&self) -> &'l str {
        // SAFETY: the text belongs to the library and does not change during 'l.
        unsafe { text(self.raw.id) }
    }
    /// The name that the system gives it.
    pub fn name(&self) -> &'l str {
        // SAFETY: as above.
        unsafe { text(self.raw.name) }
    }
    /// Whether the sound goes to this output.
    pub fn in_use(&self) -> bool { self.raw.in_use != 0 }
    /// Whether it is plugged in.
    pub fn present(&self) -> bool { self.raw.present != 0 }
    /// Whether the system would choose it.
    pub fn is_default(&self) -> bool { self.raw.is_default != 0 }
    /// Whether it can take the samples of the file unchanged, without the system's mixer.
    pub fn can_direct(&self) -> bool { self.raw.can_direct != 0 }
    /// The highest rate it accepts, in Hz. 0 when unknown.
    pub fn rate(&self) -> u32 { self.raw.rate }
    /// The highest number of bits it accepts. 0 when unknown.
    pub fn bits(&self) -> u32 { self.raw.bits }
    /// What it is, for a picture.
    pub fn kind(&self) -> OutputKind { OutputKind(self.raw.r#type) }
}
impl std::fmt::Debug for Output<'_> {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result { f.debug_struct("Output").field("id", &self.id()).field("name", &self.name()).field("in_use", &self.in_use()).finish() }
}

/// Finds a step that was added to sotto.h but not to this file.
#[test]
fn every_step_of_the_header_has_its_name() {
    let header = include_str!(concat!(env!("CARGO_MANIFEST_DIR"), "/../../include/sotto.h"));
    let steps: Vec<_> = header.split("SOTTO_PATH_").skip(1).filter_map(|rest| rest.split_once(" = 1 << ").filter(|(name, _)| !name.contains(' '))).collect();
    assert!(steps.len() >= 15);
    for (name, bit) in steps {
        let bit: u32 = bit.split(|c: char| !c.is_ascii_digit()).next().unwrap().parse().unwrap();
        assert_eq!(format!("{:?}", Steps(1 << bit)), format!("{{{name:?}}}"));
    }
}
