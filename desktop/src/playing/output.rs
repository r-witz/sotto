//! The menu of the outputs, and what happens to the sound on its way there.
use crate::menus::say;
use crate::music::{self, Music};
use crate::shared::{format, icons, texts};
use crate::ui::menu::{Entry, Menu, Part};
use crate::ui::{Icon, Overlays};
use gpui::{App, Bounds, Pixels, Window};
use sotto::OutputKind;

/// What happens to the sound on its way, and the other outputs.
pub fn open_outputs(at: Bounds<Pixels>, window: &mut Window, cx: &mut App) {
    let library = Music::library(cx);
    let player = library.player();
    let mut menu = Menu::new(texts::player_output()).width(312.);
    let path = library.path();
    // Before the first sound, nobody knows what the output will get.
    if player.track.is_some() && path.rate > 0 {
        let (title, text) = music::verdict(&path);
        let output = music::output_name(library.output());
        let source = library.source();
        let from = if source.name.is_empty() { texts::source_local() } else { source.name };
        let mut way = vec![(texts::path_from(from).into(), music::quality_long(&path.file).into())];
        way.extend(music::steps(&path, player.volume, &output).into_iter().map(|(what, detail)| (what.into(), detail.into())));
        way.push((texts::path_to(&output).into(), format::bits_and_rate(path.bits, path.rate).into()));
        menu = menu.part(Part::Title(title.into())).part(Part::Text(text.into())).part(Part::Path(way));
    }
    menu = menu.part(Part::Heading(texts::output_play_on().into()));
    for output in library.outputs().into_iter().filter(|output| output.present() || output.in_use()) {
        let (id, name) = (output.id().to_owned(), music::output_name(Some(output)));
        let detail = if !output.present() {
            Some(texts::output_missing().to_owned())
        } else if output.rate() > 0 {
            Some(texts::path_up_to(&format::bits_and_rate(output.bits(), output.rate())))
        } else {
            None
        };
        let said = name.clone();
        let entry = Entry::new(output_icon(output.kind(), &name), name, move |_, cx| {
            if Music::library(cx).use_output(&id).is_ok() {
                say(texts::message_playing_on(&said), None, cx);
            }
        });
        let entry = entry.checked(output.in_use());
        menu = menu.entry(match detail {
            Some(detail) => entry.detail(detail),
            None => entry,
        });
    }
    Overlays::open(menu, at, window, cx);
}

/// The output that the system chooses is most often the computer itself.
pub fn output_icon(kind: OutputKind, name: &str) -> Icon {
    match kind {
        OutputKind::USB => icons::USB,
        OutputKind::BUILT_IN => icons::LAPTOP,
        _ if name == texts::output_system() => icons::LAPTOP,
        _ => icons::SPEAKER,
    }
}
