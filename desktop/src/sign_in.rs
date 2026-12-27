//! The dialog that signs in to a server.
use crate::music::Music;
use crate::router::{Route, Router};
use crate::shared::{icons, texts};
use crate::sources;
use crate::theme::{Theme, Typed, shadows};
use crate::trouble;
use crate::ui::{Dialog, Field, FieldEvent, IconButton, Look, Overlays, TextButton, bars_of};
use gpui::{
    AnyElement, App, Bounds, ClipboardItem, ClipboardKind, Context, Entity, IntoElement, MouseButton, Pixels, Render, Role, SharedString, Window,
    div, prelude::*, px,
};
use sotto::{Event, Problem, Source};

const ADDRESS: usize = 0;
const USER: usize = 1;
const PASSWORD: usize = 2;

pub struct SignInDialog {
    source: Source,
    fields: [Entity<Field>; 3],
    stage: Stage,
    /// The line under the fields.
    problem: Option<SharedString>,
    /// Signing in without a password.
    by_code: bool,
}

#[derive(Clone, PartialEq)]
enum Stage {
    /// Waits for the user.
    Form,
    /// Waits for the server.
    Asking,
    /// Waits until the user has entered the code somewhere else.
    Code { code: SharedString, link: SharedString },
}

impl SignInDialog {
    /// Asks for the account. When somebody was signed in there before, their address and name are there already.
    pub fn open(source: Source, window: &mut Window, cx: &mut App) {
        let dialog = cx.new(|cx| Self::new(source, window, cx));
        let title = texts::sign_in_title(sources::name(source));
        Overlays::show(Dialog::new(title, dialog.clone()).width(Theme::get(cx).sizes.dialog_width_small), window, cx);
        dialog.update(cx, |dialog, cx| {
            if source == Source::PLEX {
                dialog.sign_in(true, window, cx);
            } else {
                let first =
                    [ADDRESS, USER].into_iter().find(|&at| dialog.has(at) && dialog.fields[at].read(cx).text().is_empty()).unwrap_or(PASSWORD);
                let first = dialog.fields[first].read(cx).focus.clone();
                window.focus(&first, cx);
            }
        });
    }

    /// hifi-api knows no names, only keys.
    fn has(&self, field: usize) -> bool {
        field != USER || self.source != Source::HIFI
    }

    fn new(source: Source, window: &mut Window, cx: &mut Context<Self>) -> Self {
        // The whole address: without "https://" the library would also try to sign in without encryption.
        let known = Music::library(cx).known(source).map(|known| (known.address.to_owned(), known.user.to_owned()));
        let address = cx.new(|cx| Field::new(texts::sign_in_address(), cx).bare(texts::sign_in_address_example()));
        let user = cx.new(|cx| Field::new(texts::sign_in_user(), cx).bare(""));
        let password = cx.new(|cx| Field::new(secret(source), cx).bare("").secret());
        if let Some((there, name)) = known {
            address.update(cx, |field, cx| field.set_text(&there, window, cx));
            user.update(cx, |field, cx| field.set_text(&name, window, cx));
        }
        let fields = [address, user, password];
        for (at, field) in fields.iter().enumerate() {
            cx.subscribe_in(field, window, move |this, _, event, window, cx| match event {
                FieldEvent::Done if at == PASSWORD => this.sign_in(false, window, cx),
                FieldEvent::Done => {
                    let next = if this.has(at + 1) { at + 1 } else { PASSWORD };
                    let next = this.fields[next].read(cx).focus.clone();
                    window.focus(&next, cx);
                }
                FieldEvent::Changed => {
                    this.problem = None;
                    cx.notify();
                }
            })
            .detach();
            // The label of the row with the focus is brighter.
            cx.on_focus(&field.read(cx).focus.clone(), window, |_, _, cx| cx.notify()).detach();
            cx.on_blur(&field.read(cx).focus.clone(), window, |_, _, cx| cx.notify()).detach();
        }
        cx.subscribe_in(&Music::entity(cx), window, |this, _, event, window, cx| {
            if *event == Event::SignIn {
                this.answer(window, cx);
            }
        })
        .detach();
        // Closing the dialog, in whatever way, ends what it has begun.
        cx.on_release(|this, cx| {
            if this.stage != Stage::Form {
                Music::library(cx).cancel_sign_in();
            }
        })
        .detach();
        Self { source, fields, stage: Stage::Form, problem: None, by_code: false }
    }

