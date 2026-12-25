//! Events, and three ways to wait for them: on a thread, in an async executor, or by polling.
//!
//! The library calls `Bell::ring` from any of its threads. That wakes whoever waits, who then reads the events.
use crate::ids::*;
use crate::{Library, sys};
use std::future::poll_fn;
use std::sync::{Condvar, Mutex, MutexGuard};
use std::task::{Context, Poll, Waker};
use std::time::{Duration, Instant};

/// Something that changed. Request what is on screen again. Unread events of the same type are merged into one, and an id of `None` then means several.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[non_exhaustive]
pub enum Event {
    /// Another source is in use, or none, or the same one was opened again. Every id and list is invalid now: start again.
    Source,
    /// [`Library::sign_in_state`] has changed.
    SignIn,
    /// Lists may have changed. Request those on screen again.
    Library,
    /// [`scan_state`](crate::Sotto::scan_state) has changed. Comes at most a few times a second.
    Scan,
    /// Another track is playing, or none.
    Track(Option<TrackId>),
    /// [`player`](crate::Sotto::player) has changed: for example paused, the position after a seek, or the volume.
    Player,
    /// [`queue`](crate::Sotto::queue) has changed.
    Queue,
    /// An output appeared or disappeared, or another one is in use.
    Outputs,
    /// Something was liked or unliked.
    Likes(Option<Item>),
    /// A playlist has changed, or the list of playlists.
    Playlists(Option<PlaylistId>),
    /// Pins, recently played or the sections of the home page.
    Home,
    /// A requested picture is ready.
    Picture(Option<CoverId>),
    /// A cover has a new picture but keeps its id. Drop the textures you made of it, and its look. `None` stands for all covers.
    Covers(Option<CoverId>),
    /// The requested lyrics of a track are ready, or it has none.
    Lyrics(Option<TrackId>),
    /// The [`download_state`](crate::Sotto::download_state) of an item has changed.
    Downloads(Option<Item>),
    /// Something failed. With an item, it could not be played, and playback went on with the next one. Without one, saving or opening a source failed.
    Problem(Problem, Option<Item>),
}
impl Event {
    fn from_raw(e: sys::sotto_event) -> Option<Event> { // None for a type that this crate does not know
        let item = Item::from_raw(e.kind, e.id);
        Some(match e.r#type {
            sys::SOTTO_EVENT_SOURCE => Event::Source,
            sys::SOTTO_EVENT_SIGN_IN => Event::SignIn,
            sys::SOTTO_EVENT_LIBRARY => Event::Library,
            sys::SOTTO_EVENT_SCAN => Event::Scan,
            sys::SOTTO_EVENT_TRACK => Event::Track(TrackId::new(e.id)),
            sys::SOTTO_EVENT_PLAYER => Event::Player,
            sys::SOTTO_EVENT_QUEUE => Event::Queue,
            sys::SOTTO_EVENT_OUTPUTS => Event::Outputs,
            sys::SOTTO_EVENT_LIKES => Event::Likes(item),
            sys::SOTTO_EVENT_PLAYLISTS => Event::Playlists(PlaylistId::new(e.id)),
            sys::SOTTO_EVENT_HOME => Event::Home,
            sys::SOTTO_EVENT_PICTURE => Event::Picture(CoverId::new(e.id)),
            sys::SOTTO_EVENT_COVERS => Event::Covers(CoverId::new(e.id)),
            sys::SOTTO_EVENT_LYRICS => Event::Lyrics(TrackId::new(e.id)),
            sys::SOTTO_EVENT_DOWNLOADS => Event::Downloads(item),
            sys::SOTTO_EVENT_PROBLEM => Event::Problem(Problem(e.problem), item),
            _ => return None,
        })
    }
}

#[derive(Default)]
pub(crate) struct Bell { state: Mutex<Rung>, rung: Condvar }
#[derive(Default)]
struct Rung { yes: bool, waker: Option<Waker> }
impl Bell {
    fn state(&self) -> MutexGuard<'_, Rung> { self.state.lock().unwrap_or_else(|e| e.into_inner()) }
    pub(crate) fn ring(&self) {
        let waker = { let mut state = self.state(); state.yes = true; state.waker.take() };
        self.rung.notify_all();
        if let Some(waker) = waker { waker.wake() } // this runs code of the executor, so not under the lock
    }
    fn quiet(&self) { self.state().yes = false }
}

impl Library {
    /// The next event, if there is one. No text may be borrowed at this point: see [the crate documentation](crate#sotto-and-library).
    pub fn next_event(&mut self) -> Option<Event> {
        loop {
            let mut raw = sys::sotto_event { r#type: 0, problem: 0, kind: 0, id: 0 };
            // SAFETY: this borrows the Library exclusively, so nobody holds a text that the call could free.
            if unsafe { sys::sotto_next_event(self.raw(), &mut raw) } == 0 { return None }
            if let Some(event) = Event::from_raw(raw) { return Some(event) }
        }
    }
    /// Waits for the next event, for at most the given time.
    pub fn wait(&mut self, most: Duration) -> Option<Event> {
        let end = Instant::now().checked_add(most);
        loop {
            self.bell().quiet(); // before looking for events, so that a later one rings again
            if let Some(event) = self.next_event() { return Some(event) }
            let bell = self.bell();
            let mut state = bell.state();
            while !state.yes {
                let left = end.map_or(Duration::MAX, |end| end.saturating_duration_since(Instant::now()));
                if left.is_zero() { return None }
                state = bell.rung.wait_timeout(state, left).unwrap_or_else(|e| e.into_inner()).0;
            }
        }
    }
    /// Waits for the next event in any executor. Dropping the future loses no event.
    pub fn event(&mut self) -> impl Future<Output = Event> + Send + '_ { poll_fn(move |cx| self.poll_event(cx)) }
    /// The same as [`event`](Self::event), for a hand-written future or stream.
    pub fn poll_event(&mut self, cx: &mut Context<'_>) -> Poll<Event> {
        loop {
            self.bell().quiet();
            if let Some(event) = self.next_event() { return Poll::Ready(event) }
            let waker = cx.waker().clone();
            let mut state = self.bell().state();
            if state.yes { continue }
            let before = state.waker.replace(waker);
            drop(state);
            drop(before); // this runs code of the executor, so not under the lock
            return Poll::Pending;
        }
    }
}
