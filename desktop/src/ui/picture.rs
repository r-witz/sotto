//! The picture of a thing in the library, whatever kind it is.
use super::{cover, mosaic};
use gpui::{AnyElement, App, IntoElement, px};
use sotto::CoverId;

#[derive(Clone, PartialEq)]
pub enum Picture {
    /// An album or a track.
    Cover(Option<CoverId>),
    /// An artist.
    Artist(Option<CoverId>),
    /// A playlist, with the covers of its first tracks. `None` stands for the liked tracks, which have a heart.
    Playlist(Option<Vec<CoverId>>),
}

impl Picture {
    /// Draws it with sides of `side`. Pictures of artists are circles, whatever the `radius`.
    pub fn draw(&self, side: f32, radius: f32, cx: &App) -> AnyElement {
        match self {
            Picture::Cover(id) => cover(*id, px(side), radius).plain().into_any_element(),
            Picture::Artist(id) => cover(*id, px(side), side / 2.).plain().into_any_element(),
            Picture::Playlist(covers) => mosaic(covers.as_deref(), side, radius, cx).into_any_element(),
        }
    }

    /// The covers it is made of: one, or four. Empty when it has none.
    pub fn parts(&self) -> [Option<CoverId>; 4] {
        match self {
            Picture::Cover(id) | Picture::Artist(id) => [*id, None, None, None],
            Picture::Playlist(covers) => match covers.as_deref().unwrap_or_default() {
                [a, b, c, d, ..] => [Some(*a), Some(*b), Some(*c), Some(*d)],
                few => [few.first().copied(), None, None, None],
            },
        }
    }
}