    fn sign_in(&mut self, by_code: bool, window: &mut Window, cx: &mut Context<Self>) {
        if self.stage != Stage::Form {
            return;
        }
        let [address, user, password] = self.fields.each_ref().map(|field| field.read(cx).text().to_owned());
        let (address, user) = (address.trim(), user.trim());
        if self.source != Source::PLEX && address.is_empty() {
            return self.complain(texts::sign_in_missing_address().into(), Some(ADDRESS), window, cx);
        }
        if !by_code && user.is_empty() && self.has(USER) {
            return self.complain(texts::sign_in_missing_user().into(), Some(USER), window, cx);
        }
        self.by_code = by_code;
        let library = Music::library(cx);
        let asked = if by_code { library.sign_in(self.source, address, "", "") } else { library.sign_in(self.source, address, user, &password) };
        match asked {
            Ok(()) => self.go(Stage::Asking, cx),
            Err(problem) => self.refuse(problem, window, cx),
        }
    }

    fn go(&mut self, stage: Stage, cx: &mut Context<Self>) {
        self.stage = stage;
        self.problem = None;
        for field in &self.fields {
            field.update(cx, |field, cx| field.turn_off(self.stage != Stage::Form, cx));
        }
        cx.notify();
    }

    /// Reads how far the library has come.
    fn answer(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let state = Music::library(cx).sign_in_state();
        if self.stage == Stage::Form || state.source != self.source {
            return;
        }
        let (code, link) = (SharedString::from(state.code.to_owned()), SharedString::from(state.link.to_owned()));
        match (state.running, state.problem) {
            (true, _) if code.is_empty() => {}
            (true, _) => self.go(Stage::Code { code, link }, cx),
            (false, Some(problem)) => self.refuse(problem, window, cx),
            (false, None) => {
                // The new source is there. Nothing is left that the dialog could cancel.
                self.stage = Stage::Form;
                window.defer(cx, |window, cx| {
                    Overlays::dismiss(window, cx);
                    Router::go(Route::Home, window, cx);
                });
            }
        }
    }

    fn refuse(&mut self, problem: Problem, window: &mut Window, cx: &mut Context<Self>) {
        let (text, field) = said(self.source, problem, self.by_code);
        self.go(Stage::Form, cx);
        self.complain(text, field, window, cx);
    }

    /// Says what is wrong and leads to the field where it can be put right.
    fn complain(&mut self, text: SharedString, field: Option<usize>, window: &mut Window, cx: &mut Context<Self>) {
        if let Some(field) = field.filter(|_| self.source != Source::PLEX) {
            self.fields[field].update(cx, |field, cx| {
                window.focus(&field.focus, cx);
                field.select_all(window, cx);
            });
        }
        self.problem = Some(text);
        cx.notify();
    }

