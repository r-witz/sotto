//! What stands in the place of Home, Albums and Artists while there is no music: it is being looked for, or there is none.
use super::frame::title;
use crate::music::{Health, Music};
use crate::shared::texts;
use crate::sources;
use crate::theme::{Theme, Typed};
use crate::ui::{Look, TextButton, bars_of};
use gpui::{AnyElement, App, Role, SharedString, div, prelude::*, px};
use sotto::{Problem, Source};

/// `None` when there is music, and the page shows itself. `page` is its title.
pub fn instead_of_music(page: &'static str, cx: &App) -> Option<AnyElement> {
    let library = Music::library(cx);
    let (source, scan) = (library.source(), library.scan_state());
    let server = source.source != Source::LOCAL;
    if Health::first_scan(cx) {
        let what = if server { texts::scan_server_reading() } else { texts::scan_running() };
        return Some(notice(page, true, what, texts::scan_found(scan.added.into()).into(), None, cx));
    }
    if scan.running || !Health::empty(cx) {
        return None;
    }
    let choose = Some(texts::welcome_choose_folder());
    Some(match (server, scan.problem) {
        (true, Some(Problem::NO_CONNECTION)) => {
            notice(page, false, &texts::problem_server_gone(sources::name(source.source)), texts::problem_server_gone_detail().into(), None, cx)
        }
        (true, _) => notice(page, false, texts::scan_empty_library(), texts::scan_empty_library_detail().into(), None, cx),
        (false, _) if sources::folders(cx).is_empty() => notice(page, false, texts::folder_none(), texts::folder_none_detail().into(), choose, cx),
        (false, _) => notice(page, false, texts::scan_nothing_found(), texts::scan_nothing_found_detail().into(), choose, cx),
    })
}

fn notice(page: &'static str, busy: bool, what: &str, detail: SharedString, choose: Option<&'static str>, cx: &App) -> AnyElement {
    let theme = Theme::get(cx);
    let colours = theme.colours;
    let words =
        div()
            .id("notice")
            .role(Role::Status)
            .aria_label(format!("{what}, {detail}"))
            .px(px(theme.sizes.page_margin))
            .py(px(20.))
            .when(busy, |words| words.child(div().mb(px(16.)).child(bars_of(theme.sizes.empty_waves, true, colours.text, cx))))
            .child(div().mb(px(4.)).typed(theme.types.empty_title).child(what.to_owned()))
            .child(div().typed(theme.types.body).text_color(colours.text2).child(detail))
            .children(choose.map(|word| {
                div().mt(px(20.)).flex().child(TextButton::new("choose", word, Look::Solid).action(|_, _, cx| sources::pick_folders(cx)))
            }));
    div().id("page").role(Role::Main).size_full().pt(px(theme.sizes.page_top)).child(title(page, cx)).child(words).into_any_element()
}
