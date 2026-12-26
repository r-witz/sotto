//! Lets the second graphics card of a laptop sleep.
//!
//! GPUI asks every driver for its cards before it takes one. NVIDIA's driver wakes its card for the answer, which takes most of a
//! second and power from the battery, although the other card draws the screen anyway. The driver also takes 20 MB, and as long as the app
//! runs, the card cannot sleep again.
use std::fs;
use std::path::Path;

/// What the Vulkan loader reads. A value that the user has set stays.
const HIDDEN: &str = "VK_LOADER_DRIVERS_DISABLE";
const CHOSEN: [&str; 3] = [HIDDEN, "VK_LOADER_DRIVERS_SELECT", "VK_DRIVER_FILES"];
const NVIDIA: &str = "0x10de";

/// Call it before anything else runs: it changes the environment of the program.
pub fn let_second_card_sleep() {
    let chosen = CHOSEN.iter().any(|name| std::env::var_os(name).is_some());
    let idle = second_card_sleeps(Path::new("/sys/bus/pci/devices")) || second_card_has_no_screen(Path::new("/sys/class/drm"));
    if !chosen && idle && other_driver(Path::new("/usr/share/vulkan/icd.d")) {
        // SAFETY: no other thread runs yet that could read the environment.
        unsafe { std::env::set_var(HIDDEN, "*nvidia*") };
    }
}

/// Whether a card from NVIDIA is asleep while one of another maker is awake.
fn second_card_sleeps(devices: &Path) -> bool {
    let (mut asleep, mut other) = (false, false);
    for device in fs::read_dir(devices).into_iter().flatten().flatten() {
        let read = |name: &str| fs::read_to_string(device.path().join(name)).unwrap_or_default();
        // 0x03 is the class of graphics cards.
        if read("class").starts_with("0x03") {
            let awake = read("power/runtime_status").trim() == "active";
            match read("vendor").trim() {
                NVIDIA => asleep |= !awake,
                _ => other |= awake,
            }
        }
    }
    asleep && other
}

/// Whether all screens that are on belong to cards of other makers.
fn second_card_has_no_screen(drm: &Path) -> bool {
    let (mut nvidia, mut other) = (false, false);
    for entry in fs::read_dir(drm).into_iter().flatten().flatten() {
        let name = entry.file_name().to_string_lossy().into_owned();
        // A connector is called "card1-eDP-1", after its card.
        let Some((card, _)) = name.split_once('-') else { continue };
        let read = |path: &str| fs::read_to_string(drm.join(path)).unwrap_or_default();
        if read(&format!("{name}/enabled")).trim() == "enabled" {
            match read(&format!("{card}/device/vendor")).trim() {
                NVIDIA => nvidia = true,
                _ => other = true,
            }
        }
    }
    other && !nvidia
}

fn other_driver(folder: &Path) -> bool {
    fs::read_dir(folder).into_iter().flatten().flatten().any(|file| !file.file_name().to_string_lossy().contains("nvidia"))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn hides_a_card_without_a_screen() {
        let folder = std::env::temp_dir().join(format!("sotto-screens-{}", std::process::id()));
        let write = |path: &str, text: &str| {
            let path = folder.join(path);
            fs::create_dir_all(path.parent().unwrap()).unwrap();
            fs::write(path, text).unwrap();
        };
        write("card1/device/vendor", "0x10de\n");
        write("card2/device/vendor", "0x8086\n");
        write("card1-DP-1/enabled", "disabled\n");
        write("card2-eDP-1/enabled", "disabled\n");
        assert!(!second_card_has_no_screen(&folder), "all screens are off");
        write("card2-eDP-1/enabled", "enabled\n");
        assert!(second_card_has_no_screen(&folder));
        write("card1-DP-1/enabled", "enabled\n");
        assert!(!second_card_has_no_screen(&folder), "it draws a screen");
        fs::remove_dir_all(folder).unwrap();
    }

    #[test]
    fn hides_only_a_card_that_sleeps_beside_another() {
        let folder = std::env::temp_dir().join(format!("sotto-cards-{}", std::process::id()));
        let card = |name: &str, vendor: &str, status: &str| {
            let card = folder.join(name);
            fs::create_dir_all(card.join("power")).unwrap();
            fs::write(card.join("class"), "0x030000\n").unwrap();
            fs::write(card.join("vendor"), format!("{vendor}\n")).unwrap();
            fs::write(card.join("power/runtime_status"), format!("{status}\n")).unwrap();
        };
        card("b", NVIDIA, "suspended");
        assert!(!second_card_sleeps(&folder), "the only card");
        card("a", "0x8086", "active");
        assert!(second_card_sleeps(&folder));
        card("b", NVIDIA, "active");
        assert!(!second_card_sleeps(&folder), "in use");
        fs::remove_dir_all(folder).unwrap();
    }
}
