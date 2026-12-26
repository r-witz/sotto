//! What the user searches for. The field is one and the same in the sidebar and on the search page.
use crate::router::{Moved, Route, Router};
use crate::shared::{icons, texts};
use crate::theme::{Layout, Theme};
use crate::ui::{Field, FieldEvent};
use gpui::{App, AppContext, Context, Entity, Global, Window};

pub struct Search(Entity<Field>);
impl Global for Search {}

impl Search {
    pub fn init(cx: &mut App) {
        let field = cx.new(|cx| Field::new(texts::nav_search(), cx).icon(icons::SEARCH).key("/").clear(texts::search_clear()));
        cx.set_global(Search(field));
    }

    /// The field, for the frame that is being drawn. On the search page of the narrow layout it is larger and says what it can find.
    pub fn field(cx: &mut App) -> Entity<Field> {
        let field = cx.global::<Search>().0.clone();
        let example = (Theme::get(cx).layout == Layout::Narrow).then(|| texts::search_placeholder().into());
        field.update(cx, |field, _| field.enlarge(example));
        field
    }

    pub fn text(cx: &App) -> String {
        cx.global::<Search>().0.read(cx).text().trim().to_owned()
    }

    pub fn entity(cx: &App) -> Entity<Field> {
        cx.global::<Search>().0.clone()
    }

    /// Shows a text that belongs to the page, such as the name of a genre.
    pub fn set(text: &str, window: &Window, cx: &mut App) {
        Self::entity(cx).update(cx, |field, cx| {
            if field.text() != text {
                field.set_text(text, window, cx);
            }
        });
    }

    /// Lets the field lead to the search page. The sidebar calls it once, since it is always there.
    pub fn follow<T: 'static>(window: &mut Window, cx: &mut Context<T>) {
        let field = Self::entity(cx);
        let focus = field.read(cx).focus.clone();
        cx.on_focus(&focus, window, |_, window, cx| {
            // The Tab key may pass the field. A click means it.
            if !window.last_input_was_keyboard() && !is_search(Router::route(cx)) {
                Self::show(window, cx);
            }
        })
        .detach();
        cx.subscribe_in(&field, window, |_, field, event, window, cx| {
            // Who writes on another page wants to search. When a page sets the text, the focus is not here.
            if *event == FieldEvent::Changed && Router::route(cx) != Route::Search && field.read(cx).focus.is_focused(window) {
                let text = field.read(cx).text().to_owned();
                Router::go(Route::Search, window, cx);
                Self::set(&text, window, cx);
                window.focus(&field.read(cx).focus.clone(), cx);
            }
        })
        .detach();
        cx.subscribe_in(&Router::entity(cx), window, |_, _, _: &Moved, window, cx| {
            if !is_search(Router::route(cx)) {
                Self::set("", window, cx);
            }
        })
        .detach();
    }

    /// Opens the search page and puts the caret into the field.
    pub fn show(window: &mut Window, cx: &mut App) {
        if !is_search(Router::route(cx)) {
            Router::go(Route::Search, window, cx);
        }
        Self::entity(cx).update(cx, |field, cx| {
            window.focus(&field.focus, cx);
            field.select_all(window, cx);
        });
    }
}

/// Whether the text in the field belongs to the page.
fn is_search(route: Route) -> bool {
    matches!(route, Route::Search | Route::Genre(_) | Route::Decade(_))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::music::{Health, Music};
    use crate::shell::{self, Shell};
    use crate::theme::Choice;
    use crate::ui::Overlays;
    use gpui::{Modifiers, TestAppContext, VisualTestContext, point, px};
    use std::path::PathBuf;

    /// A folder that goes away with the test.
    struct Folder(PathBuf);
    impl Folder {
        fn new(name: &str) -> Self {
            Self(std::env::temp_dir().join(format!("sotto-{name}-{}", std::process::id())))
        }
    }
    impl Drop for Folder {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(&self.0);
        }
    }

    /// The whole app on the page with the artists, with an empty library of its own.
    fn app(folder: &Folder) -> VisualTestContext {
        // Not the context of `gpui::test`: that one fails when another thread wakes the app, as the library does.
        let mut cx = TestAppContext::single();
        let data_folder = folder.0.clone();
        cx.update(|cx| {
            Theme::init(Choice::Dark, cx);
            let config = sotto::Config { data_folder, silent: true, ..Default::default() };
            assert!(Music::open(config, cx).is_ok(), "the library opens");
            // Otherwise the app begins with the question where the music is.
            assert!(Music::library(cx).use_files().is_ok(), "it plays files");
            shell::bind_keys(cx);
            Search::init(cx);
            Overlays::init(cx);
            Health::init(cx);
        });
        let (_, mut cx) = cx.add_window_view(|window, cx| Shell::new(Route::Artists, window, cx));
        // Only an active window tells what gets the keyboard.
        cx.update(|window, _| window.activate_window());
        cx.run_until_parked();
        cx
    }

    fn state(cx: &mut VisualTestContext) -> (Route, String, bool) {
        cx.update(|window, cx| {
            let field = Search::entity(cx);
            let field = field.read(cx);
            (Router::route(cx), field.text().to_owned(), field.focus.is_focused(window))
        })
    }

    #[test]
    fn quick_letters_all_arrive_on_the_page_that_they_open() {
        let folder = Folder::new("letters");
        let cx = &mut app(&folder);
        // As with the Tab key, which does not open the page.
        cx.update(|window, cx| window.focus(&Search::entity(cx).read(cx).focus.clone(), cx));
        cx.simulate_input("cra");
        assert_eq!(state(cx), (Route::Search, "cra".to_owned(), true));
    }

    #[test]
    fn a_click_into_the_field_opens_the_page_and_keeps_the_keyboard() {
        let folder = Folder::new("click");
        let cx = &mut app(&folder);
        cx.simulate_click(point(px(100.), px(88.)), Modifiers::default());
        assert_eq!(state(cx), (Route::Search, String::new(), true));
        cx.simulate_input("cra");
        assert_eq!(state(cx), (Route::Search, "cra".to_owned(), true));
    }

    #[test]
    fn the_words_stay_behind_with_the_page() {
        let folder = Folder::new("words");
        let cx = &mut app(&folder);
        cx.update(Search::show);
        cx.simulate_input("cra");
        cx.update(|window, cx| Router::go(Route::Artists, window, cx));
        cx.run_until_parked();
        assert_eq!(state(cx).1, "");
        cx.update(|window, cx| Router::step(-1, window, cx));
        cx.run_until_parked();
        assert_eq!(state(cx).1, "cra");
    }
}
