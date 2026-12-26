//! "Now playing": the cover, the controls, and the queue or the lyrics beside them, over everything else.
use super::layout::{CONTROLS, Layout};
use super::lyrics::Lyrics;
use super::queue::QueueList;
use super::{Clock, Place, Position, Side, Stage, Volume, buttons, open_outputs};
use crate::menus;
use crate::music::{self, Music, Playing};
use crate::router::{Route, Router};
use crate::shared::tokens::durations;
use crate::shared::{format, icons, texts};
use crate::shell::{Backdrop, Fall};
use crate::theme::{Accent, Theme, Typed, fade};
use crate::ui::motion::{Glide, settle};
use crate::ui::{Action, Ground, IconButton, Link, ShadowAround, control, cover, icon, tinted};
use gpui::{
    AnyElement, App, Bounds, Context, Div, Entity, FocusHandle, IntoElement, Pixels, Render, Role, SharedString, StyleRefinement, Window, div, point,
    prelude::*, px,
};
use sotto::{CoverId, Event};
use std::rc::Rc;
use std::task::Poll;

/// The width of the menus that open here, to put them under the middle or the end of their button.
const OUTPUTS: f32 = 312.;
const MENU: f32 = 236.;
/// How far lists fade at their upper and lower edge.
const FADE_TOP: f32 = 26.;
const FADE_BOTTOM: f32 = 44.;

pub struct NowPlaying {
    focus: FocusHandle,
    backdrop: Entity<Backdrop>,
    position: Entity<Position>,
    times: [Entity<Clock>; 2],
    volume: Entity<Volume>,
    queue: Entity<QueueList>,
    lyrics: Entity<Lyrics>,
    /// 1 when it is open, 0 when it is below the window.
    risen: Glide,
    accent: Option<Accent>,
    /// The cover and the theme whose light is shown.
    lit: Option<(Option<CoverId>, bool)>,
}

impl NowPlaying {
    pub fn new(window: &mut Window, cx: &mut Context<Self>) -> Self {
        let position = cx.new(|cx| Position::new(Place::Page, window, cx));
        let times = [false, true].map(|left| cx.new(|cx| Clock::new(Place::Page, left, position.clone(), cx)));
        cx.subscribe_in(&Music::entity(cx), window, |this, _, event, window, cx| {
            if !Stage::page(cx) {
                return;
            }
            match event {
                Event::Picture(_) if this.lit.is_some() => {}
                Event::Covers(_) => {
                    this.lit = None;
                    this.light(true, window, cx);
                }
                Event::Track(_) | Event::Source | Event::Library | Event::Picture(_) => this.light(true, window, cx),
                Event::Player | Event::Likes(_) | Event::Outputs => {}
                _ => return,
            }
            cx.notify();
        })
        .detach();
        cx.observe_in(&Stage::entity(cx), window, |this, _, window, cx| {
            let open = Stage::page(cx);
            if open && this.risen.target() == 0. {
                this.light(false, window, cx);
            }
            this.risen.go(if open { 1. } else { 0. }, durations::NOW_PLAYING, settle, cx);
            cx.notify();
        })
        .detach();
        Self {
            focus: cx.focus_handle(),
            backdrop: cx.new(|_| Backdrop::new(Fall::Around, window)),
            position,
            times,
            volume: cx.new(|cx| Volume::new(Place::Page, cx)),
            queue: cx.new(|cx| QueueList::new(Place::Page, cx)),
            lyrics: cx.new(|cx| Lyrics::new(Place::Page, window, cx)),
            risen: Glide::new(0.),
            accent: None,
            lit: None,
        }
    }

    pub fn focus(&self) -> &FocusHandle {
        &self.focus
    }

    /// Gives the keyboard to the list beside the cover, or to the page without one.
    pub fn enter(&self, window: &mut Window, cx: &mut App) {
        match Stage::beside(cx) {
            Some(Side::Queue) => self.queue.update(cx, |queue, cx| queue.enter(window, cx)),
            Some(Side::Lyrics) => window.focus(&self.lyrics.read(cx).focus().clone(), cx),
            None => window.focus(&self.focus, cx),
        }
    }

    /// How much of it is on screen, from 0 to 1.
    pub fn risen(&self, window: &Window) -> f32 {
        self.risen.draw(window)
    }

    /// The window has another size.
    pub fn fit(&mut self, window: &Window, cx: &mut Context<Self>) {
        self.backdrop.update(cx, |backdrop, cx| backdrop.fit(window, cx));
        cx.notify();
    }

