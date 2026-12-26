//! The look of the app now: colours, sizes and type of the shared design, and the accent colours of the cover.
use crate::shared::tokens::{self, Shadow, Sizes, TypeStyle, Types};
use gpui::{App, BoxShadow, FontFeatures, FontWeight, Global, Pixels, Rgba, Styled, WindowAppearance, px, rgb};
use sotto::Look;
use std::cell::RefCell;
use std::rc::Rc;
use std::sync::LazyLock;

/// The colours that come from a cover.
#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Accent {
    /// The ground of the main button and of the liked tracks.
    pub fill: Rgba,
    /// Progress, hearts and other marks.
    pub line: Rgba,
    /// Text, such as the title of the track that plays.
    pub text: Rgba,
    /// What is written on `fill`.
    pub on_fill: Rgba,
}

impl From<&Look> for Accent {
    fn from(look: &Look) -> Self {
        Self { fill: rgb(look.fill()), line: rgb(look.line()), text: rgb(look.text()), on_fill: rgb(look.on_fill()) }
    }
}

/// What the user chose in the settings.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub enum Choice {
    Light,
    Dark,
    /// The same as the system.
    #[default]
    System,
}

/// The width of the window decides about the layout.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Layout {
    /// Up to 1040 px: the sidebar shows only icons.
    Narrow,
    Wide,
}

/// Everything a view needs to draw itself.
#[derive(Clone, PartialEq)]
pub struct Theme {
    pub light: bool,
    /// The system asks for more contrast.
    pub strong: bool,
    pub layout: Layout,
    /// The width of the page: that of the window without the sidebar and an open panel.
    pub page: f32,
    pub colours: &'static tokens::Theme,
    pub sizes: &'static Sizes,
    pub types: &'static Types,
    pub accent: Accent,
}

/// The theme that all windows show. Views that keep something made from it observe this.
pub struct Active {
    theme: Rc<Theme>,
    choice: Choice,
    /// The theme of a part of the window, while that part is drawn. See [`tinted`](crate::ui::tinted).
    own: RefCell<Option<Rc<Theme>>>,
}
impl Global for Active {}

impl Theme {
    pub fn get(cx: &App) -> Rc<Theme> {
        let active = cx.global::<Active>();
        active.own.borrow().clone().unwrap_or_else(|| active.theme.clone())
    }

    /// Draws a part of the window that has another accent than the rest.
    pub fn with_accent<R>(accent: Accent, cx: &mut App, draw: impl FnOnce(&mut App) -> R) -> R {
        let theme = Rc::new(Theme { accent, ..(*Theme::get(cx)).clone() });
        let before = cx.global::<Active>().own.replace(Some(theme));
        let drawn = draw(cx);
        cx.global::<Active>().own.replace(before);
        drawn
    }

    pub fn init(choice: Choice, cx: &mut App) {
        let light = choice.is_light(cx.window_appearance());
        let theme = Rc::new(Theme {
            light,
            strong: false,
            layout: Layout::Wide,
            page: 0.,
            colours: colours(light, false),
            sizes: &tokens::WIDE_SIZES,
            types: &tokens::WIDE_TYPES,
            accent: neutral(light),
        });
        cx.set_global(Active { theme, choice, own: RefCell::default() });
    }

    pub fn choice(cx: &App) -> Choice {
        cx.global::<Active>().choice
    }

    /// Shows the theme that the user chose.
    pub fn choose(choice: Choice, cx: &mut App) {
        cx.global_mut::<Active>().choice = choice;
        Theme::follow(cx.window_appearance(), cx);
        cx.refresh_windows();
    }

    /// Follows the system when the user wants that. True when the theme is now a different one.
    pub fn follow(appearance: WindowAppearance, cx: &mut App) -> bool {
        let light = cx.global::<Active>().choice.is_light(appearance);
        change(cx, |theme| {
            if theme.light != light {
                (theme.light, theme.colours, theme.accent) = (light, colours(light, theme.strong), neutral(light));
            }
        })
    }

    /// Makes quiet text, lines and grounds stronger, or takes that back.
    pub fn strengthen(strong: bool, cx: &mut App) {
        change(cx, |theme| (theme.strong, theme.colours) = (strong, colours(theme.light, strong)));
    }

    /// Chooses the layout for a window of this width, of which the panel takes a part. True when anything is different now.
    pub fn fit(width: Pixels, panel: Pixels, cx: &mut App) -> bool {
        let layout = if width > px(tokens::NARROW_MAX) { Layout::Wide } else { Layout::Narrow };
        change(cx, |theme| {
            theme.layout = layout;
            (theme.sizes, theme.types) = match layout {
                Layout::Wide => (&tokens::WIDE_SIZES, &tokens::WIDE_TYPES),
                Layout::Narrow => (&tokens::NARROW_SIZES, &tokens::NARROW_TYPES),
            };
            theme.page = f32::from(width - panel) - theme.sizes.sidebar;
        })
    }

    /// Takes over the colours of a cover.
    pub fn tint(accent: Accent, cx: &mut App) -> bool {
        change(cx, |theme| theme.accent = accent)
    }
}

fn change(cx: &mut App, how: impl FnOnce(&mut Theme)) -> bool {
    let mut theme = (*Theme::get(cx)).clone();
    how(&mut theme);
    if theme == *Theme::get(cx) {
        return false;
    }
    cx.global_mut::<Active>().theme = Rc::new(theme);
    cx.refresh_windows();
    true
}

