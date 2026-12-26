//! The media services of Windows and macOS, through souvlaki.
use super::{Count, address, cover_file};
use crate::music::Music;
use crate::playing::SKIP;
use crate::shared::texts;
use futures::StreamExt;
use futures::channel::mpsc;
use gpui::{AnyWindowHandle, App, AppContext, Context, Entity, Global, Task};
use sotto::{Event, TrackId};
use souvlaki::{MediaControlEvent, MediaControls, MediaMetadata, MediaPlayback, MediaPosition, PlatformConfig, SeekDirection};
use std::ffi::c_void;
use std::time::Duration;

/// Appears in the system. When it does not want that, the app works without media keys.
pub fn connect(window: AnyWindowHandle, cx: &mut App) {
    let place = place(window, cx);
    #[cfg(windows)]
    mark(place);
    let Ok(mut controls) = MediaControls::new(PlatformConfig { display_name: texts::app_name(), dbus_name: "sotto", hwnd: place }) else { return };
    // The system calls from threads of its own.
    let (send, mut commands) = mpsc::unbounded();
    let attached = controls.attach(move |command| {
        let _ = send.unbounded_send(command);
    });
    if attached.is_err() {
        return;
    }
    let keys = cx.new(|cx| {
        cx.subscribe(&Music::entity(cx), |keys: &mut MediaKeys, _, event, cx| match event {
            Event::Player | Event::Track(_) | Event::Queue | Event::Library | Event::Source => keys.tell(cx),
            Event::Picture(_) if keys.waits_for_cover => keys.tell(cx),
            _ => {}
        })
        .detach();
        let listen = cx.spawn(async move |_, cx| {
            while let Some(command) = commands.next().await {
                cx.update(|cx| obey(command, window, cx));
            }
        });
        let mut keys = MediaKeys {
            controls,
            told: None,
            waits_for_cover: false,
            _listen: listen,
            #[cfg(windows)]
            place,
            #[cfg(windows)]
            _remind: Task::ready(()),
        };
        keys.tell(cx);
        keys
    });
    cx.set_global(Handle(keys));
}

