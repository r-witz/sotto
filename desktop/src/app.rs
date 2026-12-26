//! Starts the app: the library, the window and the keys.
use crate::assets::{Assets, load_fonts};
use crate::music::{Health, Music};
use crate::options::Options;
use crate::pages;
use crate::shell::{self, Shell};
use crate::theme::{Choice, Theme};
use crate::ui::Overlays;
use gpui::{App, AppContext, Bounds, WindowBounds, WindowOptions, px, size};
use std::time::Instant;

/// Follows the freedesktop rules, so that desktops find the icon and the media keys of the app.
pub const APP_ID: &str = "org.sotto.Sotto";

pub fn run(options: Options) {
    let start = Instant::now();
    gpui_platform::application().with_assets(Assets).run(move |cx| {
        load_fonts(cx);
        Theme::init(options.theme.unwrap_or(Choice::System), cx);
        let config =
            sotto::Config { data_folder: options.data.clone(), cache_folder: options.cache.clone(), silent: options.silent, ..Default::default() };
        if let Err(problem) = Music::open(config, cx) {
            eprintln!("sotto: the library could not be opened: {problem}");
            // Nothing is open yet that would have to be closed.
            std::process::exit(1);
        }
        if options.theme.is_none()
            && let Some(choice) = Choice::read(Music::library(cx).note(Choice::NOTE))
        {
            Theme::choose(choice, cx);
        }
        shell::bind_keys(cx);
        crate::search::Search::init(cx);
        Overlays::init(cx);
        Health::init(cx);
        crate::trouble::init(cx);
        open_window(&options, start, cx);
        cx.on_window_closed(|cx, _| {
            crate::sources::leave_now(cx);
            cx.quit();
        })
        .detach();
    });
}

fn open_window(options: &Options, start: Instant, cx: &mut App) {
    let bounds = Bounds::centered(None, options.size.unwrap_or(size(px(1280.), px(820.))), cx);
    let window = WindowOptions {
        window_bounds: Some(WindowBounds::Windowed(bounds)),
        window_min_size: Some(size(px(560.), px(480.))),
        app_id: Some(APP_ID.into()),
        titlebar: Some(gpui::TitlebarOptions { title: Some(crate::shared::texts::app_name().into()), ..Default::default() }),
        // Music goes on while another window is in front, and so do the progress line and the moving bars.
        inactive_frame_interval: None,
        ..Default::default()
    };
    let route = pages::find(options.page.as_deref(), cx);
    let measure = options.measure;
    let opened = cx.open_window(window, move |window, cx| {
        if measure {
            window.on_next_frame(move |_, _| eprintln!("first frame after {} ms", start.elapsed().as_millis()));
        }
        cx.new(|cx| Shell::new(route, window, cx))
    });
    cx.spawn(async move |cx| match opened.await {
        Ok(window) => cx.update(|cx| crate::media_keys::connect(window.into(), cx)),
        Err(problem) => {
            eprintln!("sotto: the window could not be opened: {problem}");
            cx.update(|cx| cx.quit());
        }
    })
    .detach();
}
