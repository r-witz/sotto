//! A field for one line of text, with selection, clipboard and input methods. GPUI brings only the parts for it.
use super::{Icon, IconButton, icon};
use crate::shared::icons;
use crate::shared::tokens::TypeStyle;
use crate::theme::{Theme, Typed, shadows};
use gpui::{
    App, Bounds, ClipboardItem, ClipboardKind, Context, CursorStyle, ElementInputHandler, EntityInputHandler, EventEmitter, FocusHandle,
    KeyDownEvent, MouseButton, Pixels, Point, Render, Role, ShapedLine, SharedString, TextRun, UTF16Selection, UnderlineStyle, Window, canvas, div,
    fill, point, prelude::*, px, size,
};
use std::ops::Range;
use unicode_segmentation::UnicodeSegmentation;

/// The name of a focused field for the key bindings: letters belong to the field then.
pub const FIELD: &str = "Field";

/// The button that empties the field, and the icon of a large field.
const CLEAR: f32 = 26.;
const LARGE_ICON: f32 = 19.;
/// How much of the accent lies behind the letters that are selected. They stay as easy to read as the others.
const SELECTED: f32 = 0.3;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum FieldEvent {
    Changed,
    /// The Enter key.
    Done,
}

pub struct Field {
    pub focus: FocusHandle,
    label: SharedString,
    icon: Option<Icon>,
    /// A key that leads here.
    key: Option<&'static str>,
    /// What a screen reader says for the button that empties the field. There is none without it.
    clear: Option<SharedString>,
    /// Higher, for a field that stands on a page of its own.
    large: bool,
    /// Shown in place of the label while the field is empty.
    example: Option<SharedString>,
    /// Without a ground, as a part of something that has one.
    bare: bool,
    /// Shows its text, but cannot be changed.
    off: bool,
    /// Fills the place it is in, with text of this style.
    inline: Option<TypeStyle>,
    /// Dots instead of the text.
    secret: bool,
    text: String,
    /// Always at the borders of characters.
    selected: Range<usize>,
    /// The caret is at the start of the selection.
    reversed: bool,
    /// What an input method has not finished yet.
    marked: Option<Range<usize>>,
    selecting: bool,
    line: Option<ShapedLine>,
    place: Bounds<Pixels>,
    /// How far a long text is moved to the left.
    shift: Pixels,
}

impl EventEmitter<FieldEvent> for Field {}

impl Field {
    pub fn new(label: impl Into<SharedString>, cx: &mut Context<Self>) -> Self {
        Self {
            focus: cx.focus_handle().tab_index(0).tab_stop(true),
            label: label.into(),
            icon: None,
            key: None,
            clear: None,
            large: false,
            example: None,
            bare: false,
            off: false,
            inline: None,
            secret: false,
            text: String::new(),
            selected: 0..0,
            reversed: false,
            marked: None,
            selecting: false,
            line: None,
            place: Bounds::default(),
            shift: px(0.),
        }
    }
    pub fn icon(mut self, icon: Icon) -> Self {
        self.icon = Some(icon);
        self
    }
    pub fn key(mut self, key: &'static str) -> Self {
        self.key = Some(key);
        self
    }
    /// Shows a cross at the end that empties the field. `label` is its name.
    pub fn clear(mut self, label: impl Into<SharedString>) -> Self {
        self.clear = Some(label.into());
        self
    }
    /// Makes it larger, with `example` in place of the label. It belongs to the frame that is being drawn.
    pub fn enlarge(&mut self, example: Option<SharedString>) {
        (self.large, self.example) = (example.is_some(), example);
    }
    /// Without a ground of its own, as high as the place it is in, with text of this style.
    pub fn inline(mut self, style: TypeStyle) -> Self {
        self.inline = Some(style);
        self
    }
    pub fn secret(mut self) -> Self {
        self.secret = true;
        self
    }

    /// For a row that has the label next to it: no ground, and `example` while it is empty.
    pub fn bare(mut self, example: impl Into<SharedString>) -> Self {
        (self.bare, self.example) = (true, Some(example.into()));
        self
    }

    /// Hides or shows the text of a secret.
    pub fn hide(&mut self, secret: bool, cx: &mut Context<Self>) {
        self.secret = secret;
        cx.notify();
    }

    pub fn is_secret(&self) -> bool {
        self.secret
    }

