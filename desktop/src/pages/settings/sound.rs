//! How it sounds: the output, how untouched the music gets there, the equaliser, and what happens between two tracks.
use super::equaliser::Equaliser;
use super::{SettingsPage, card, row, section};
use crate::music::{self, Music};
use crate::playing;
use crate::shared::{format, texts};
use crate::theme::{Theme, Typed};
use crate::ui::{ChoiceRow, Overlays, Segments, Switch, group};
use gpui::{AnyElement, App, Context, Entity, IntoElement, Role, SharedString, Window, div, prelude::*, px};
use sotto::{Dsd, Event, OutputKind, Sound};
use std::rc::Rc;

/// The lengths of a crossfade in seconds.
const FADES: [u32; 4] = [0, 3, 6, 12];
/// The most kbps for streaming. 0 is the file as it is.
const QUALITIES: [u32; 3] = [0, 320, 128];
/// Only Linux says which converter it is. Without that, DSD could go to one that makes noise of it.
const DSD: bool = cfg!(target_os = "linux");

pub struct SoundSettings {
    equaliser: Entity<Equaliser>,
}

impl SoundSettings {
    pub fn new(cx: &mut Context<SettingsPage>) -> Self {
        cx.subscribe(&Music::entity(cx), |_, _, event, cx| {
            if matches!(event, Event::Outputs | Event::Source) {
                cx.notify();
            }
        })
        .detach();
        Self { equaliser: cx.new(Equaliser::new) }
    }

    pub fn draw(&self, window: &mut Window, cx: &mut Context<SettingsPage>) -> [Option<AnyElement>; 2] {
        let theme = Theme::get(cx);
        let gap = px(theme.sizes.section_gap_tight);
        let library = Music::library(cx);
        let can_choose = library.source().can_choose_quality;
        let direct = library.output().filter(|output| output.can_direct() && output.present());
        let direct = direct.map(|output| (output.id().to_owned(), music::output_name(Some(output))));
        let left = div()
            .flex()
            .flex_col()
            .gap(gap)
            .child(outputs(&theme, window, cx))
            .children(direct.map(|(id, name)| original(id, &name, &theme, cx)))
            .when(can_choose, |left| left.child(streaming(&theme, cx)));
        let right = div().flex().flex_col().gap(gap).child(self.equaliser.clone()).child(between(&theme, cx));
        [Some(left.into_any_element()), Some(right.into_any_element())]
    }
}

/// Changes one of the settings and draws the page again.
fn change(how: impl FnOnce(&mut Sound), window: &mut Window, cx: &mut App) {
    let library = Music::library(cx);
    let mut sound = library.sound();
    how(&mut sound);
    library.set_sound(sound);
    window.refresh();
}

/// An output as the page shows it.
struct Place {
    id: String,
    name: String,
    detail: String,
    kind: OutputKind,
    in_use: bool,
    present: bool,
}

fn outputs(theme: &Theme, window: &mut Window, cx: &mut App) -> AnyElement {
    let shown = Music::library(cx).outputs().into_iter().filter(|output| output.present() || output.in_use());
    let places: Vec<Place> = shown
        .map(|output| Place {
            id: output.id().to_owned(),
            name: if output.id().is_empty() { texts::output_system().to_owned() } else { music::output_name(Some(output)) },
            detail: match output.rate() {
                _ if !output.present() => texts::output_missing().to_owned(),
                _ if output.id().is_empty() => texts::output_system_now(output.name()),
                0 => String::new(),
                rate => texts::path_up_to(&format::bits_and_rate(output.bits(), rate)),
            },
            kind: output.kind(),
            in_use: output.in_use(),
            present: output.present(),
        })
        .collect();
    let count = places.len();
    let mut stops = Vec::new();
    let mut rows = Vec::new();
    for (index, place) in places.into_iter().enumerate() {
        let row = ChoiceRow {
            id: ("output", index).into(),
            picture: playing::output_icon(place.kind, &place.name),
            name: place.name.into(),
            detail: place.detail.into(),
            on: place.in_use,
            bad: !place.present,
            place: (index, count),
            first_start: false,
        };
        let (id, called) = (place.id, row.name.clone());
        let choose = Rc::new(move |_, _: &mut Window, cx: &mut App| {
            if Music::library(cx).use_output(&id).is_err() {
                Overlays::say(texts::problem_no_output(&called), None, cx);
            }
        });
        let (row, stop) = row.draw(choose, window, cx);
        rows.push(row);
        stops.push(stop);
    }
    let head = div().h(px(32.)).mt(px(8.)).flex().items_center().typed(theme.types.group_title).text_color(theme.colours.text2);
    // The arrow keys only move here. Sound from another place takes the Enter key.
    let list = group(div().id("outputs"), stops, |_, _, _| {}).role(Role::RadioGroup).aria_label(texts::settings_play_on()).children(rows);
    section(texts::settings_play_on(), card(theme).child(head.child(texts::output_this_computer())).child(list), theme).into_any_element()
}

