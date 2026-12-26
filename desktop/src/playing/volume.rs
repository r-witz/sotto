//! The volume button and its slider, which opens under the pointer.
use super::Place;
use crate::music::Music;
use crate::shared::tokens::durations;
use crate::shared::{icons, texts};
use crate::theme::{Theme, Typed, shadows};
use crate::ui::motion::{Glide, ease, settle};
use crate::ui::{Ground, IconButton, Slide, Slider, SliderState, wheel_steps};
use gpui::{Context, Entity, IntoElement, Render, Window, div, prelude::*, px};
use sotto::Event;

/// One step of the wheel or of an arrow key.
const STEP: f32 = 0.04;

pub struct Volume {
    place: Place,
    slider: Entity<SliderState>,
    over_button: bool,
    over_slider: bool,
    shown: Glide,
    moved: Glide,
}

impl Volume {
    pub fn new(place: Place, cx: &mut Context<Self>) -> Self {
        cx.subscribe(&Music::entity(cx), |_, _, event, cx| {
            if matches!(event, Event::Player | Event::Outputs) {
                cx.notify();
            }
        })
        .detach();
        Self { place, slider: cx.new(SliderState::new), over_button: false, over_slider: false, shown: Glide::new(0.), moved: Glide::new(0.) }
    }

    /// Sets the volume, and takes back the mute.
    fn change(slide: Slide, cx: &mut gpui::App) {
        let player = Music::player(cx);
        let library = Music::library(cx);
        let volume = match slide {
            Slide::To(value) | Slide::Set(value) => value,
            Slide::Step(step) => (if player.muted { 0. } else { player.volume }) + step * STEP,
        };
        library.set_volume(volume.clamp(0., 1.));
        if player.muted {
            library.set_muted(false);
        }
    }
}

impl Render for Volume {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let sizes = theme.sizes;
        let player = Music::player(cx);
        let volume = if player.muted { 0. } else { player.volume };
        let slider = self.slider.read(cx);
        let by_key = slider.focus.is_focused(window) && window.last_input_was_keyboard();
        let open = self.over_button || self.over_slider || slider.held.is_some() || by_key;
        let goal = if open { 1. } else { 0. };
        self.shown.go(goal, durations::VOLUME_FADE, ease, cx);
        self.moved.go(goal, durations::VOLUME_MOVE, settle, cx);
        let (shown, moved) = (self.shown.draw(window), self.moved.draw(window));

        let this = cx.entity();
        let glyph = if volume == 0. {
            icons::MUTE
        } else if volume < 0.4 {
            icons::VOLUME_LOW
        } else {
            icons::VOLUME
        };
        let button = IconButton::new("mute", glyph, if player.muted { texts::player_unmute() } else { texts::player_mute() })
            .action(move |_, _, cx| Music::library(cx).set_muted(!player.muted));
        // On the page the button is at the top, so the slider opens below it.
        let on_page = self.place == Place::Page;
        let side = if on_page { sizes.now_side_button } else { sizes.icon_button };
        let button = if on_page { button.size(side, 20.).ground(Ground::Frosted) } else { button };
        let gap = px(side + 8. - 6. * (1. - moved));
        // It stays in the tree while it is closed, so that the keyboard can reach it, but the pointer goes through it then.
        let popup = div()
            .id("volume-popup")
            .absolute()
            .left(px((side - sizes.volume_width) / 2.))
            .map(|popup| if on_page { popup.top(gap) } else { popup.bottom(gap) })
            .w(px(sizes.volume_width))
            .h(px(sizes.volume_height))
            .opacity(shown)
            .when(shown > 0., |popup| {
                let this = this.clone();
                popup.occlude().on_hover(move |&over, _, cx| {
                    this.update(cx, |volume, cx| {
                        volume.over_slider = over;
                        cx.notify();
                    })
                })
            })
            .pt(px(12.))
            .pb(px(18.))
            .flex()
            .flex_col()
            .items_center()
            .gap(px(12.))
            .rounded(px(sizes.volume_radius))
            .bg(theme.colours.sheet)
            .shadow(shadows(theme.colours.shadow_menu))
            .child(div().typed(theme.types.volume_number).text_color(theme.colours.text2).child(format!("{}", (volume * 100.).round())))
            .child(
                div().flex_1().min_h_0().w(px(44.)).child(
                    Slider::new("volume", &self.slider, texts::player_volume(), volume, |slide, _, cx| Self::change(slide, cx))
                        .upright()
                        .thick(sizes.volume_track, sizes.volume_track)
                        .knob(sizes.volume_knob, true),
                ),
            )
            // Bridges the gap to the button, so that the way there does not close it.
            .child(div().absolute().left_0().right_0().h(px(14.)).map(|bridge| if on_page { bridge.top(px(-14.)) } else { bridge.bottom(px(-14.)) }));
        div()
            .id("volume-area")
            .relative()
            .flex_none()
            .on_hover(cx.listener(|volume, &over, _, cx| {
                volume.over_button = over;
                cx.notify();
            }))
            .on_scroll(|event, _, cx| {
                cx.stop_propagation();
                Self::change(Slide::Step(wheel_steps(&event.delta)), cx);
            })
            .child(button)
            .child(popup)
    }
}
