//! Where the music is: the sources on the left, and what belongs to the chosen one on the right.
use super::{SettingsPage, card, section};
use crate::music::{Health, Music};
use crate::shared::{icons, texts};
use crate::sign_in::SignInDialog;
use crate::sources;
use crate::theme::{Theme, Typed};
use crate::ui::{ChoiceRow, Dialog, IconButton, Look, Overlays, TextButton, control, empty_box, group, icon_box};
use gpui::{AnyElement, App, Context, Div, IntoElement, Render, Role, SharedString, Task, Window, div, prelude::*, px};
use sotto::{Event, Filter, Item, Problem, Sort, Source, TrackId};
use std::io::ErrorKind;
use std::path::{Path, PathBuf};
use std::rc::Rc;

pub struct MusicSettings {
    tracks: usize,
    /// What is wrong with a folder. Looking takes long on a disk that sleeps, so it happens in the background.
    wrong: Vec<(PathBuf, &'static str)>,
    looking: Option<Task<()>>,
}

impl MusicSettings {
    pub fn new(cx: &mut Context<SettingsPage>) -> Self {
        cx.subscribe(&Music::entity(cx), |page: &mut SettingsPage, _, event, cx| match event {
            Event::Library | Event::Source => {
                page.music.tracks = tracks(cx);
                page.music.look(cx);
                cx.notify();
            }
            Event::Scan => {
                if !Music::library(cx).scan_state().running {
                    page.music.look(cx);
                }
                cx.notify();
            }
            Event::SignIn | Event::Downloads(_) => cx.notify(),
            _ => {}
        })
        .detach();
        cx.observe(&Health::entity(cx), |_, _, cx| cx.notify()).detach();
        let mut settings = Self { tracks: tracks(cx), wrong: Vec::new(), looking: None };
        settings.look(cx);
        settings
    }

    /// Finds out which folders cannot be read.
    fn look(&mut self, cx: &mut Context<SettingsPage>) {
        let folders = sources::folders(cx);
        let found = cx.background_spawn(async move {
            let wrong = |folder: PathBuf| match std::fs::read_dir(&folder) {
                Ok(_) => None,
                Err(error) if error.kind() == ErrorKind::PermissionDenied => Some((folder, texts::folder_not_allowed())),
                Err(_) => Some((folder, texts::folder_not_found())),
            };
            folders.into_iter().filter_map(wrong).collect::<Vec<_>>()
        });
        self.looking = Some(cx.spawn(async move |page, cx| {
            let wrong = found.await;
            let _ = page.update(cx, |page, cx| {
                page.music.wrong = wrong;
                cx.notify();
            });
        }));
    }

    pub fn draw(&self, window: &mut Window, cx: &mut Context<SettingsPage>) -> [Option<AnyElement>; 2] {
        let theme = Theme::get(cx);
        let here = Music::library(cx).source().source;
        let mut stops = Vec::new();
        let mut rows = Vec::new();
        for (index, source) in sources::ALL.into_iter().enumerate() {
            let row = ChoiceRow {
                id: ("source", index).into(),
                picture: sources::picture(source),
                name: sources::name(source).into(),
                detail: sources::detail(source, cx),
                on: source == here,
                bad: false,
                place: (index, sources::ALL.len()),
                first_start: false,
            };
            let (row, stop) = row.draw(Rc::new(move |_, window, cx| sources::choose(source, window, cx)), window, cx);
            rows.push(row);
            stops.push(stop);
        }
        // The arrow keys only move here. Another source is a big step, so it takes the Enter key.
        let list = group(div().id("sources"), stops, |_, _, _| {}).role(Role::RadioGroup).aria_label(texts::settings_your_music()).children(rows);
        let left = section(texts::settings_your_music(), card(&theme).child(list), &theme).into_any_element();
        let right = match here {
            Source::NONE => None,
            Source::LOCAL => Some(self.folders(&theme, window, cx)),
            server => Some(self.server(server, &theme, cx)),
        };
        [Some(left), right]
    }

