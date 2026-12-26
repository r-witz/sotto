//! Where everything on Home is, in px from the top left corner of the page.
//!
//! The page knows all its heights before it is drawn. So sections can fold and unfold under the pointer without anything jumping, and what is
//! far outside of the window does not have to be drawn.
use crate::shared::tokens::columns;
use crate::theme::Theme;
use crate::ui::{ROW_INSET, TILE_TEXT};

/// The title of the page, and the titles above the pins and the recent list.
pub const HEAD: f32 = 94.;
pub const TOP_HEADER: f32 = 40.;
/// The gap between a section's header and its covers while it is folded, and how much of the covers is seen then.
pub const STRIP_GAP: f32 = 8.;
/// The names of artists have one line less than those of albums.
const DETAIL: f32 = 18.;
/// The covers behind a playlist look out above it.
const PLAYLIST_TOP: f32 = 18.;

#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Layout {
    pub margin: f32,
    /// The width between the margins.
    pub inner: f32,
    /// Pins and the recent list next to each other.
    pub two: bool,
    /// The width of the pins, and of the recent list.
    pub half: f32,
    pub pin: f32,
    pub pin_gap: f32,
    pub columns_gap: f32,
    /// The tiles in one row over the whole width, for a user without pins.
    pub six: f32,
    pub six_gap: f32,
    pub six_columns: usize,
    pub row: f32,
    pub covers: usize,
    pub cover: f32,
    pub cover_gap: f32,
    pub section_gap: f32,
    pub section_head: f32,
}

impl Layout {
    pub fn new(theme: &Theme) -> Self {
        let (sizes, page) = (theme.sizes, theme.page);
        let inner = page - 2. * sizes.page_margin;
        let two = columns::home_top(page) == 2;
        let half = if two { (inner - sizes.home_columns_gap) / 2. } else { inner };
        let covers = columns::home_section(page);
        let six_columns = columns::first_day(page);
        // A narrow page brings the large tiles as close together as the pins.
        let six_gap = if six_columns == 6 { sizes.six_gap } else { sizes.pin_gap };
        let share = |width: f32, count: usize, gap: f32| (width - (count - 1) as f32 * gap) / count as f32;
        Self {
            margin: sizes.page_margin,
            inner,
            two,
            half,
            pin: share(half, 3, sizes.pin_gap),
            pin_gap: sizes.pin_gap,
            columns_gap: sizes.home_columns_gap,
            six: share(inner, six_columns, six_gap),
            six_gap,
            six_columns,
            row: sizes.row_recent,
            covers,
            cover: share(inner, covers, sizes.grid_column_gap),
            cover_gap: sizes.grid_column_gap,
            section_gap: sizes.section_gap,
            section_head: sizes.section_header + sizes.section_header_gap,
        }
    }

    /// The place of a pin within the pins.
    pub fn pin_at(&self, index: usize) -> (f32, f32) {
        let step = self.pin + self.pin_gap;
        ((index % 3) as f32 * step, (index / 3) as f32 * step)
    }

    /// The pin whose place is nearest to the middle of one at `x`, `y`.
    pub fn pin_near(&self, x: f32, y: f32, count: usize) -> usize {
        let step = self.pin + self.pin_gap;
        let cell = |at: f32, most: usize| ((at / step).round().max(0.) as usize).min(most);
        (cell(y, 2) * 3 + cell(x, 2)).min(count.saturating_sub(1))
    }

    /// `places` counts the empty one too.
    pub fn pins_height(&self, places: usize) -> f32 {
        let rows = places.div_ceil(3) as f32;
        rows * self.pin + (rows - 1.) * self.pin_gap
    }

    pub fn six_height(&self, places: usize) -> f32 {
        let rows = places.div_ceil(self.six_columns) as f32;
        rows * self.six + (rows - 1.) * self.six_gap
    }

    /// The height of everything above the sections, with the pins or the large tiles in `tiles` px and `recent` rows.
    pub fn top_height(&self, tiles: f32, recent: usize) -> f32 {
        let list = recent as f32 * self.row;
        match (self.two, recent) {
            (_, 0) => TOP_HEADER + tiles,
            (true, _) => TOP_HEADER + tiles.max(list),
            (false, _) => TOP_HEADER + tiles + self.columns_gap + TOP_HEADER + list,
        }
    }

    /// Where the recent list is.
    pub fn recent(&self, tiles: f32) -> (f32, f32, f32) {
        let left = self.margin - ROW_INSET;
        let width = self.half + 2. * ROW_INSET;
        if self.two { (left + self.half + self.columns_gap, HEAD, width) } else { (left, HEAD + TOP_HEADER + tiles + self.columns_gap, width) }
    }
}

/// What a section shows, which decides about its height.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Kind {
    Albums,
    Artists,
    Playlists,
}

impl Layout {
    pub fn grid_height(&self, kind: Kind) -> f32 {
        self.cover
            + TILE_TEXT
            + match kind {
                Kind::Albums => 0.,
                Kind::Artists => -DETAIL,
                Kind::Playlists => PLAYLIST_TOP,
            }
    }

    /// The height of a section without the gap above it.
    pub fn section_height(&self, kind: Kind) -> f32 {
        self.section_head + self.grid_height(kind)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::shared::tokens::{DARK, WIDE_SIZES, WIDE_TYPES};
    use crate::theme::{Accent, Layout as Width};

    fn layout(page: f32) -> Layout {
        let white = DARK.text;
        let accent = Accent { fill: white, line: white, text: white, on_fill: white };
        Layout::new(&Theme { light: false, strong: false, layout: Width::Wide, page, colours: &DARK, sizes: &WIDE_SIZES, types: &WIDE_TYPES, accent })
    }

    #[test]
    fn it_is_the_layout_of_the_design() {
        // Measured in the design: a page of 1200 px, and one of 844 px next to the open panel.
        let wide = layout(1200.);
        assert_eq!((wide.pin, wide.half, wide.six, wide.cover), (174., 550., 171., 171.));
        assert_eq!(HEAD + wide.top_height(wide.pins_height(6), 6) + wide.section_gap, 536.);
        assert_eq!(wide.recent(wide.pins_height(6)), (608., 94., 570.));
        assert_eq!(wide.section_height(Kind::Albums), 267.);
        assert_eq!(wide.section_height(Kind::Artists), 249.);
        let narrow = layout(844.);
        assert!((narrow.pin - 250.66).abs() < 0.02 && !narrow.two);
        let (left, top, width) = narrow.recent(narrow.pins_height(6));
        assert_eq!((left, width), (22., 800.));
        assert!((top - 685.34).abs() < 0.02);
    }

    #[test]
    fn a_pin_belongs_where_it_is_nearest() {
        let wide = layout(1200.);
        for index in 0..9 {
            let (x, y) = wide.pin_at(index);
            assert_eq!(wide.pin_near(x + 80., y - 80., 9), index);
        }
        assert_eq!(wide.pin_near(900., 900., 5), 4, "not behind the last one");
        assert_eq!(wide.pin_near(-900., -900., 5), 0);
    }
}
