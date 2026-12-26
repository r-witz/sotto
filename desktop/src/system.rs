//! What the user asks of all apps in the settings of the system: less motion and more contrast.
use crate::theme::Theme;
use gpui::{App, Context, Window};

struct Wishes {
    less_motion: bool,
    more_contrast: bool,
}

impl Wishes {
    fn grant(self, cx: &mut App) {
        cx.set_reduce_motion(self.less_motion);
        Theme::strengthen(self.more_contrast, cx);
    }
}

/// Asks the desktop, and hears from it when something changes.
#[cfg(target_os = "linux")]
pub fn follow<T: 'static>(_: &mut Window, cx: &mut Context<T>) {
    use ashpd::desktop::settings::Settings;
    use futures::StreamExt;
    cx.spawn(async move |_, cx| {
        // Without a portal there is nobody to ask.
        let Ok(settings) = Settings::new().await else { return };
        let Ok(changes) = settings.receive_setting_changed().await else { return };
        let mut changes = std::pin::pin!(changes.filter(|change| std::future::ready(KEYS.iter().any(|(_, key)| *key == change.key()))));
        loop {
            let wishes = ask(&settings).await;
            cx.update(|cx| wishes.grant(cx));
            if changes.next().await.is_none() {
                return;
            }
        }
    })
    .detach();
}

/// First what all desktops share, then GNOME's own switches, for desktops that do not have the shared one yet.
#[cfg(target_os = "linux")]
const KEYS: [(&str, &str); 4] = [
    ("org.freedesktop.appearance", "reduced-motion"),
    ("org.gnome.desktop.interface", "enable-animations"),
    ("org.freedesktop.appearance", "contrast"),
    ("org.gnome.desktop.a11y.interface", "high-contrast"),
];

#[cfg(target_os = "linux")]
async fn ask(settings: &ashpd::desktop::settings::Settings) -> Wishes {
    let [motion, animations, contrast, high_contrast] = KEYS;
    let number = async |(space, key)| settings.read::<u32>(space, key).await.ok();
    let switch = async |(space, key)| settings.read::<bool>(space, key).await.ok();
    Wishes {
        less_motion: match number(motion).await {
            Some(wish) => wish == 1,
            None => switch(animations).await == Some(false),
        },
        more_contrast: match number(contrast).await {
            Some(wish) => wish == 1,
            None => switch(high_contrast).await == Some(true),
        },
    }
}

/// Asks the system now, and again when the user comes back to the window, which may be from its settings.
#[cfg(not(target_os = "linux"))]
pub fn follow<T: 'static>(window: &mut Window, cx: &mut Context<T>) {
    ask().grant(cx);
    cx.observe_window_activation(window, |_, window, cx| {
        if window.is_window_active() {
            ask().grant(cx);
        }
    })
    .detach();
}

#[cfg(target_os = "macos")]
fn ask() -> Wishes {
    let workspace = objc2_app_kit::NSWorkspace::sharedWorkspace();
    Wishes { less_motion: workspace.accessibilityDisplayShouldReduceMotion(), more_contrast: workspace.accessibilityDisplayShouldIncreaseContrast() }
}

#[cfg(windows)]
fn ask() -> Wishes {
    use windows::Win32::UI::Accessibility::{HCF_HIGHCONTRASTON, HIGHCONTRASTW};
    use windows::Win32::UI::WindowsAndMessaging::{
        SPI_GETCLIENTAREAANIMATION, SPI_GETHIGHCONTRAST, SYSTEM_PARAMETERS_INFO_ACTION, SYSTEM_PARAMETERS_INFO_UPDATE_FLAGS, SystemParametersInfoW,
    };
    use windows::core::BOOL;
    fn read<A>(what: SYSTEM_PARAMETERS_INFO_ACTION, size: u32, answer: &mut A) -> bool {
        // SAFETY: `answer` is what Windows writes for `what`, and lives until the call returns.
        unsafe { SystemParametersInfoW(what, size, Some(std::ptr::from_mut(answer).cast()), SYSTEM_PARAMETERS_INFO_UPDATE_FLAGS(0)) }.is_ok()
    }
    let mut animations = BOOL::from(true);
    let mut contrast = HIGHCONTRASTW { cbSize: size_of::<HIGHCONTRASTW>() as u32, ..Default::default() };
    Wishes {
        less_motion: read(SPI_GETCLIENTAREAANIMATION, 0, &mut animations) && !animations.as_bool(),
        more_contrast: read(SPI_GETHIGHCONTRAST, contrast.cbSize, &mut contrast) && contrast.dwFlags.contains(HCF_HIGHCONTRASTON),
    }
}