    fn form(&self, window: &mut Window, cx: &mut Context<Self>) -> Vec<AnyElement> {
        let theme = Theme::get(cx);
        let (sizes, colours) = (theme.sizes, theme.colours);
        let asking = self.stage == Stage::Asking;
        let focused = self.fields.iter().any(|field| field.read(cx).focus.is_focused(window));
        let labels = [texts::sign_in_address(), texts::sign_in_user(), secret(self.source)];
        let rows = self.fields.iter().zip(labels).enumerate().filter(|(at, _)| self.has(*at)).map(|(at, (field, label))| {
            let here = field.read(cx).focus.is_focused(window);
            let hidden = field.read(cx).is_secret();
            let focus = field.read(cx).focus.clone();
            let eye = (at == PASSWORD).then(|| {
                let (icon, label) =
                    if hidden { (icons::EYE, texts::sign_in_show_password()) } else { (icons::EYE_OFF, texts::sign_in_hide_password()) };
                let field = field.clone();
                let eye = IconButton::new("eye", icon, label).off(asking);
                div().mr(px(-10.)).child(eye.action(move |_, _, cx| field.update(cx, |field, cx| field.hide(!hidden, cx))))
            });
            div()
                .id(("row", at))
                .h(px(sizes.field_row))
                .flex()
                .items_center()
                .gap(px(12.))
                .when(at < PASSWORD, |row| row.border_b_1().border_color(colours.line))
                .on_mouse_down(MouseButton::Left, move |_, window, cx| {
                    window.focus(&focus, cx);
                    window.prevent_default();
                })
                .child(
                    div()
                        .flex_none()
                        .w(px(sizes.field_row_label))
                        .typed(theme.types.field_row_label)
                        .text_color(if here && !asking { colours.text } else { colours.text2 })
                        .child(label),
                )
                .child(div().flex_1().min_w_0().child(field.clone()))
                .children(eye)
        });
        let card = div()
            .px(px(16.))
            .py(px(2.))
            .rounded(px(sizes.card_radius))
            .bg(colours.card)
            .shadow(shadows(if focused && !asking { colours.shadow_field_focus } else { colours.shadow_card }))
            .children(rows);
        let mut parts = vec![card.into_any_element(), self.line(&theme), self.go_on(texts::sign_in_sign_in(), asking && !self.by_code, false, cx)];
        if self.source == Source::JELLYFIN {
            let without =
                TextButton::new("without", texts::sign_in_without_password(), Look::Plain).busy(asking && self.by_code).action(self.press(true, cx));
            parts.push(div().mt(px(4.)).child(without).into_any_element());
        }
        parts
    }

    /// What went wrong. The line is always there, so that nothing moves when it is filled.
    fn line(&self, theme: &Theme) -> AnyElement {
        div()
            .id("problem")
            .role(Role::Alert)
            .aria_label(self.problem.clone().unwrap_or_default())
            .min_h(px(theme.sizes.dialog_message))
            .px(px(2.))
            .py(px(10.))
            .typed(theme.types.dialog_message)
            .text_color(theme.colours.danger)
            .children(self.problem.clone())
            .into_any_element()
    }

    fn go_on(&self, label: &'static str, busy: bool, by_code: bool, cx: &mut Context<Self>) -> AnyElement {
        TextButton::new("sign-in", label, Look::Solid).busy(busy).action(self.press(by_code, cx)).into_any_element()
    }

