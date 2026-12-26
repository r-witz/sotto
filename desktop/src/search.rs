//! What the user searches for. The field is one and the same in the sidebar and on the search page.
use crate::shared::{icons, texts};
use crate::ui::Field;
use gpui::{App, AppContext, Entity, Global, Window};

pub struct Search(Entity<Field>);
impl Global for Search {}

impl Search {
    pub fn init(cx: &mut App) {
        let field = cx.new(|cx| Field::new(texts::nav_search(), cx).icon(icons::SEARCH).key("/"));
        cx.set_global(Search(field));
    }

    pub fn field(cx: &App) -> Entity<Field> {
        cx.global::<Search>().0.clone()
    }

    /// Puts the caret into the field.
    pub fn focus(window: &mut Window, cx: &mut App) {
        Self::field(cx).update(cx, |field, cx| {
            window.focus(&field.focus, cx);
            field.select_all(window, cx);
        });
    }
}
