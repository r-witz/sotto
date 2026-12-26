//! What a page is made of, one part below the other. Lists and grids need to know where they begin, because only their visible part exists.
use super::frame::section;
use super::grid::{Grid, Kind};
use super::track_list::TrackList;
use crate::theme::Theme;
use gpui::{AnyElement, App, Entity, IntoElement, SharedString, div, prelude::*, px};
use std::rc::Rc;

pub struct Column {
    theme: Rc<Theme>,
    /// The height of the parts so far.
    height: f32,
    parts: Vec<AnyElement>,
}

impl Column {
    pub fn new(cx: &App) -> Self {
        Self { theme: Theme::get(cx), height: 0., parts: Vec::new() }
    }

    /// Adds a part and tells its height.
    pub fn add(&mut self, height: f32, part: impl IntoElement) {
        self.height += height;
        self.parts.push(part.into_any_element());
    }
    pub fn gap(&mut self, height: f32) {
        self.add(height, div().h(px(height)));
    }

    /// The title of a section, with something at its right end.
    pub fn section(&mut self, title: impl Into<SharedString>, end: Option<AnyElement>, cx: &App) {
        let sizes = self.theme.sizes;
        let head = section(title, cx).children(end);
        self.add(sizes.section_header + sizes.section_header_gap, div().px(px(sizes.page_margin)).child(head));
    }

    pub fn list(&mut self, list: &Entity<TrackList>, cx: &mut App) {
        let height = list.update(cx, |list, _| list.lay(self.height, &self.theme));
        self.add(height, div().h(px(height)).child(list.clone()));
    }
    /// A list next to something else: `below` the parts so far, and `left` from the edge of the page. It is not added as a part of its own.
    pub fn list_beside(&self, list: &Entity<TrackList>, below: f32, left: f32, cx: &mut App) -> Entity<TrackList> {
        list.update(cx, |list, _| list.lay_beside(self.height + below, left, &self.theme));
        list.clone()
    }
    pub fn grid<K: Kind>(&mut self, grid: &Entity<Grid<K>>, cx: &mut App) {
        let height = grid.update(cx, |grid, _| grid.lay(self.theme.page, self.height, self.theme.sizes));
        self.add(height, div().h(px(height)).child(grid.clone()));
    }

    pub fn parts(self) -> Vec<AnyElement> {
        self.parts
    }
}
