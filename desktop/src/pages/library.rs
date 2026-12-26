//! All albums, artists or playlists, with their number and the tools to sort, filter and find.
use super::frame::{empty, named, title, tools};
use super::grid::{Grid, Kind};
use super::tiles::Second;
use crate::music::Music;
use crate::playlists;
use crate::router::Place;
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed};
use crate::ui::menu::{Entry, Menu, Part};
use crate::ui::{Action, FieldEvent, Finder, FinderKind, Ground, Icon, IconButton, MainButton, Name, Overlays};
use gpui::{App, AppContext, Context, Entity, IntoElement, PathPromptOptions, Render, Role, SharedString, Window, div, prelude::*, px};
use sotto::{AlbumId, ArtistId, Event, Filter, Id, Item, Mark, PlaylistId, Sort};
use std::rc::Rc;

/// The height of everything above the grid, and where the row of tools stands in it.
const HEAD: f32 = 118.;
const TOOLS_TOP: f32 = 62.;

/// One way to sort or to filter.
pub struct Choice<T> {
    /// Remembers the choice between two starts.
    key: &'static str,
    name: fn() -> &'static str,
    what: T,
}

/// Something that has a page with all of its kind.
pub trait Listed: Kind + Id {
    /// The beginning of the names under which the choices are kept.
    const KEY: &'static str;
    /// The first one is what a new user sees.
    const SORTS: &'static [Choice<Sort>];
    const FILTERS: &'static [Choice<Filter>];
    fn title() -> &'static str;
    fn find_label() -> &'static str;
    fn nothing() -> &'static str;
    fn count(count: u64) -> String;
    fn second(_: Sort) -> Second {
        Second::Artist
    }
    /// What the bubble of the scroll bar says, when it is not a letter, a year or a number.
    fn place(self, _: Sort, _: &App) -> Option<String> {
        None
    }
}

const FILTERS: &[Choice<Filter>] = &[
    Choice { key: "", name: texts::library_filter_none, what: Filter::NONE },
    Choice { key: "here", name: texts::library_filter_here, what: Filter::HERE },
    Choice { key: "high-resolution", name: texts::library_filter_high_resolution, what: Filter::HIRES },
];

impl Listed for AlbumId {
    const KEY: &'static str = "albums";
    const SORTS: &'static [Choice<Sort>] = &[
        Choice { key: "", name: texts::library_sort_added, what: Sort::ADDED },
        Choice { key: "title", name: texts::library_sort_title, what: Sort::NAME },
        Choice { key: "artist", name: texts::library_sort_artist, what: Sort::ARTIST },
        Choice { key: "year", name: texts::library_sort_year, what: Sort::YEAR },
    ];
    const FILTERS: &'static [Choice<Filter>] = FILTERS;
    fn title() -> &'static str {
        texts::nav_albums()
    }
    fn find_label() -> &'static str {
        texts::library_find_in_albums()
    }
    fn nothing() -> &'static str {
        texts::library_no_albums()
    }
    fn count(count: u64) -> String {
        texts::count_albums(count)
    }
    fn second(sort: Sort) -> Second {
        if sort == Sort::YEAR { Second::YearAndArtist } else { Second::Artist }
    }
    fn place(self, sort: Sort, cx: &App) -> Option<String> {
        if sort != Sort::ADDED {
            return None;
        }
        super::dates::month(Music::library(cx).row(self)?.added())
    }
}

impl Listed for ArtistId {
    const KEY: &'static str = "artists";
    const SORTS: &'static [Choice<Sort>] = &[
        Choice { key: "", name: texts::library_sort_name, what: Sort::NAME },
        Choice { key: "added", name: texts::library_sort_added, what: Sort::ADDED },
        Choice { key: "albums", name: texts::library_sort_most_albums, what: Sort::COUNT },
    ];
    const FILTERS: &'static [Choice<Filter>] = FILTERS;
    fn title() -> &'static str {
        texts::nav_artists()
    }
    fn find_label() -> &'static str {
        texts::library_find_in_artists()
    }
    fn nothing() -> &'static str {
        texts::library_no_artists()
    }
    fn count(count: u64) -> String {
        texts::count_artists(count)
    }
}

impl Listed for PlaylistId {
    const KEY: &'static str = "playlists";
    const SORTS: &'static [Choice<Sort>] = &[Choice { key: "", name: texts::library_sort_added, what: Sort::OWN }];
    const FILTERS: &'static [Choice<Filter>] = &[Choice { key: "", name: texts::library_filter_none, what: Filter::NONE }];
    fn title() -> &'static str {
        texts::nav_playlists()
    }
    fn find_label() -> &'static str {
        texts::library_find_in_playlists()
    }
    fn nothing() -> &'static str {
        texts::library_no_playlists()
    }
    fn count(count: u64) -> String {
        texts::count_playlists(count)
    }
}