    /// The number of tracks, or how far the scan is, and the button that starts one.
    fn head(&self, theme: &Theme, cx: &App) -> AnyElement {
        let scan = Music::library(cx).scan_state();
        let text = if scan.running && scan.done < scan.total {
            texts::scan_reading(scan.done.into(), scan.total.into())
        } else if scan.running && self.tracks == 0 {
            texts::scan_running().to_owned()
        } else {
            texts::count_tracks(self.tracks as u64)
        };
        let again = IconButton::new("scan", icons::REFRESH, texts::scan_again()).size(32., 17.).off(scan.running).action(|_, _, cx| {
            let _ = Music::library(cx).scan(false);
        });
        div()
            .h(px(32.))
            .mt(px(8.))
            .flex()
            .items_center()
            .justify_between()
            .typed(theme.types.group_title)
            .text_color(theme.colours.text2)
            .child(div().id("scan-state").role(Role::Status).aria_label(text.clone()).child(text))
            .child(div().mr(px(-5.)).child(again))
            .into_any_element()
    }

    /// Files that the last scan could not read.
    fn unreadable(&self, theme: &Theme, cx: &App) -> Option<AnyElement> {
        let scan = Music::library(cx).scan_state();
        (!scan.running && scan.unreadable > 0).then(|| {
            let text = texts::scan_unreadable(scan.unreadable.into());
            let row = div().id("unreadable").role(Role::Status).aria_label(text.clone()).h(px(44.)).flex().items_center();
            row.typed(theme.types.setting_detail).text_color(theme.colours.text2).child(text).into_any_element()
        })
    }

    fn folders(&self, theme: &Theme, window: &mut Window, cx: &mut Context<SettingsPage>) -> AnyElement {
        let sizes = theme.sizes;
        let rows = sources::folders(cx).into_iter().enumerate().map(|(index, folder)| {
            let wrong = self.wrong.iter().find(|(path, _)| *path == folder).map(|(_, what)| *what);
            let name = SharedString::from(sources::folder_name(&folder));
            let path = SharedString::from(cut(&folder));
            let detail = wrong.map_or(path, SharedString::from);
            // There is room for all of the path when it is read out.
            let spoken = wrong.map_or(folder.display().to_string(), str::to_owned);
            let colour = if wrong.is_some() { theme.colours.danger } else { theme.colours.text2 };
            let remove = IconButton::new(("remove", index), icons::CLOSE, texts::folder_remove(&name)).size(36., 17.);
            let words = div()
                .flex_1()
                .min_w_0()
                .child(div().truncate().typed(theme.types.setting_row).child(name.clone()))
                .child(div().truncate().typed(theme.types.setting_detail).text_color(colour).child(detail.clone()));
            div()
                .id(("folder", index))
                .role(Role::ListItem)
                .aria_label(format!("{name}, {spoken}"))
                .h(px(sizes.source_row))
                .flex()
                .items_center()
                .gap(px(14.))
                .border_b_1()
                .border_color(theme.colours.line)
                .child(icon_box(icons::FOLDER, sizes.source_icon, sizes.source_icon_radius, theme))
                .child(words)
                .child(div().mr(px(-8.)).child(remove.action(move |_, _, cx| sources::remove_folder(folder.clone(), cx))))
        });
        let rows: Vec<_> = rows.collect();
        let state = control("add-folder", window, cx);
        let add = div().id("add-folder").relative().role(Role::Button).aria_label(texts::folder_add());
        let add = state
            .listen(add, Some(Rc::new(|_, _, cx| sources::pick_folders(cx))))
            .h(px(sizes.source_row))
            .flex()
            .items_center()
            .gap(px(18.))
            .child(empty_box(icons::PLUS, sizes.source_icon, sizes.source_icon_radius, theme))
            .child(div().typed(theme.types.setting_row).child(texts::folder_add()))
            .child(state.ring(px(8.), cx));
        let list = card(theme).child(self.head(theme, cx)).children(rows).child(add).children(self.unreadable(theme, cx));
        section(texts::folder_title(), list, theme).into_any_element()
    }