    /// Keeps the user from changing the text.
    pub fn turn_off(&mut self, off: bool, cx: &mut Context<Self>) {
        self.off = off;
        cx.notify();
    }

    pub fn text(&self) -> &str {
        &self.text
    }

    pub fn set_text(&mut self, text: &str, window: &Window, cx: &mut Context<Self>) {
        self.text = text.replace(['\n', '\r'], " ");
        self.marked = None;
        self.select(self.text.len()..self.text.len(), false, window, cx);
        self.changed(window, cx);
    }

    pub fn select_all(&mut self, window: &Window, cx: &mut Context<Self>) {
        self.select(0..self.text.len(), false, window, cx);
    }

    fn changed(&mut self, window: &Window, cx: &mut Context<Self>) {
        window.notify_text_input_changed(&self.focus);
        cx.emit(FieldEvent::Changed);
        cx.notify();
    }

    fn select(&mut self, range: Range<usize>, reversed: bool, window: &Window, cx: &mut Context<Self>) {
        (self.selected, self.reversed) = (range, reversed);
        window.notify_text_selection_changed(&self.focus);
        cx.notify();
    }

    fn caret(&self) -> usize {
        if self.reversed { self.selected.start } else { self.selected.end }
    }

    /// Moves the caret. With `extend`, the other end of the selection stays.
    fn go(&mut self, to: usize, extend: bool, window: &Window, cx: &mut Context<Self>) {
        let fixed = if !extend {
            to
        } else if self.reversed {
            self.selected.end
        } else {
            self.selected.start
        };
        self.select(fixed.min(to)..fixed.max(to), to < fixed, window, cx);
    }

    fn before(&self, at: usize, word: bool) -> usize {
        let text = &self.text[..at];
        let found = if word { text.unicode_word_indices().next_back() } else { text.grapheme_indices(true).next_back() };
        found.map_or(0, |(start, _)| start)
    }

    fn after(&self, at: usize, word: bool) -> usize {
        let text = &self.text[at..];
        let found = if word { text.unicode_word_indices().next() } else { text.grapheme_indices(true).next() };
        found.map_or(self.text.len(), |(start, part)| at + start + part.len())
    }

    fn replace(&mut self, range: Range<usize>, with: &str, window: &Window, cx: &mut Context<Self>) {
        let with = with.replace(['\n', '\r'], " ");
        self.text.replace_range(range.clone(), &with);
        let end = range.start + with.len();
        self.select(end..end, false, window, cx);
    }

    fn copy(&self, cx: &mut App) {
        if !self.selected.is_empty() && !self.secret {
            cx.write_clipboard(ClipboardKind::Standard, ClipboardItem::new_string(self.text[self.selected.clone()].to_owned()));
        }
    }

    fn key_down(&mut self, event: &KeyDownEvent, window: &mut Window, cx: &mut Context<Self>) {
        let keys = &event.keystroke.modifiers;
        let mac = cfg!(target_os = "macos");
        let command = keys.secondary(cx);
        if self.off {
            return;
        }
        let (extend, word, line) = (keys.shift, if mac { keys.alt } else { keys.control }, mac && command);
        let caret = self.caret();
        match event.keystroke.key.as_str() {
            "left" if !extend && !word && !line && !self.selected.is_empty() => self.go(self.selected.start, false, window, cx),
            "right" if !extend && !word && !line && !self.selected.is_empty() => self.go(self.selected.end, false, window, cx),
            "left" => self.go(if line { 0 } else { self.before(caret, word) }, extend, window, cx),
            "right" => self.go(if line { self.text.len() } else { self.after(caret, word) }, extend, window, cx),
            "home" | "up" => self.go(0, extend, window, cx),
            "end" | "down" => self.go(self.text.len(), extend, window, cx),
            key @ ("backspace" | "delete") => {
                let range = match key {
                    _ if !self.selected.is_empty() => self.selected.clone(),
                    "backspace" => self.before(caret, word)..caret,
                    _ => caret..self.after(caret, word),
                };
                if !range.is_empty() {
                    self.replace(range, "", window, cx);
                    self.changed(window, cx);
                }
            }
            "a" if command => self.select_all(window, cx),
            "c" if command => self.copy(cx),
            "x" if command && !self.secret => {
                self.copy(cx);
                self.replace(self.selected.clone(), "", window, cx);
                self.changed(window, cx);
            }
            "v" if command => {
                if let Some(text) = cx.read_clipboard(ClipboardKind::Standard).and_then(|item| item.text()) {
                    self.replace(self.selected.clone(), &text, window, cx);
                    self.changed(window, cx);
                }
            }
            "enter" => cx.emit(FieldEvent::Done),
            _ => return,
        }
        cx.stop_propagation();
    }

