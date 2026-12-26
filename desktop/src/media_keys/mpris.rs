//! MPRIS, the interface of Linux desktops for music players. It lives on the session bus as `org.mpris.MediaPlayer2.sotto`.
use crate::app::APP_ID;
use crate::music::Music;
use crate::shared::texts;
use gpui::{AnyWindowHandle, App, AppContext, AsyncApp, Context, Entity, Global, Task};
use mpris_server::zbus::{self, fdo};
use mpris_server::{
    LocalPlayerInterface, LocalRootInterface, LocalServer, LoopStatus, Metadata, PlaybackRate, PlaybackStatus, Property, Signal, Time, TrackId,
    Volume,
};
use sotto::{CoverId, Event, Repeat};
use std::path::Path;
use std::rc::Rc;
use std::task::Poll;
use std::time::Instant;

/// The side of the picture for the lock screen, in pixels.
const COVER: u32 = 512;

/// Appears on the bus. Without one, or when another copy of the app has the name, the app works without media keys.
pub fn connect(window: AnyWindowHandle, cx: &mut App) {
    let keys = cx.new(|cx| {
        cx.subscribe(&Music::entity(cx), |keys: &mut MediaKeys, _, event, cx| match event {
            Event::Player | Event::Track(_) | Event::Queue | Event::Library | Event::Source => keys.tell(cx),
            Event::Picture(_) if keys.waits_for_cover => keys.tell(cx),
            _ => {}
        })
        .detach();
        let connect = cx.spawn(async move |this, cx| {
            let Ok(server) = LocalServer::new("sotto", Bus { app: cx.clone(), window }).await else { return };
            let run = server.run();
            let connected = this.update(cx, |keys: &mut MediaKeys, cx| {
                keys.server = Some(Rc::new(server));
                keys.tell(cx);
            });
            if connected.is_ok() {
                run.await;
            }
        });
        MediaKeys { server: None, told: Told::now(None, cx), waits_for_cover: false, _connection: connect }
    });
    cx.set_global(Handle(keys));
}