    /// Takes the light and the colours of the cover that plays.
    pub fn light(&mut self, gently: bool, window: &Window, cx: &mut Context<Self>) {
        let theme = Theme::get(cx);
        let key = (Music::playing(cx).and_then(|playing| playing.cover), theme.light);
        if self.lit == Some(key) {
            return;
        }
        // Until the answer is there, everything stays as it is. The event for the picture asks again.
        self.lit = None;
        if let Poll::Ready(Ok(look)) = Music::library(cx).look(key.0, theme.light) {
            self.lit = Some(key);
            self.accent = Some(Accent::from(&*look));
            self.backdrop.update(cx, |backdrop, cx| backdrop.show(&look, 1., gently, &theme, window, cx));
            cx.refresh_windows();
        }
    }

    fn top(&self, playing: &Playing, theme: &Theme, cx: &App) -> Div {
        let album = playing.album.and_then(|album| Music::library(cx).row(album).map(|row| SharedString::from(row.title().to_owned())));
        let track = playing.track;
        let size = theme.sizes.now_side_button;
        let button = |id: &'static str, icon, label: String| IconButton::new(id, icon, label).size(size, 20.).ground(Ground::Frosted);
        let more = button("more", icons::MORE, texts::player_more_for(&playing.title)).action(move |at, window, cx| {
            let at = Bounds::new(point(at.right() - px(MENU), at.top()), at.size);
            menus::open_track(track, false, at, window, cx);
        });
        div()
            .absolute()
            .top(px(22.))
            .left(px(26.))
            .right(px(26.))
            .flex()
            .items_start()
            .gap(px(8.))
            .child(button("close-page", icons::CHEVRON_DOWN, texts::player_close().into()).action(|_, _, cx| {
                Stage::close_page(cx);
            }))
            .child(
                div()
                    .flex_1()
                    .min_w_0()
                    // As wide as the two buttons at the right, so that the words are in the middle of the window.
                    .pl(px(size + 8.))
                    .pt(px(5.))
                    .text_center()
                    .child(div().typed(theme.types.now_header).text_color(theme.colours.text).child(texts::player_now_playing()))
                    .children(album.map(|album| div().truncate().typed(theme.types.now_header_detail).text_color(theme.colours.text2).child(album))),
            )
            .child(self.volume.clone())
            .child(more)
    }

    fn controls(&self, playing: &Playing, theme: &Theme, window: &mut Window, cx: &mut App) -> Div {
        let sizes = theme.sizes;
        let beside = Stage::beside(cx);
        let row = |top: f32, height: f32| div().absolute().left_0().right_0().top(px(top)).h(px(height)).flex().items_center();
        let reading = beside == Some(Side::Lyrics);
        let lyrics = IconButton::new("lyrics", icons::LYRICS, texts::player_lyrics())
            .size(sizes.now_side_button, 20.)
            .ground(if reading { Ground::Frosted } else { Ground::None })
            .pressed(reading)
            .action(|_, _, cx| Stage::turn(Side::Lyrics, cx));
        let open_artist = playing.artist.map(|artist| move |window: &mut Window, cx: &mut App| Router::go(Route::Artist(artist), window, cx));
        let words = div()
            .flex_1()
            .min_w_0()
            .flex()
            .flex_col()
            .items_center()
            .child(div().max_w_full().truncate().typed(theme.types.now_title).text_color(theme.colours.text).child(playing.title.clone()))
            .child(div().max_w_full().typed(theme.types.now_artist).text_color(theme.colours.text2).child(Link::new(
                "artist",
                playing.artist_name.clone(),
                open_artist,
            )));
        let time = |clock: &Entity<Clock>| {
            let height = px(theme.types.now_time.line_height);
            div().flex_1().w_0().child(clock.clone().cached(StyleRefinement::default().w_full().h(height)))
        };
        div()
            .child(row(0., 53.).left(px(-8.)).right(px(-8.)).gap(px(4.)).child(lyrics).child(words).child(buttons::like(playing, Place::Page, cx)))
            .child(row(67., 24.).child(time(&self.times[0])).children(quality(theme, window, cx)).child(time(&self.times[1])))
            .child(row(91., 26.).child(self.position.clone().cached(StyleRefinement::default().size_full())))
            .child(
                row(127., 72.)
                    .justify_center()
                    .gap(px(sizes.now_gap))
                    .child(buttons::previous(Place::Page, cx))
                    .child(buttons::play(Place::Page, cx))
                    .child(buttons::next(Place::Page, cx)),
            )
            .child(
                row(CONTROLS - 46., 46.)
                    .left(px(-6.))
                    .right(px(-6.))
                    .justify_between()
                    .child(buttons::shuffle(Place::Page, cx))
                    .child(up_next(beside == Some(Side::Queue), theme, window, cx))
                    .child(buttons::repeat(Place::Page, cx)),
            )
    }