struct Handle(#[expect(dead_code, reason = "keeps the connection open")] Entity<MediaKeys>);
impl Global for Handle {}

struct MediaKeys {
    controls: MediaControls,
    told: Option<Told>,
    waits_for_cover: bool,
    _listen: Task<()>,
    #[cfg(windows)]
    place: Option<*mut c_void>,
    #[cfg(windows)]
    _remind: Task<()>,
}

/// What the system knows about the player.
struct Told {
    track: Option<Track>,
    #[cfg(target_os = "macos")]
    shuffle: bool,
    count: Count,
}

#[derive(PartialEq)]
struct Track {
    id: TrackId,
    title: String,
    artist: String,
    album: String,
    cover: Option<String>,
    length: Duration,
}

impl MediaKeys {
    /// Sends what is different from the last time. When the service is gone, nobody is there who could want to know.
    fn tell(&mut self, cx: &mut Context<Self>) {
        let (cover, waits) = cover_file(cx);
        self.waits_for_cover = waits;
        let now = Told {
            track: track(cover.as_deref().map(address), cx),
            #[cfg(target_os = "macos")]
            shuffle: Music::player(cx).shuffle,
            count: Count::now(cx),
        };
        let old = self.told.take();
        let other = old.as_ref().is_none_or(|old| old.track != now.track);
        if other {
            let _ = self.show(now.track.as_ref());
        }
        if other || old.as_ref().is_none_or(|old| old.count.playing != now.count.playing || now.count.jumped(&old.count)) {
            let _ = self.controls.set_playback(playback(&now));
            #[cfg(windows)]
            self.remind(now.count.playing, cx);
        }
        #[cfg(target_os = "macos")]
        if old.is_none_or(|old| old.shuffle != now.shuffle) {
            let _ = self.controls.set_shuffle(Some(now.shuffle));
        }
        self.told = Some(now);
    }

    fn show(&mut self, track: Option<&Track>) -> Result<(), souvlaki::Error> {
        // Windows keeps what it is not told, so a missing name is an empty one, and the last cover has to go.
        #[cfg(windows)]
        if track.is_none_or(|track| track.cover.is_none()) {
            let _ = self.forget_cover();
        }
        let nothing = MediaMetadata { title: Some(""), artist: Some(""), album: Some(""), cover_url: None, duration: None };
        self.controls.set_metadata(track.map_or(nothing, |track| MediaMetadata {
            title: Some(&track.title),
            artist: Some(&track.artist),
            album: Some(&track.album),
            cover_url: track.cover.as_deref(),
            duration: Some(track.length),
        }))
    }
}

#[cfg(windows)]
impl MediaKeys {
    /// Windows does not count on by itself. It wants to hear the position every five seconds.
    fn remind(&mut self, playing: bool, cx: &mut Context<Self>) {
        self._remind = if playing {
            cx.spawn(async move |keys, cx| {
                loop {
                    cx.background_executor().timer(Duration::from_secs(5)).await;
                    let told = keys.update(cx, |keys, cx| {
                        if let Some(told) = &mut keys.told {
                            told.count = Count::now(cx);
                            let _ = keys.controls.set_playback(playback(told));
                        }
                    });
                    if told.is_err() {
                        return;
                    }
                }
            })
        } else {
            Task::ready(())
        };
    }

    /// Removes the cover of the track before, which souvlaki cannot do.
    fn forget_cover(&self) -> windows::core::Result<()> {
        use windows::Media::SystemMediaTransportControls;
        use windows::Storage::Streams::RandomAccessStreamReference;
        use windows::Win32::{Foundation::HWND, System::WinRT::ISystemMediaTransportControlsInterop};
        let Some(place) = self.place else { return Ok(()) };
        let services = windows::core::factory::<SystemMediaTransportControls, ISystemMediaTransportControlsInterop>()?;
        // SAFETY: the window is open as long as the app runs.
        let controls: SystemMediaTransportControls = unsafe { services.GetForWindow(HWND(place)) }?;
        controls.DisplayUpdater()?.SetThumbnail(None::<&RandomAccessStreamReference>)
    }
}

fn track(cover: Option<String>, cx: &App) -> Option<Track> {
    let playing = Music::playing(cx)?;
    let album = playing.album.and_then(|album| Music::library(cx).row(album)).map(|album| album.title().to_owned());
    Some(Track {
        id: playing.track,
        title: playing.title.to_string(),
        artist: playing.artist_name.to_string(),
        album: album.unwrap_or_default(),
        cover,
        length: Duration::from_millis(Music::player(cx).length.into()),
    })
}

fn playback(told: &Told) -> MediaPlayback {
    let progress = Some(MediaPosition(Duration::from_secs_f64(told.count.position.max(0.) / 1000.)));
    match &told.track {
        None => MediaPlayback::Stopped,
        Some(_) if told.count.playing => MediaPlayback::Playing { progress },
        Some(_) => MediaPlayback::Paused { progress },
    }
}

/// Does what the user asked for with a key or in a panel of the system.
fn obey(command: MediaControlEvent, window: AnyWindowHandle, cx: &mut App) {
    let library = Music::library(cx);
    let signed = |direction| if direction == SeekDirection::Forward { 1. } else { -1. };
    match command {
        MediaControlEvent::Play => library.set_playing(true),
        MediaControlEvent::Pause | MediaControlEvent::Stop => library.set_playing(false),
        MediaControlEvent::Toggle => Music::toggle(cx),
        MediaControlEvent::Next => library.next(),
        MediaControlEvent::Previous => library.previous(),
        MediaControlEvent::Seek(direction) => Music::skip(signed(direction) * SKIP, cx),
        MediaControlEvent::SeekBy(direction, by) => Music::skip(signed(direction) * by.as_secs_f64(), cx),
        MediaControlEvent::SetPosition(MediaPosition(to)) => library.seek(to.as_millis().min(Music::player(cx).length.into()) as u32),
        MediaControlEvent::SetVolume(volume) => library.set_volume(volume.clamp(0., 1.) as f32),
        MediaControlEvent::SetShuffle(shuffle) => library.set_shuffle(shuffle),
        MediaControlEvent::Raise => {
            let _ = window.update(cx, |_, window, _| window.activate_window());
        }
        MediaControlEvent::Quit => {
            let _ = window.update(cx, |_, window, _| window.remove_window());
        }
        // The app opens no addresses.
        _ => {}
    }
}

/// Another copy of the app finds the window by this property. Titles and classes of windows can be the same in other programs.
#[cfg(windows)]
const MARK: windows::core::PCWSTR = windows::core::w!("org.sotto.Sotto");

#[cfg(windows)]
fn mark(place: Option<*mut c_void>) {
    use windows::Win32::{Foundation::HANDLE, Foundation::HWND, UI::WindowsAndMessaging::SetPropW};
    if let Some(place) = place {
        // SAFETY: the window is open. The value is only a number, and it goes with the window.
        let _ = unsafe { SetPropW(HWND(place), MARK, Some(HANDLE(1 as *mut c_void))) };
    }
}

/// Brings the window of a copy of the app that already runs to the front.
#[cfg(windows)]
pub async fn raise_other() -> bool {
    use windows::Win32::Foundation::{HWND, LPARAM};
    use windows::Win32::UI::WindowsAndMessaging::{
        EnumWindows, GetPropW, IsHungAppWindow, IsIconic, SW_RESTORE, SetForegroundWindow, ShowWindowAsync, SwitchToThisWindow,
    };
    use windows::core::BOOL;
    unsafe extern "system" fn look(window: HWND, found: LPARAM) -> BOOL {
        // SAFETY: `found` is the address of the variable below, which lives longer than the search.
        unsafe {
            let marked = !GetPropW(window, MARK).is_invalid();
            if marked {
                *(found.0 as *mut HWND) = window;
            }
            BOOL::from(!marked)
        }
    }
    let mut window = HWND::default();
    // SAFETY: `look` only runs during this call. A window that has closed since then makes the other calls fail, which is all they do.
    unsafe {
        // An error only says that the search ended early, which it does when it finds the window.
        let _ = EnumWindows(Some(look), LPARAM(&raw mut window as isize));
        if window.is_invalid() || IsHungAppWindow(window).as_bool() {
            return false;
        }
        if IsIconic(window).as_bool() {
            let _ = ShowWindowAsync(window, SW_RESTORE);
        }
        // Windows may refuse that to a program without a window. Then this one does what Alt+Tab does.
        if !SetForegroundWindow(window).as_bool() {
            SwitchToThisWindow(window, true);
        }
        true
    }
}

/// Where the services find the window. Only Windows needs that.
#[cfg(not(windows))]
fn place(_: AnyWindowHandle, _: &mut App) -> Option<*mut c_void> {
    None
}
#[cfg(windows)]
fn place(window: AnyWindowHandle, cx: &mut App) -> Option<*mut c_void> {
    use raw_window_handle::{HasWindowHandle, RawWindowHandle};
    let handle = window.update(cx, |_, window, _| match HasWindowHandle::window_handle(window).map(|handle| handle.as_raw()) {
        Ok(RawWindowHandle::Win32(handle)) => Some(handle.hwnd.get() as *mut c_void),
        _ => None,
    });
    handle.ok().flatten()
}