pub struct LibraryPage<K> {
    place: Place,
    grid: Entity<Grid<K>>,
    finder: Entity<Finder>,
    sort: usize,
    filter: usize,
    marks: Rc<Vec<Mark>>,
    /// How many there are without what the user looks for.
    total: usize,
}

impl<K: Listed> LibraryPage<K> {
    pub fn new(place: Place, window: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Library | Event::Source | Event::Playlists(_) | Event::Likes(_) => this.read(cx),
            Event::Player | Event::Track(_) => this.grid.update(cx, |_, cx| cx.notify()),
            _ => {}
        })
        .detach();
        let finder = cx.new(|cx| Finder::new(FinderKind::Tool, K::find_label(), &place.find.borrow(), window, cx));
        cx.subscribe_in(&finder, window, |this, finder, event, window, cx| match event {
            FieldEvent::Changed => {
                *this.place.find.borrow_mut() = finder.read(cx).text(cx);
                this.grid.update(cx, |grid, _| grid.restart());
                this.read(cx);
            }
            // The Enter key leads to the first of them.
            FieldEvent::Done => this.grid.update(cx, |grid, cx| grid.enter(window, cx)),
        })
        .detach();
        let grid = cx.new(|cx| Grid::new(K::title(), place.scroll.clone(), place.at.clone(), window, cx));
        let mut page = Self {
            place,
            grid,
            finder,
            sort: kept::<K, _>("sort", K::SORTS, cx),
            filter: kept::<K, _>("filter", K::FILTERS, cx),
            marks: Rc::default(),
            total: 0,
        };
        page.read(cx);
        page
    }

    fn read(&mut self, cx: &mut Context<Self>) {
        let library = Music::library(cx);
        // The filter for this device makes sense only with a server.
        if K::FILTERS[self.filter].what == Filter::HERE && !library.source().can_download {
            self.filter = 0;
        }
        let (sort, filter) = (K::SORTS[self.sort].what, K::FILTERS[self.filter].what);
        let find = self.place.find.borrow();
        let items = library.list::<K>(Item::Everything, sort, filter, &find).to_vec();
        self.total = if find.is_empty() { items.len() } else { library.list::<K>(Item::Everything, sort, filter, "").len() };
        drop(find);
        self.marks = Rc::new(library.marks(&items, sort));
        let letters = if matches!(sort, Sort::NAME | Sort::ARTIST) { self.marks.to_vec() } else { Vec::new() };
        self.grid.update(cx, |grid, cx| {
            grid.set(items);
            grid.letters(letters);
            grid.second(K::second(sort));
            cx.notify();
        });
        cx.notify();
    }

    fn choose(&mut self, what: &str, index: usize, cx: &mut Context<Self>) {
        let key = if what == "sort" { K::SORTS[index].key } else { K::FILTERS[index].key };
        *(if what == "sort" { &mut self.sort } else { &mut self.filter }) = index;
        Music::library(cx).set_note(&format!("{}.{what}", K::KEY), key);
        self.grid.update(cx, |grid, _| grid.restart());
        self.read(cx);
    }

    /// A button that opens a menu with choices.
    fn tool<T>(
        &self,
        what: &'static str,
        icon: Icon,
        choices: &'static [Choice<T>],
        chosen: usize,
        offered: fn(&Choice<T>, &App) -> bool,
        cx: &Context<Self>,
    ) -> IconButton {
        let name = (choices[chosen].name)();
        let sorting = what == "sort";
        let label = match (sorting, chosen) {
            (true, _) => texts::library_sort(name),
            (false, 0) => texts::library_filter().to_owned(),
            (false, _) => texts::library_filter_on(name),
        };
        let this = cx.entity();
        IconButton::new(what, icon, label).on(!sorting && chosen > 0).action(move |at, window, cx| {
            let heading = if sorting { texts::library_sort_by() } else { texts::library_show_only() };
            let mut menu = Menu::new(heading).part(Part::Heading(heading.into()));
            for (index, choice) in choices.iter().enumerate().filter(|(_, choice)| offered(choice, cx)) {
                let this = this.clone();
                let choose = move |_: &mut Window, cx: &mut App| this.update(cx, |page, cx| page.choose(what, index, cx));
                menu = menu.entry(Entry::new(None, (choice.name)(), choose).checked(index == chosen));
            }
            Overlays::open(menu, at, window, cx);
        })
    }

    /// The bubble of the scroll bar: a letter, a year, a month or a number of albums.
    fn name(&self) -> Name {
        let (grid, marks, sort) = (self.grid.clone(), self.marks.clone(), K::SORTS[self.sort].what);
        Rc::new(move |y, cx| {
            let grid = grid.read(cx);
            let index = grid.index_at(y);
            if let Some(name) = grid.items().get(index).and_then(|item| item.place(sort, cx)) {
                return Some(name.into());
            }
            let mark = marks[..marks.partition_point(|mark| mark.index <= index)].last()?;
            mark_name(mark.value, sort).map(SharedString::from)
        })
    }
}