    /// The text on screen: one dot for each character of a secret.
    fn shown(&self) -> SharedString {
        if self.secret { "•".repeat(self.text.chars().count()).into() } else { self.text.clone().into() }
    }

    /// From a place in the text to one on screen, and back.
    fn shown_at(&self, at: usize) -> usize {
        if self.secret { self.text[..at].chars().count() * '•'.len_utf8() } else { at }
    }
    fn typed_at(&self, at: usize) -> usize {
        if self.secret { self.text.char_indices().nth(at / '•'.len_utf8()).map_or(self.text.len(), |(at, _)| at) } else { at }
    }

    fn at(&self, position: Point<Pixels>) -> usize {
        self.line.as_ref().map_or(0, |line| self.typed_at(line.closest_index_for_x(position.x - self.place.left() + self.shift)))
    }

    /// Input methods count in UTF-16.
    fn utf16_of(&self, range: &Range<usize>) -> Range<usize> {
        let count = |at: usize| self.text[..at].encode_utf16().count();
        count(range.start)..count(range.end)
    }
    fn bytes_of(&self, range: &Range<usize>) -> Range<usize> {
        let find = |goal: usize| {
            let mut count = 0;
            let found = self.text.char_indices().find(|(_, c)| {
                count += c.len_utf16();
                count > goal
            });
            found.map_or(self.text.len(), |(at, _)| at)
        };
        let start = find(range.start);
        start..find(range.end).max(start)
    }

    /// Shapes the text and moves it, so that the caret is visible.
    fn shape(&mut self, place: Bounds<Pixels>, window: &mut Window, cx: &App) -> ShapedLine {
        let theme = Theme::get(cx);
        let empty = self.text.is_empty();
        let text = if empty { self.example.clone().unwrap_or(self.label.clone()) } else { self.shown() };
        let style = window.text_style();
        let run = |len: usize, underline: bool| TextRun {
            len,
            font: style.font(),
            color: match (empty, self.bare, self.off) {
                (true, true, _) => theme.colours.text3.into(),
                (true, false, _) | (false, _, true) => theme.colours.text2.into(),
                (false, _, false) => theme.colours.text.into(),
            },
            background_color: None,
            underline: underline.then(|| UnderlineStyle { thickness: px(1.), color: None, wavy: false }),
            strikethrough: None,
        };
        let runs = match &self.marked {
            Some(marked) if !empty => {
                let (start, end) = (self.shown_at(marked.start), self.shown_at(marked.end));
                vec![run(start, false), run(end - start, true), run(text.len() - end, false)]
            }
            _ => vec![run(text.len(), false)],
        };
        let runs: Vec<_> = runs.into_iter().filter(|run| run.len > 0).collect();
        let line = window.text_system().shape_line(text, style.font_size.to_pixels(window.rem_size()), &runs, None);
        let caret = if empty { px(0.) } else { line.x_for_index(self.shown_at(self.caret())) };
        let room = place.size.width - px(2.);
        self.shift = if empty { px(0.) } else { self.shift.clamp((caret - room).max(px(0.)), caret).min((line.width() - room).max(px(0.))) };
        self.place = place;
        self.line = (!empty).then(|| line.clone());
        line
    }
}

impl EntityInputHandler for Field {
    fn text_for_range(&mut self, range: Range<usize>, actual: &mut Option<Range<usize>>, _: &mut Window, _: &mut Context<Self>) -> Option<String> {
        let range = self.bytes_of(&range);
        actual.replace(self.utf16_of(&range));
        Some(self.text[range].to_owned())
    }

    fn selected_text_range(&mut self, _: bool, _: &mut Window, _: &mut Context<Self>) -> Option<UTF16Selection> {
        Some(UTF16Selection { range: self.utf16_of(&self.selected), reversed: self.reversed })
    }

    fn set_selected_text_range(&mut self, range: Range<usize>, window: &mut Window, cx: &mut Context<Self>) {
        self.select(self.bytes_of(&range), false, window, cx);
    }

    fn text_length_utf16(&mut self, _: &mut Window, _: &mut Context<Self>) -> Option<usize> {
        Some(self.text.encode_utf16().count())
    }

