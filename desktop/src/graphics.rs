//! Lets the second graphics card of a laptop sleep.
//!
//! GPUI asks every driver for its cards before it takes one. NVIDIA's driver wakes its card for the answer, which takes most of a
//! second and power from the battery, although the other card draws the screen anyway.
use std::fs;
use std::path::Path;

/// What the Vulkan loader reads. A value that the user has set stays.
const HIDDEN: &str = "VK_LOADER_DRIVERS_DISABLE";
const CHOSEN: [&str; 3] = [HIDDEN, "VK_LOADER_DRIVERS_SELECT", "VK_DRIVER_FILES"];
const NVIDIA: &str = "0x10de";

/// Call it before anything else runs: it changes the environment of the program.
pub fn let_second_card_sleep() {
    let chosen = CHOSEN.iter().any(|name| std::env::var_os(name).is_some());
    if !chosen && second_card_sleeps(Path::new("/sys/bus/pci/devices")) && other_driver(Path::new("/usr/share/vulkan/icd.d")) {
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

fn other_driver(folder: &Path) -> bool {
    fs::read_dir(folder).into_iter().flatten().flatten().any(|file| !file.file_name().to_string_lossy().contains("nvidia"))
}

#[cfg(test)]
mod tests {
    use super::*;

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