impl PartialEq for tokens::Theme {
    /// There are only a few, and all are static.
    fn eq(&self, other: &Self) -> bool {
        std::ptr::eq(self, other)
    }
}
impl PartialEq for Sizes {
    fn eq(&self, other: &Self) -> bool {
        std::ptr::eq(self, other)
    }
}
impl PartialEq for Types {
    fn eq(&self, other: &Self) -> bool {
        std::ptr::eq(self, other)
    }
}

impl Choice {
    /// The note of the library that keeps the choice.
    pub const NOTE: &str = "theme";

    pub fn word(self) -> &'static str {
        match self {
            Choice::Light => "light",
            Choice::Dark => "dark",
            Choice::System => "system",
        }
    }

    pub fn read(word: &str) -> Option<Self> {
        [Choice::Light, Choice::Dark, Choice::System].into_iter().find(|choice| choice.word() == word)
    }

    fn is_light(self, system: WindowAppearance) -> bool {
        match self {
            Choice::Light => true,
            Choice::Dark => false,
            Choice::System => matches!(system, WindowAppearance::Light | WindowAppearance::VibrantLight),
        }
    }
}

fn colours(light: bool, strong: bool) -> &'static tokens::Theme {
    match (light, strong) {
        (true, false) => &tokens::LIGHT,
        (false, false) => &tokens::DARK,
        (true, true) => &STRONG_LIGHT,
        (false, true) => &STRONG_DARK,
    }
}

static STRONG_LIGHT: LazyLock<tokens::Theme> = LazyLock::new(|| stronger(&tokens::LIGHT));
static STRONG_DARK: LazyLock<tokens::Theme> = LazyLock::new(|| stronger(&tokens::DARK));

/// A theme for people who need more contrast. Each quiet colour becomes the next stronger one of the design, nothing shines through, and
/// what had only a shadow or a hair around it gets a line.
fn stronger(theme: &tokens::Theme) -> tokens::Theme {
    tokens::Theme {
        text2: theme.text,
        text3: theme.text2,
        line: theme.text3,
        edge: theme.text3,
        cover_edge: theme.text3,
        tile_edge: theme.text3,
        fill: theme.fill2,
        fill2: theme.track,
        track: theme.text3,
        card: theme.sheet,
        glass: theme.sheet,
        round: theme.raise,
        badge: theme.raise,
        nav_on: theme.raise,
        row_on: theme.raise,
        tile_text2: theme.tile_text,
        tile_button: theme.tile_button_hover,
        shadow_field: theme.shadow_field_focus,
        shadow_dashed: theme.shadow_field_focus,
        shadow_card: theme.shadow_field_focus,
        shadow_nav_on: theme.shadow_field_focus,
        shadow_segment: theme.shadow_field_focus,
        shadow_round: theme.shadow_field_focus,
        shadow_badge: theme.shadow_field_focus,
        ..*theme
    }
}

/// The accent before the first cover is known.
fn neutral(light: bool) -> Accent {
    let theme = colours(light, false);
    Accent { fill: theme.neutral_fill, line: theme.neutral_fill, text: theme.neutral_fill, on_fill: theme.neutral_on_fill }
}

/// A mix of two colours: `from` at 0, `to` at 1.
pub fn mix(from: Rgba, to: Rgba, at: f32) -> Rgba {
    let mix = |a: f32, b: f32| a + (b - a) * at;
    let a = mix(from.a, to.a);
    if a == 0. {
        return Rgba { a, ..to };
    }
    // Weighted by opacity, so that a transparent colour does not bleed in.
    let part = |x: f32, y: f32| mix(x * from.a, y * to.a) / a;
    Rgba { r: part(from.r, to.r), g: part(from.g, to.g), b: part(from.b, to.b), a }
}

/// `brightness()` of CSS.
pub fn brighter(colour: Rgba, by: f32) -> Rgba {
    Rgba { r: (colour.r * by).min(1.), g: (colour.g * by).min(1.), b: (colour.b * by).min(1.), a: colour.a }
}

/// The same colour with less opacity.
pub fn fade(colour: Rgba, by: f32) -> Rgba {
    Rgba { a: colour.a * by, ..colour }
}

/// Shadows as GPUI draws them. It takes the standard deviation, which is half the blur of the design.
pub fn shadows(list: &[Shadow]) -> Vec<BoxShadow> {
    let shadow = |s: &Shadow| {
        let shadow = BoxShadow::new(px(s.x), px(s.y), s.colour.into()).blur_radius(px(s.blur / 2.)).spread_radius(px(s.spread));
        if s.inset { shadow.inset() } else { shadow }
    };
    list.iter().map(shadow).collect()
}

/// Digits of one width, so that a running time does not shake.
static EQUAL_DIGITS: LazyLock<FontFeatures> = LazyLock::new(|| FontFeatures::new("tnum".parse().map(|tag| (tag, 1))));

/// Text in a style of the design.
pub trait Typed: Styled + Sized {
    fn typed(self, style: TypeStyle) -> Self {
        let text = self.font_family(style.family).text_size(px(style.size)).line_height(px(style.line_height)).font_weight(FontWeight(style.weight));
        if style.tabular { text.font_features(EQUAL_DIGITS.clone()) } else { text }
    }
}
impl<S: Styled> Typed for S {}