struct Handle(#[expect(dead_code, reason = "keeps the connection open")] Entity<MediaKeys>);
impl Global for Handle {}

struct MediaKeys {
    server: Option<Rc<LocalServer<Bus>>>,
    told: Told,
    waits_for_cover: bool,
    _connection: Task<()>,
}

/// What the desktop knows about the player.
struct Told {
    status: PlaybackStatus,
    repeat: LoopStatus,
    shuffle: bool,
    volume: Volume,
    next: bool,
    previous: bool,
    metadata: Metadata,
    position: f64,
    at: Instant,
}

impl Told {
    fn now(cover: Option<&Path>, cx: &App) -> Self {
        let player = Music::player(cx);
        Told {
            status: status(cx),
            repeat: repeat(cx),
            shuffle: player.shuffle,
            volume: player.volume.into(),
            next: player.can_next,
            previous: player.can_previous,
            metadata: metadata(cover, cx),
            position: player.position_now(),
            at: Instant::now(),
        }
    }
}

impl MediaKeys {
    /// Sends what is different from the last time.
    fn tell(&mut self, cx: &mut Context<Self>) {
        let Some(server) = self.server.clone() else { return };
        let cover = Music::playing(cx).and_then(|playing| playing.cover);
        let (file, waits) = cover_file(cover, cx);
        self.waits_for_cover = waits;
        let now = Told::now(file.as_deref(), cx);
        let old = std::mem::replace(&mut self.told, now);
        let now = &self.told;

        let mut changes = Vec::new();
        let same_track = now.metadata.trackid() == old.metadata.trackid();
        if now.metadata != old.metadata {
            changes.push(Property::Metadata(now.metadata.clone()));
        }
        if now.status != old.status {
            changes.push(Property::PlaybackStatus(now.status));
        }
        if now.repeat != old.repeat {
            changes.push(Property::LoopStatus(now.repeat));
        }
        if now.shuffle != old.shuffle {
            changes.push(Property::Shuffle(now.shuffle));
        }
        if now.volume != old.volume {
            changes.push(Property::Volume(now.volume));
        }
        if now.next != old.next {
            changes.push(Property::CanGoNext(now.next));
        }
        if now.previous != old.previous {
            changes.push(Property::CanGoPrevious(now.previous));
        }
        // The desktop counts on by itself, so it only has to know when the position jumps.
        let passed = if old.status == PlaybackStatus::Playing { old.at.elapsed().as_secs_f64() * 1000. } else { 0. };
        let jumped = same_track && (now.position - old.position - passed).abs() > 1000.;
        let position = time(now.position);
        if changes.is_empty() && !jumped {
            return;
        }
        cx.spawn(async move |_, _| {
            // When the bus is gone, nobody is there who could want to know.
            if !changes.is_empty() {
                let _ = server.properties_changed(changes).await;
            }
            if jumped {
                let _ = server.emit(Signal::Seeked { position }).await;
            }
        })
        .detach();
    }
}

fn time(milliseconds: f64) -> Time {
    Time::from_micros((milliseconds * 1000.) as i64)
}

fn status(cx: &App) -> PlaybackStatus {
    let player = Music::player(cx);
    match player.track {
        None => PlaybackStatus::Stopped,
        Some(_) if player.playing => PlaybackStatus::Playing,
        Some(_) => PlaybackStatus::Paused,
    }
}

fn repeat(cx: &App) -> LoopStatus {
    match Music::player(cx).repeat {
        Repeat::ONE => LoopStatus::Track,
        Repeat::ALL => LoopStatus::Playlist,
        _ => LoopStatus::None,
    }
}

/// The cover as a file, and whether it is still being made.
fn cover_file(cover: Option<CoverId>, cx: &App) -> (Option<std::path::PathBuf>, bool) {
    match cover.map(|cover| Music::library(cx).cover_file(cover, COVER)) {
        Some(Poll::Ready(Ok(file))) => (Some(file.to_owned()), false),
        Some(Poll::Pending) => (None, true),
        _ => (None, false),
    }
}

fn metadata(cover: Option<&Path>, cx: &App) -> Metadata {
    let Some(playing) = Music::playing(cx) else { return Metadata::new() };
    let library = Music::library(cx);
    let track = format!("/org/sotto/track/{}", playing.track.get());
    let mut metadata = Metadata::builder().title(playing.title.to_string()).length(time(Music::player(cx).length.into())).build();
    metadata.set_trackid(TrackId::try_from(track).ok());
    metadata.set_artist((!playing.artist_name.is_empty()).then(|| [playing.artist_name.to_string()]));
    metadata.set_album(playing.album.and_then(|album| library.row(album)).map(|album| album.title().to_owned()));
    metadata.set_art_url(cover.map(address));
    metadata
}

/// The address of a file. Everything but letters, digits and a few signs is written as numbers.
fn address(file: &Path) -> String {
    let mut address = String::from("file://");
    for &byte in file.as_os_str().as_encoded_bytes() {
        match byte {
            b'a'..=b'z' | b'A'..=b'Z' | b'0'..=b'9' | b'/' | b'-' | b'_' | b'.' | b'~' => address.push(byte.into()),
            _ => address.push_str(&format!("%{byte:02X}")),
        }
    }
    address
}

/// Answers the desktop. Everything is read at the moment of the question.
struct Bus {
    app: AsyncApp,
    window: AnyWindowHandle,
}

impl Bus {
    fn read<T>(&self, read: impl FnOnce(&App) -> T) -> fdo::Result<T> {
        Ok(self.app.update(|cx| read(cx)))
    }
    fn act(&self, act: impl FnOnce(&App)) {
        self.app.update(|cx| act(cx));
    }
}

impl LocalRootInterface for Bus {
    async fn raise(&self) -> fdo::Result<()> {
        let _ = self.window.update(&mut self.app.clone(), |_, window, _| window.activate_window());
        Ok(())
    }
    async fn quit(&self) -> fdo::Result<()> {
        let _ = self.window.update(&mut self.app.clone(), |_, window, _| window.remove_window());
        Ok(())
    }
    async fn can_quit(&self) -> fdo::Result<bool> {
        Ok(true)
    }
    async fn fullscreen(&self) -> fdo::Result<bool> {
        Ok(false)
    }
    async fn set_fullscreen(&self, _: bool) -> zbus::Result<()> {
        Ok(())
    }
    async fn can_set_fullscreen(&self) -> fdo::Result<bool> {
        Ok(false)
    }
    async fn can_raise(&self) -> fdo::Result<bool> {
        Ok(true)
    }
    async fn has_track_list(&self) -> fdo::Result<bool> {
        Ok(false)
    }
    async fn identity(&self) -> fdo::Result<String> {
        Ok(texts::app_name().into())
    }
    async fn desktop_entry(&self) -> fdo::Result<String> {
        Ok(APP_ID.into())
    }
    async fn supported_uri_schemes(&self) -> fdo::Result<Vec<String>> {
        Ok(Vec::new())
    }
    async fn supported_mime_types(&self) -> fdo::Result<Vec<String>> {
        Ok(Vec::new())
    }
}

impl LocalPlayerInterface for Bus {
    async fn next(&self) -> fdo::Result<()> {
        self.act(|cx| Music::library(cx).next());
        Ok(())
    }
    async fn previous(&self) -> fdo::Result<()> {
        self.act(|cx| Music::library(cx).previous());
        Ok(())
    }
    async fn pause(&self) -> fdo::Result<()> {
        self.act(|cx| Music::library(cx).set_playing(false));
        Ok(())
    }
    async fn play_pause(&self) -> fdo::Result<()> {
        self.act(Music::toggle);
        Ok(())
    }
    async fn stop(&self) -> fdo::Result<()> {
        self.act(|cx| Music::library(cx).set_playing(false));
        Ok(())
    }
    async fn play(&self) -> fdo::Result<()> {
        self.act(|cx| Music::library(cx).set_playing(true));
        Ok(())
    }
    async fn seek(&self, offset: Time) -> fdo::Result<()> {
        self.act(|cx| Music::skip(offset.as_micros() as f64 / 1e6, cx));
        Ok(())
    }
    async fn set_position(&self, track: TrackId, position: Time) -> fdo::Result<()> {
        self.act(|cx| {
            // The rules of MPRIS: nothing happens when the track is not the one that plays any more, or not that long.
            let same = metadata(None, cx).trackid() == Some(track);
            let milliseconds = position.as_millis();
            if same && (0..=i64::from(Music::player(cx).length)).contains(&milliseconds) {
                Music::library(cx).seek(milliseconds as u32);
            }
        });
        Ok(())
    }
    async fn open_uri(&self, _: String) -> fdo::Result<()> {
        Err(fdo::Error::NotSupported(String::new()))
    }
    async fn playback_status(&self) -> fdo::Result<PlaybackStatus> {
        self.read(status)
    }
    async fn loop_status(&self) -> fdo::Result<LoopStatus> {
        self.read(repeat)
    }
    async fn set_loop_status(&self, status: LoopStatus) -> zbus::Result<()> {
        self.act(|cx| {
            Music::library(cx).set_repeat(match status {
                LoopStatus::None => Repeat::OFF,
                LoopStatus::Track => Repeat::ONE,
                LoopStatus::Playlist => Repeat::ALL,
            })
        });
        Ok(())
    }
    async fn rate(&self) -> fdo::Result<PlaybackRate> {
        Ok(1.)
    }
    async fn set_rate(&self, _: PlaybackRate) -> zbus::Result<()> {
        Ok(())
    }
    async fn shuffle(&self) -> fdo::Result<bool> {
        self.read(|cx| Music::player(cx).shuffle)
    }
    async fn set_shuffle(&self, shuffle: bool) -> zbus::Result<()> {
        self.act(|cx| Music::library(cx).set_shuffle(shuffle));
        Ok(())
    }
    async fn metadata(&self) -> fdo::Result<Metadata> {
        self.read(|cx| {
            let cover = Music::playing(cx).and_then(|playing| playing.cover);
            metadata(cover_file(cover, cx).0.as_deref(), cx)
        })
    }
    async fn volume(&self) -> fdo::Result<Volume> {
        self.read(|cx| Music::player(cx).volume.into())
    }
    async fn set_volume(&self, volume: Volume) -> zbus::Result<()> {
        self.act(|cx| Music::library(cx).set_volume(volume.clamp(0., 1.) as f32));
        Ok(())
    }
    async fn position(&self) -> fdo::Result<Time> {
        self.read(|cx| time(Music::player(cx).position_now()))
    }
    async fn minimum_rate(&self) -> fdo::Result<PlaybackRate> {
        Ok(1.)
    }
    async fn maximum_rate(&self) -> fdo::Result<PlaybackRate> {
        Ok(1.)
    }
    async fn can_go_next(&self) -> fdo::Result<bool> {
        self.read(|cx| Music::player(cx).can_next)
    }
    async fn can_go_previous(&self) -> fdo::Result<bool> {
        self.read(|cx| Music::player(cx).can_previous)
    }
    async fn can_play(&self) -> fdo::Result<bool> {
        Ok(true)
    }
    async fn can_pause(&self) -> fdo::Result<bool> {
        Ok(true)
    }
    async fn can_seek(&self) -> fdo::Result<bool> {
        Ok(true)
    }
    async fn can_control(&self) -> fdo::Result<bool> {
        Ok(true)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn addresses_have_no_spaces_and_no_accents() {
        assert_eq!(address(Path::new("/home/a b/Léa#1.jpg")), "file:///home/a%20b/L%C3%A9a%231.jpg");
    }
}