    /// The queue or the lyrics. They fade at both edges.
    fn list(&self, side: Side, window: &Window, cx: &App) -> Div {
        let full = StyleRefinement::default().size_full();
        let backdrop = self.backdrop.read(cx);
        let list: AnyElement = match side {
            Side::Queue => self.queue.clone().cached(full).into_any_element(),
            Side::Lyrics => self.lyrics.clone().cached(full).into_any_element(),
        };
        div().child(list).child(backdrop.veil(FADE_TOP, true, window).top_0()).child(backdrop.veil(FADE_BOTTOM, false, window).bottom_0())
    }
}

/// The format of the file. It opens the menu that explains what happens to the sound.
fn quality(theme: &Theme, window: &mut Window, cx: &mut App) -> Option<AnyElement> {
    let words = SharedString::from(music::quality(&Music::library(cx).path().file));
    if words.is_empty() {
        return None;
    }
    let output = music::output_name(Music::library(cx).output());
    let state = control("quality", window, cx);
    let open: Action = Rc::new(|at: Bounds<Pixels>, window: &mut Window, cx: &mut App| {
        let middle = Bounds::new(point(at.center().x - px(OUTPUTS / 2.), at.top()), at.size);
        open_outputs(middle, window, cx);
    });
    let button = div().id("quality").relative().flex_none().role(Role::Button).aria_label(texts::player_output_now(&output, &words));
    Some(
        state
            .listen(button, Some(open))
            .px(px(9.))
            .py(px(4.))
            .rounded(px(8.))
            .bg(fade(theme.colours.fill, state.hover))
            .typed(theme.types.now_quality)
            .text_color(theme.colours.text2)
            .child(words)
            .child(state.ring(px(4.), cx))
            .into_any_element(),
    )
}

/// The button of the queue, with how much is left.
fn up_next(open: bool, theme: &Theme, window: &mut Window, cx: &mut App) -> impl IntoElement {
    let next = Stage::up_next(cx);
    let words = match next.count() {
        0 => texts::player_last_track().to_owned(),
        count => texts::player_queue_left(&texts::count_tracks(count as u64), &format::length(next.length)),
    };
    let state = control("up-next", window, cx);
    let radius = px(theme.sizes.now_pill / 2.);
    let (ground, colour) = if open { (theme.colours.text, theme.colours.page) } else { (theme.colours.round, theme.colours.text) };
    let turn: Action = Rc::new(|_, _, cx| Stage::turn(Side::Queue, cx));
    let button = div().id("up-next").relative().flex_none().role(Role::Button).aria_label(texts::player_up_next()).aria_expanded(open);
    state
        .listen(button, Some(turn))
        .h(px(theme.sizes.now_pill))
        .pl(px(21.))
        .pr(px(20.))
        .flex()
        .items_center()
        .gap(px(10.))
        .rounded(radius)
        .bg(ground)
        .shadow_around(radius, theme.colours.shadow_round)
        .typed(theme.types.now_pill)
        .text_color(colour)
        .child(icon(icons::QUEUE, px(18.), colour))
        .child(words)
        .child(state.ring(radius, cx))
}

impl Render for NowPlaying {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let accent = self.accent.unwrap_or(theme.accent);
        let page = div()
            .id("now-playing")
            .role(Role::Region)
            .aria_label(texts::player_now_playing())
            .track_focus(&self.focus)
            .size_full()
            .relative()
            .occlude()
            .child(self.backdrop.clone().cached(StyleRefinement::default().absolute().top_0().left_0().size_full()));
        let Some(playing) = Music::playing(cx).cloned() else { return tinted(accent, page) };
        let beside = Stage::beside(cx);
        let layout = Layout::new(window.viewport_size(), beside, theme.sizes.now_cover_most);
        let at = |part: Div, bounds: Bounds<Pixels>| part.absolute().left(bounds.left()).top(bounds.top()).w(bounds.size.width).h(bounds.size.height);
        let picture = layout.cover.map(|bounds| {
            let picture = cover(playing.cover, bounds.size.width, theme.sizes.now_cover_radius).shadow(theme.colours.shadow_cover_now);
            at(div().child(picture), bounds)
        });
        let list = layout.list.zip(beside).map(|(bounds, side)| at(self.list(side, window, cx), bounds));
        let controls = at(self.controls(&playing, &theme, window, cx), layout.controls);
        tinted(accent, page.children(picture).children(list).child(controls).child(self.top(&playing, &theme, cx)))
    }
}
