//! Going through a grid or a list with the keyboard. All of it is one stop of the Tab key, and the arrow keys move inside.
use gpui::{App, FocusHandle, Keystroke};

/// The key contexts of a focused grid and a focused list. The bindings of the app leave out the keys that these need themselves.
pub const GRID: &str = "Grid";
pub const LIST: &str = "List";

/// The place of the keyboard in a grid or a list.
pub struct Cursor {
    pub focus: FocusHandle,
    pub at: Option<usize>,
}

impl Cursor {
    pub fn new(at: Option<usize>, cx: &App) -> Self {
        Self { focus: cx.focus_handle().tab_index(0).tab_stop(true), at }
    }
}

/// Where a key leads from `at`. `columns` is 1 for a list, `rows` how many of them fit on the screen. `None` for a key that does not move.
pub fn step(key: &Keystroke, at: usize, columns: usize, rows: usize, count: usize) -> Option<usize> {
    if count == 0 || key.modifiers.modified() {
        return None;
    }
    let last = count - 1;
    let up = |rows: usize| if at >= rows * columns { at - rows * columns } else { at % columns };
    let down = |rows: usize| {
        let there = at + rows * columns;
        // Below a full row there may be a shorter one.
        if there <= last {
            there
        } else if at / columns < last / columns {
            (last / columns * columns + at % columns).min(last)
        } else {
            at
        }
    };
    let to = match key.key.as_str() {
        "left" if columns > 1 => at.saturating_sub(1),
        "right" if columns > 1 => (at + 1).min(last),
        "up" => up(1),
        "down" => down(1),
        "pageup" => up(rows.max(1)),
        "pagedown" => down(rows.max(1)),
        "home" => 0,
        "end" => last,
        _ => return None,
    };
    Some(to.min(last))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn go(key: &'static str, at: usize) -> Option<usize> {
        step(&Keystroke::parse(key).unwrap(), at, 6, 3, 32)
    }

    #[test]
    fn arrows_move_by_columns_and_stay_inside() {
        assert_eq!([go("right", 0), go("left", 0), go("down", 1), go("up", 7), go("up", 1)], [Some(1), Some(0), Some(7), Some(1), Some(1)]);
        assert_eq!([go("right", 31), go("down", 28), go("down", 31)], [Some(31), Some(31), Some(31)], "the last row has two");
    }

    #[test]
    fn long_steps_keep_the_column_and_end_at_the_edges() {
        assert_eq!([go("pagedown", 1), go("pagedown", 19), go("pageup", 20), go("pageup", 8)], [Some(19), Some(31), Some(2), Some(2)]);
        assert_eq!([go("home", 20), go("end", 3), go("a", 3), go("ctrl-right", 3)], [Some(0), Some(31), None, None]);
    }

    #[test]
    fn a_list_leaves_left_and_right_to_the_player() {
        assert_eq!(step(&Keystroke::parse("left").unwrap(), 4, 1, 9, 20), None);
    }
}