    fn marked_text_range(&self, _: &mut Window, _: &mut Context<Self>) -> Option<Range<usize>> {
        self.marked.as_ref().map(|marked| self.utf16_of(marked))
    }

    fn unmark_text(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        if self.marked.take().is_some() {
            self.changed(window, cx);
        }
    }

    fn replace_text_in_range(&mut self, range: Option<Range<usize>>, text: &str, window: &mut Window, cx: &mut Context<Self>) {
        let range = range.map(|range| self.bytes_of(&range)).or(self.marked.take()).unwrap_or(self.selected.clone());
        self.marked = None;
        self.replace(range, text, window, cx);
        self.changed(window, cx);
    }

    fn replace_and_mark_text_in_range(
        &mut self,
        range: Option<Range<usize>>,
        text: &str,
        selected: Option<Range<usize>>,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let range = range.map(|range| self.bytes_of(&range)).or(self.marked.take()).unwrap_or(self.selected.clone());
        let start = range.start;
        self.replace(range, text, window, cx);
        let end = self.selected.end;
        self.marked = (end > start).then_some(start..end);
        if let Some(selected) = selected {
            // Counted from the beginning of the new text.
            let base = self.utf16_of(&(start..start)).start;
            let selected = self.bytes_of(&(base + selected.start..base + selected.end));
            self.select(selected.start.min(end)..selected.end.min(end), false, window, cx);
        }
        self.changed(window, cx);
    }

    fn bounds_for_range(&mut self, range: Range<usize>, place: Bounds<Pixels>, _: &mut Window, _: &mut Context<Self>) -> Option<Bounds<Pixels>> {
        let line = self.line.as_ref()?;
        let range = self.bytes_of(&range);
        let x = |at: usize| place.left() - self.shift + line.x_for_index(self.shown_at(at));
        Some(Bounds::from_corners(point(x(range.start), place.top()), point(x(range.end), place.bottom())))
    }

    fn character_index_for_point(&mut self, position: Point<Pixels>, _: &mut Window, _: &mut Context<Self>) -> Option<usize> {
        let at = self.at(position);
        Some(self.utf16_of(&(at..at)).start)
    }
}