    fn server(&self, server: Source, theme: &Theme, cx: &mut Context<SettingsPage>) -> AnyElement {
        let state = Music::library(cx).source();
        let name = SharedString::from(if state.user.is_empty() { state.name } else { state.user }.to_owned());
        let offline = Health::offline(cx);
        // Its message goes away after some seconds, and signing out would delete the downloads.
        let refused = Music::library(cx).scan_state().problem == Some(Problem::SIGN_IN);
        let detail = match (refused, offline) {
            (true, _) => texts::problem_sign_in_again(sources::name(server)),
            (_, true) => texts::source_no_connection().to_owned(),
            _ => sources::short(state.address).to_owned(),
        };
        let account = line(icons::ARTIST, name, detail, refused || offline, theme)
            .children(refused.then(|| {
                TextButton::new("sign-in", texts::sign_in_sign_in(), Look::Small).action(move |_, window, cx| SignInDialog::open(server, window, cx))
            }))
            .child(TextButton::new("sign-out", texts::sign_in_sign_out(), Look::Small).action(move |_, window, cx| ask(server, window, cx)));
        let list = card(theme).child(self.head(theme, cx)).child(account).children(downloads(theme, cx)).children(self.unreadable(theme, cx));
        section(sources::name(server), list, theme).into_any_element()
    }
}

/// A line of the card of a server: a picture and two lines of text.
fn line(icon: &'static str, title: impl Into<SharedString>, detail: String, bad: bool, theme: &Theme) -> Div {
    let sizes = theme.sizes;
    let words = div().flex_1().min_w_0().child(div().truncate().typed(theme.types.setting_row).child(title.into())).child(
        div()
            .truncate()
            .typed(theme.types.setting_detail)
            .text_color(if bad { theme.colours.danger } else { theme.colours.text2 })
            .child(SharedString::from(detail)),
    );
    div()
        .h(px(sizes.source_row))
        .flex()
        .items_center()
        .gap(px(14.))
        .child(icon_box(icon, sizes.source_icon, sizes.source_icon_radius, theme))
        .child(words)
}

/// What is on its way to this computer, or why it is not.
fn downloads(theme: &Theme, cx: &App) -> Option<AnyElement> {
    let now = Music::library(cx).download_state(Item::Everything);
    if !now.running && now.problem.is_none() {
        return None;
    }
    let title = if now.running { texts::download_running() } else { texts::download_failed() };
    let detail = match now.problem {
        Some(Problem::NO_SPACE) => texts::download_no_space().to_owned(),
        _ => texts::download_progress(now.done.into(), now.tracks.into()),
    };
    let label = format!("{title}, {detail}");
    Some(line(icons::DOWNLOAD, title, detail, !now.running, theme).id("downloads").role(Role::Status).aria_label(label).into_any_element())
}

fn tracks(cx: &App) -> usize {
    Music::library(cx).list::<TrackId>(Item::Everything, Sort::OWN, Filter::NONE, "").len()
}

/// A long path without its middle: the beginning says which disk it is, and the end which folder.
fn cut(folder: &Path) -> String {
    const MOST: usize = 46;
    let path: Vec<char> = folder.display().to_string().chars().collect();
    if path.len() <= MOST {
        return path.into_iter().collect();
    }
    let (start, end) = (MOST * 2 / 5, MOST - MOST * 2 / 5 - 1);
    path[..start].iter().chain(['…'].iter()).chain(&path[path.len() - end..]).collect()
}

/// Signing out deletes what cannot be brought back, so it asks first.
struct SignOut(Source);

fn ask(server: Source, window: &mut Window, cx: &mut App) {
    let question = cx.new(|_| SignOut(server));
    let width = Theme::get(cx).sizes.dialog_width_small;
    Overlays::show(Dialog::new(texts::sign_in_sign_out_question(sources::name(server)), question).width(width), window, cx);
}

impl Render for SignOut {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let server = self.0;
        let cancel = TextButton::new("cancel", texts::sign_in_cancel(), Look::Quiet).action(|_, window, cx| {
            Overlays::dismiss(window, cx);
        });
        let sign_out = TextButton::new("sign-out-now", texts::sign_in_sign_out(), Look::Solid).action(move |_, window, cx| {
            Overlays::dismiss(window, cx);
            Music::library(cx).sign_out(server);
        });
        let text = div().mt(px(-4.)).mb(px(20.)).typed(theme.types.body).text_color(theme.colours.text2);
        div()
            .child(text.child(if server == Source::HIFI { texts::sign_in_sign_out_detail_here() } else { texts::sign_in_sign_out_detail() }))
            .child(div().flex().gap(px(10.)).child(div().flex_1().child(cancel)).child(div().flex_1().child(sign_out)))
    }
}

#[cfg(test)]
mod tests {
    use super::cut;
    use std::path::Path;

    #[test]
    fn a_long_path_keeps_both_ends() {
        assert_eq!(cut(Path::new("/mnt/music")), "/mnt/music");
        let long = cut(Path::new("/run/media/somebody/A disk with a long name/Music/Records/Ünder the bridge"));
        assert_eq!(long.chars().count(), 46);
        assert!(long.starts_with("/run/media/somebod…") && long.ends_with("/Ünder the bridge"), "{long}");
    }
}
