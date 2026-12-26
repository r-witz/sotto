//! The buttons that the player bar and the page "Now playing" share.
use super::{Place, Stage};
use crate::music::{Music, Playing};
use crate::shared::{icons, texts};
use crate::theme::Theme;
use crate::ui::{Ground, IconButton};
use gpui::App;
use sotto::Repeat;

pub fn play(place: Place, cx: &App) -> IconButton {
    let player = Music::player(cx);
    let sizes = Theme::get(cx).sizes;
    let (icon, label) = if player.playing { (icons::PAUSE, texts::player_pause()) } else { (icons::PLAY, texts::player_play()) };
    let waits = Stage::waits(cx);
    let button = IconButton::new("play", icon, if waits { texts::player_waiting() } else { label })
        .waits(waits)
        .off(player.track.is_none())
        .action(|_, _, cx| Music::toggle(cx));
    match place {
        Place::Frame => button.size(sizes.bar_play, 19.).ground(Ground::Play),
        Place::Page => button.size(sizes.now_play, sizes.now_play_icon).ground(Ground::Accent),
    }
}

pub fn previous(place: Place, cx: &App) -> IconButton {
    let button = IconButton::new("previous", icons::PREVIOUS, texts::player_previous()).off(!Music::player(cx).can_previous);
    large(button, place, cx).action(|_, _, cx| Music::library(cx).previous())
}

pub fn next(place: Place, cx: &App) -> IconButton {
    let button = IconButton::new("next", icons::NEXT, texts::player_next()).off(!Music::player(cx).can_next);
    large(button, place, cx).action(|_, _, cx| Music::library(cx).next())
}

fn large(button: IconButton, place: Place, cx: &App) -> IconButton {
    let sizes = Theme::get(cx).sizes;
    if place == Place::Page { button.size(sizes.now_button, sizes.now_button_icon).bright(true) } else { button }
}

pub fn shuffle(place: Place, cx: &App) -> IconButton {
    let on = Music::player(cx).shuffle;
    let button = IconButton::new("shuffle", icons::SHUFFLE, texts::player_shuffle()).on(on);
    beside(button, place, cx).action(move |_, _, cx| Music::library(cx).set_shuffle(!on))
}

pub fn repeat(place: Place, cx: &App) -> IconButton {
    let repeat = Music::player(cx).repeat;
    let (icon, label) = match repeat {
        Repeat::ONE => (icons::REPEAT_ONE, texts::player_repeat_one()),
        Repeat::ALL => (icons::REPEAT, texts::player_repeat_all()),
        _ => (icons::REPEAT, texts::player_repeat_off()),
    };
    let button = IconButton::new("repeat", icon, label).on(repeat != Repeat::OFF);
    beside(button, place, cx).action(|_, _, cx| Music::turn_repeat(cx))
}

pub fn like(playing: &Playing, place: Place, cx: &App) -> IconButton {
    let icon = if playing.liked { icons::HEART_FILL } else { icons::HEART };
    let button = IconButton::new("like", icon, texts::player_like()).on(playing.liked);
    beside(button, place, cx).action(|_, _, cx| Music::like_playing(cx))
}

/// The smaller buttons have more room on the page.
fn beside(button: IconButton, place: Place, cx: &App) -> IconButton {
    if place == Place::Page { button.size(Theme::get(cx).sizes.now_side_button, 20.) } else { button }
}