/// The way past the mixer of the system, for outputs that have one.
fn original(id: String, name: &str, theme: &Theme, cx: &mut App) -> AnyElement {
    let library = Music::library(cx);
    let direct = library.sound().direct;
    let dsd = direct && library.dsd(&id) == Dsd::Dop;
    let straight = texts::settings_direct(name);
    let first = Switch::new("direct", straight.clone(), direct, |on, window, cx| change(|sound| sound.direct = on, window, cx));
    let second = Switch::new("dsd", texts::settings_dsd(), dsd, move |on, window, cx| {
        let how = if on { Dsd::Dop } else { Dsd::Convert };
        match Music::library(cx).set_dsd(&id, how) {
            // DSD can only stay as it is on the direct way.
            Ok(()) => change(|sound| sound.direct |= on, window, cx),
            Err(_) => Overlays::say(texts::problem_not_supported(), None, cx),
        }
    });
    let rows = card(theme)
        .child(row(straight, Some(texts::settings_direct_detail()), first, !DSD, theme))
        .when(DSD, |card| card.child(row(texts::settings_dsd(), Some(texts::settings_dsd_detail()), second, true, theme)));
    section(texts::settings_original_quality(), rows, theme).into_any_element()
}

fn streaming(theme: &Theme, cx: &App) -> AnyElement {
    let now = Music::library(cx).sound().quality;
    let chosen = QUALITIES.iter().position(|&kbps| kbps == now).unwrap_or(QUALITIES.len());
    let names = [texts::settings_quality_best(), texts::settings_quality_good(), texts::settings_quality_small()];
    let choice = Segments::new("quality", texts::settings_streaming_quality(), names, chosen, |index, window, cx| {
        change(|sound| sound.quality = QUALITIES[index], window, cx)
    });
    section(texts::settings_streaming_quality(), card(theme).child(div().py(px(10.)).child(choice)), theme).into_any_element()
}

fn between(theme: &Theme, cx: &App) -> AnyElement {
    let sound = Music::library(cx).sound();
    let same = Switch::new("same-volume", texts::settings_same_volume(), sound.same_volume, |on, window, cx| {
        change(|sound| sound.same_volume = on, window, cx)
    });
    let names = FADES.map(|seconds| match seconds {
        0 => SharedString::from(texts::settings_crossfade_off()),
        seconds => texts::settings_crossfade_seconds(seconds.into()).into(),
    });
    let chosen = FADES.iter().position(|seconds| seconds * 1000 == sound.crossfade).unwrap_or(FADES.len());
    let fade = Segments::new("crossfade", texts::settings_crossfade(), names, chosen, |index, window, cx| {
        change(|sound| sound.crossfade = FADES[index] * 1000, window, cx)
    });
    let rows = card(theme).child(row(texts::settings_same_volume(), None, same, false, theme)).child(row(
        texts::settings_crossfade(),
        None,
        fade.small(),
        true,
        theme,
    ));
    section(texts::settings_between_tracks(), rows, theme).into_any_element()
}
