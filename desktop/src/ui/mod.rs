//! The building blocks that every page is made of. None of them knows about pages or about the library's lists.
use gpui::actions;

actions!(
    ui,
    [
        /// The menu key: opens the menu of what has the focus. Rows and tiles that have a menu listen to it.
        ShowMenu
    ]
);

mod bars;
mod button;
mod chips;
mod choice;
mod control;
mod cover;
mod cursor;
mod field;
mod finder;
pub mod follow;
mod group;
mod hold;
mod icon;
mod item_row;
mod link;
mod marked;
pub mod menu;
mod mosaic;
pub mod motion;
mod overlays;
mod picture;
mod reorder;
mod scrollbar;
mod shadow;
mod slider;
mod source_row;
mod stack;
mod text_button;
mod tile;
mod tinted;
mod track_row;
mod veiled_tile;
mod virtual_rows;

pub use bars::{bars, bars_of};
pub use button::{Ground, IconButton, MainButton};
pub use chips::Chips;
pub use choice::{Segments, Switch};
pub use control::{Action, Press, control};
pub use cover::{cover, device_pixels, paint};
pub use cursor::{Cursor, GRID, LIST, step};
pub use field::{FIELD, Field, FieldEvent};
pub use finder::{Finder, Kind as FinderKind};
pub use group::group;
pub use hold::{ARROWS, EdgeScroll, Grip, Hold, Places, held, movable};
pub use icon::{Icon, icon};
pub use item_row::{FOUND_INSET, ItemRow, ROW_INSET};
pub use link::Link;
pub use marked::marked;
pub use mosaic::{large_mosaic, mosaic};
pub use overlays::{DIALOG, Dialog, MENU, Message, Overlays};
pub use picture::Picture;
pub use reorder::{Moved, Reorder};
pub use scrollbar::{Name, Scrollbar};
pub use shadow::ShadowAround;
pub use slider::{Slide, Slider, SliderState, wheel_steps};
pub use source_row::{ChoiceRow, empty_box, icon_box};
pub use stack::stack;
pub use text_button::{Look, TextButton};
pub use tile::{Place, TILE_TEXT, Tile};
pub use tinted::tinted;
pub use track_row::{Columns, Name as RowName, RowActions, RowEdit, TrackRow};
pub use veiled_tile::VeiledTile;
pub use virtual_rows::{VirtualRows, reveal};