impl Render for Field {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let sizes = theme.sizes;
        let focused = self.focus.is_focused(window);
        let (this, painted) = (cx.entity(), cx.entity());
        let line = canvas(
            move |place, window, cx| this.update(cx, |field, cx| field.shape(place, window, cx)),
            move |place, line, window, cx| {
                let theme = Theme::get(cx);
                let field = painted.read(cx);
                let (focus, shift, off) = (field.focus.clone(), field.shift, field.off);
                let x = |at: usize| place.left() - shift + if field.text.is_empty() { px(0.) } else { line.x_for_index(field.shown_at(at)) };
                let (start, end, caret) = (x(field.selected.start), x(field.selected.end), x(field.caret()));
                if !off {
                    window.handle_input(&focus, ElementInputHandler::new(place, painted.clone()), cx);
                }
                let focused = focus.is_focused(window) && window.is_window_active() && !off;
                // The letters of a large title reach below their line.
                let below = place.size.height * 0.2;
                let mask = Bounds::new(place.origin, size(place.size.width, place.size.height + below));
                window.with_content_mask(Some(gpui::ContentMask { bounds: mask }), |window| {
                    if focused && start != end {
                        let marked = Bounds::from_corners(point(start, place.top()), point(end, place.bottom()));
                        window.paint_quad(fill(marked, gpui::Rgba { a: SELECTED, ..theme.accent.line }));
                    }
                    // A line that cannot be painted is one of a font that is gone. The rest of the field still works.
                    let _ = line.paint(point(place.left() - shift, place.top()), window.line_height(), gpui::TextAlign::Left, None, window, cx);
                    if focused && start == end {
                        let caret = Bounds::new(point(caret, place.top() + px(1.)), size(px(1.5), place.size.height - px(2.)));
                        window.paint_quad(fill(caret, theme.colours.text));
                    }
                });
            },
        )
        .w_full()
        .h(px(self.inline.unwrap_or(theme.types.field).line_height));
        let clear = self.clear.clone().filter(|_| !self.text.is_empty()).map(|label| {
            let this = cx.entity();
            IconButton::new("clear", icons::CLOSE, label).size(CLEAR, 16.).action(move |_, window, cx| {
                this.update(cx, |field, cx| {
                    field.set_text("", window, cx);
                    window.focus(&field.focus, cx);
                });
            })
        });
        div()
            .id("field")
            .key_context(FIELD)
            .role(if self.secret { Role::PasswordInput } else { Role::TextInput })
            .aria_label(self.label.clone())
            .aria_disabled(self.off)
            .when(!self.secret, |field| field.aria_value(self.text.clone()))
            .track_focus(&self.focus)
            .cursor(CursorStyle::IBeam)
            .on_key_down(cx.listener(Self::key_down))
            .on_mouse_down(
                MouseButton::Left,
                cx.listener(|field, event: &gpui::MouseDownEvent, window, cx| {
                    window.focus(&field.focus, cx);
                    window.prevent_default();
                    let at = field.at(event.position);
                    match event.click_count {
                        1 => {
                            field.selecting = true;
                            field.go(at, event.modifiers.shift, window, cx);
                        }
                        2 => {
                            let start = field.before(field.after(at, true), true);
                            field.select(start..field.after(start, true), false, window, cx);
                        }
                        _ => field.select_all(window, cx),
                    }
                }),
            )
            .on_mouse_move(cx.listener(|field, event: &gpui::MouseMoveEvent, window, cx| {
                if field.selecting && event.dragging() {
                    field.go(field.at(event.position), true, window, cx);
                }
            }))
            .on_mouse_up(MouseButton::Left, cx.listener(|field, _, _, _| field.selecting = false))
            .on_mouse_up_out(MouseButton::Left, cx.listener(|field, _, _, _| field.selecting = false))
            .w_full()
            .flex()
            .items_center()
            .map(|field| match self.bare {
                _ if self.inline.is_some() => field.h_full().typed(self.inline.unwrap_or(theme.types.field)),
                true => field.h(px(sizes.field_row - 2.)).typed(theme.types.field_row_text),
                false => field
                    .h(px(if self.large { sizes.home_field } else { sizes.field }))
                    .px(px(if self.large { 15. } else { 10. }))
                    .gap(px(11.))
                    .rounded(px(if self.large { sizes.home_field_radius } else { sizes.field_radius }))
                    .bg(theme.colours.card)
                    .shadow(shadows(if focused { theme.colours.shadow_field_focus } else { theme.colours.shadow_field }))
                    .typed(if self.large { theme.types.home_field } else { theme.types.field }),
            })
            .children(self.icon.map(|glyph| icon(glyph, px(if self.large { LARGE_ICON } else { sizes.field_icon }), theme.colours.text2)))
            .child(div().flex_1().min_w_0().child(line))
            .children(clear)
            .children(self.key.map(|key| div().typed(theme.types.key).text_color(theme.colours.text3).child(key)))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use gpui::TestAppContext;

    fn field(text: &str, cx: &mut Context<Field>) -> Field {
        let mut field = Field::new("Search", cx);
        field.text = text.into();
        field.selected = text.len()..text.len();
        field
    }

    #[gpui::test]
    fn the_caret_moves_by_whole_characters_and_words(cx: &mut TestAppContext) {
        let field = cx.new(|cx| field("Low e\u{301}🙂 road", cx));
        field.read_with(cx, |field, _| {
            let end = field.text.len();
            assert_eq!(field.before(end, true), end - 4);
            assert_eq!(field.before(end - 5, false), end - 5 - '🙂'.len_utf8());
            assert_eq!(field.before(end - 5 - '🙂'.len_utf8(), false), 4);
            assert_eq!(field.after(0, true), 3);
            assert_eq!((field.before(0, false), field.after(end, false)), (0, end));
        });
    }

    #[gpui::test]
    fn places_in_utf16_and_utf8_agree(cx: &mut TestAppContext) {
        let field = cx.new(|cx| field("e🙂漢", cx));
        field.read_with(cx, |field, _| {
            assert_eq!(field.bytes_of(&(1..3)), 1..5);
            assert_eq!(field.utf16_of(&(1..5)), 1..3);
            assert_eq!(field.bytes_of(&(3..99)), 5..8);
        });
    }

    #[gpui::test]
    fn a_secret_shows_dots(cx: &mut TestAppContext) {
        let field = cx.new(|cx| field("né", cx).secret());
        field.read_with(cx, |field, _| {
            assert_eq!(field.shown(), "••");
            assert_eq!((field.shown_at(3), field.typed_at(3), field.typed_at(6)), (6, 1, 3));
        });
    }
}