    fn press(&self, by_code: bool, cx: &mut Context<Self>) -> impl Fn(Bounds<Pixels>, &mut Window, &mut App) + 'static {
        let this = cx.entity();
        move |_, window, cx| this.update(cx, |this, cx| this.sign_in(by_code, window, cx))
    }

    fn code(&self, code: &SharedString, link: &SharedString, cx: &mut Context<Self>) -> Vec<AnyElement> {
        let theme = Theme::get(cx);
        let (sizes, colours) = (theme.sizes, theme.colours);
        let boxes = code.chars().map(|letter| {
            div()
                .w(px(sizes.code_width))
                .h(px(sizes.code_height))
                .rounded(px(sizes.code_radius))
                .bg(colours.card)
                .shadow(shadows(colours.shadow_card))
                .flex()
                .items_center()
                .justify_center()
                .typed(theme.types.code)
                .child(letter.to_string())
        });
        let copied = code.clone();
        let boxes = div()
            .id("code")
            .role(Role::Button)
            .aria_label(texts::sign_in_copy_code())
            .aria_value(spelled(code))
            .cursor_pointer()
            .on_click(move |_, _, cx| {
                cx.write_clipboard(ClipboardKind::Standard, ClipboardItem::new_string(copied.to_string()));
                Overlays::say(texts::sign_in_code_copied(), None, cx);
            })
            .pt(px(10.))
            .pb(px(4.))
            .flex()
            .justify_center()
            .gap(px(sizes.code_gap))
            .children(boxes);
        let plex = self.source == Source::PLEX;
        // The link also contains the code, which nobody has to type twice.
        let page = sources::short(link.split('?').next().unwrap_or(link));
        let how = if plex { texts::sign_in_code_detail(page) } else { texts::sign_in_jellyfin_code_detail().to_owned() };
        let how = div().pt(px(12.)).pb(px(18.)).flex().justify_center().typed(theme.types.body).text_color(colours.text2).child(how);
        let waiting = if plex { texts::sign_in_waiting_for_plex() } else { texts::sign_in_waiting_for_jellyfin() };
        let waiting = div()
            .id("waiting")
            .role(Role::Status)
            .aria_label(waiting)
            .h(px(44.))
            .flex()
            .items_center()
            .justify_center()
            .gap(px(10.))
            .typed(theme.types.dialog_message)
            .font_weight(gpui::FontWeight::MEDIUM)
            .text_color(colours.text2)
            .child(bars_of(14., true, colours.text2, cx))
            .child(waiting);
        let link = link.clone();
        let open = (plex && !link.is_empty())
            .then(|| TextButton::new("open", texts::sign_in_open_plex(), Look::Solid).action(move |_, _, cx| cx.open_url(&link)).into_any_element());
        [Some(boxes.into_any_element()), Some(how.into_any_element()), open, Some(waiting.into_any_element())].into_iter().flatten().collect()
    }
}

/// What the last field asks for.
fn secret(source: Source) -> &'static str {
    if source == Source::HIFI { texts::sign_in_key() } else { texts::sign_in_password() }
}

/// The words for a problem, and the field that it is about.
fn said(source: Source, problem: Problem, by_code: bool) -> (SharedString, Option<usize>) {
    match problem {
        // The code was not entered in time. The button says what to do.
        Problem::SIGN_IN if by_code => ("".into(), None),
        Problem::SIGN_IN if source == Source::HIFI => (texts::problem_wrong_key().into(), Some(PASSWORD)),
        Problem::SIGN_IN => (texts::problem_wrong_password().into(), Some(PASSWORD)),
        Problem::NO_CONNECTION => (texts::problem_server_gone(sources::name(source)).into(), Some(ADDRESS)),
        Problem::NOT_FOUND | Problem::SERVER | Problem::BAD_ARGUMENT => (texts::problem_no_server_there().into(), Some(ADDRESS)),
        Problem::NOT_TRUSTED => (texts::problem_not_trusted().into(), Some(ADDRESS)),
        Problem::NOT_ALLOWED => (texts::sign_in_refused().into(), Some(USER)),
        Problem::NOT_SUPPORTED if by_code => (texts::sign_in_quick_connect_off().into(), None),
        problem => (trouble::words(problem).into(), None),
    }
}

/// A code as a screen reader should say it: letter by letter.
fn spelled(code: &str) -> String {
    code.chars().map(String::from).collect::<Vec<_>>().join(" ")
}

impl Render for SignInDialog {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let theme = Theme::get(cx);
        let parts = match (&self.stage, self.source) {
            (Stage::Code { code, link }, _) => self.code(&code.clone(), &link.clone(), cx),
            // Plex has no form: there is only the code, or why there is none.
            (stage, Source::PLEX) => {
                let asking = *stage == Stage::Asking;
                vec![self.line(&theme), self.go_on(texts::sign_in_try_again(), asking, true, cx)]
            }
            _ => self.form(window, cx),
        };
        div().flex().flex_col().children(parts)
    }
}