/// The choice that was kept, by its place in the list.
fn kept<K: Listed, T>(what: &str, choices: &[Choice<T>], cx: &App) -> usize {
    let key = Music::library(cx).note(&format!("{}.{what}", K::KEY));
    choices.iter().position(|choice| choice.key == key).unwrap_or(0)
}

fn mark_name(value: u32, sort: Sort) -> Option<String> {
    match sort {
        _ if value == 0 => None,
        Sort::YEAR | Sort::ADDED => Some(value.to_string()),
        Sort::COUNT => Some(texts::count_albums(value.into())),
        _ if value == u32::from('#') => Some(texts::library_other_letters().to_owned()),
        _ => char::from_u32(value).map(String::from),
    }
}

/// What a new user sees: the way to their music.
fn no_music(cx: &App) -> impl IntoElement + use<> {
    let theme = Theme::get(cx);
    let title = div().typed(theme.types.empty_title).child(texts::folder_none());
    let detail = div().mb(px(20.)).typed(theme.types.body).text_color(theme.colours.text2).child(texts::folder_none_detail());
    let button = MainButton::new("choose", texts::welcome_choose_folder()).icon(icons::FOLDER).action(|_, _, cx| {
        let folders = cx.prompt_for_paths(PathPromptOptions { files: false, directories: true, multiple: true, prompt: None });
        let sotto = Music::sotto(cx);
        cx.spawn(async move |_| {
            let Ok(Ok(Some(folders))) = folders.await else { return };
            let _ = sotto.use_files();
            for folder in folders {
                let _ = sotto.add_folder(folder);
            }
        })
        .detach();
    });
    div().size_full().flex().flex_col().items_center().justify_center().gap(px(6.)).child(title).child(detail).child(button)
}

impl<K: Listed> Render for LibraryPage<K> {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let sizes = theme.sizes;
        let looking = !self.place.find.borrow().is_empty();
        if self.total == 0 && self.filter == 0 && !looking {
            return div().size_full().child(no_music(cx));
        }
        let count = K::count(self.total as u64);
        let count = if self.filter > 0 { format!("{count}, {}", (K::FILTERS[self.filter].name)().to_lowercase()) } else { count };
        let count =
            div().id("count").role(Role::Status).aria_label(count.clone()).typed(theme.types.body).text_color(theme.colours.text2).child(count);
        let head =
            div().h(px(HEAD)).pt(px(sizes.page_top)).child(title(K::title(), cx)).child(div().px(px(sizes.page_margin)).mt(px(4.)).child(count));
        let nothing = self.grid.read(cx).items().is_empty();
        let height = self.grid.update(cx, |grid, _| grid.lay(theme.page, HEAD, sizes));
        let list = if nothing {
            empty(K::nothing(), if looking { texts::library_try_fewer_words() } else { texts::library_no_filter_match() }, cx).into_any_element()
        } else {
            div().h(px(height)).child(self.grid.clone()).into_any_element()
        };

        let (row, floating) = tools(&self.place.scroll, TOOLS_TOP, &theme);
        self.finder.update(cx, |finder, _| finder.float(floating));
        let ground = if floating { Ground::Glass } else { Ground::Card };
        let mut buttons = Vec::new();
        if K::SORTS.len() > 1 {
            buttons.push(self.tool("sort", icons::SORT, K::SORTS, self.sort, |_, _| true, cx));
        }
        if K::FILTERS.len() > 1 {
            let offered = |choice: &Choice<Filter>, cx: &App| choice.what != Filter::HERE || Music::library(cx).source().can_download;
            buttons.push(self.tool("filter", icons::FILTER, K::FILTERS, self.filter, offered, cx));
        }
        if K::KEY == PlaylistId::KEY {
            let new: Action = Rc::new(|_, window, cx| playlists::create(window, cx));
            buttons.push(IconButton::new("new", icons::PLUS, texts::nav_new_playlist()).action(move |at, window, cx| new(at, window, cx)));
        }
        let row = row.children(buttons.into_iter().map(|button| button.ground(ground))).child(self.finder.clone());
        named(&self.place.scroll, [head.into_any_element(), list], Some(self.name()), cx).child(row)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_bubble_names_a_place_in_each_order() {
        assert_eq!(mark_name('S'.into(), Sort::NAME).as_deref(), Some("S"));
        assert_eq!(mark_name('#'.into(), Sort::ARTIST).as_deref(), Some("#"));
        assert_eq!(mark_name(1998, Sort::YEAR).as_deref(), Some("1998"));
        assert_eq!(mark_name(12, Sort::COUNT).as_deref(), Some("12 albums"));
        assert_eq!(mark_name(0, Sort::YEAR), None, "an unknown year has no name");
    }
}
