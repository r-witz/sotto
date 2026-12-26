//! The albums of a genre or of a decade.
use super::{TIGHT, head, kinds};
use crate::music::Music;
use crate::pages::column::Column;
use crate::pages::frame::frame;
use crate::pages::grid::Grid;
use crate::router::Place;
use crate::search::Search;
use crate::theme::Theme;
use gpui::{App, AppContext, Context, Entity, IntoElement, Render, SharedString, Window};
use sotto::{AlbumId, Event, Filter, Item, Sort};

pub struct CategoryPage {
    category: Item,
    place: Place,
    name: SharedString,
    albums: Entity<Grid<AlbumId>>,
}

impl CategoryPage {
    /// `category` is a genre or a decade.
    pub fn new(category: Item, place: Place, window: &mut Window, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |this, _, event, cx| match event {
            Event::Library | Event::Source => this.read(cx),
            Event::Player | Event::Track(_) => cx.notify(),
            _ => {}
        })
        .detach();
        let name = name(category, cx);
        // The field says where the user is, and writing goes on from there.
        Search::set(&name, window, cx);
        let albums = cx.new(|cx| Grid::new(name.clone(), place.scroll.clone(), place.at.clone(), window, cx));
        let mut page = Self { category, place, name, albums };
        page.read(cx);
        page
    }

    fn read(&mut self, cx: &mut Context<Self>) {
        let albums = Music::library(cx).list(self.category, Sort::ADDED, Filter::NONE, "").to_vec();
        self.albums.update(cx, |grid, _| grid.set(albums));
        cx.notify();
    }
}

fn name(category: Item, cx: &App) -> SharedString {
    let library = Music::library(cx);
    let name = match category {
        Item::Genre(genre) => library.row(genre).map(|row| kinds::genre_name(&row)),
        Item::Decade(decade) => library.row(decade).map(|row| kinds::decade_name(&row)),
        _ => None,
    };
    name.unwrap_or_default()
}

impl Render for CategoryPage {
    fn render(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let mut column = Column::new(cx);
        head(&mut column, &theme, cx);
        column.gap(TIGHT);
        column.section(self.name.clone(), None, cx);
        column.grid(&self.albums, cx);
        frame(&self.place.scroll, column.parts(), cx)
    }
}
