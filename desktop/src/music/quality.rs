//! Words for formats and outputs.
use crate::shared::format::{self, Quality};
use crate::shared::texts;
use sotto::{Format, Output, SoundPath, Steps};

/// "FLAC 24/96".
pub fn quality(of: &Format) -> String {
    format::quality(Quality { codec: &of.codec.to_string(), bits: of.bits, rate: of.rate, kbps: of.kbps })
}

/// "FLAC, 24-bit, 96 kHz".
pub fn quality_long(of: &Format) -> String {
    format::quality_long(Quality { codec: &of.codec.to_string(), bits: of.bits, rate: of.rate, kbps: of.kbps })
}

/// The name of an output. The one that the system chooses has none of its own.
pub fn output_name(output: Option<Output>) -> String {
    match output {
        Some(output) if !output.name().is_empty() => output.name().to_owned(),
        _ => texts::output_system().to_owned(),
    }
}

/// An output in a list: its name, and what it can do or what is wrong with it.
pub fn output_words(output: Output) -> (String, Option<String>) {
    if output.id().is_empty() {
        let now = (!output.name().is_empty()).then(|| texts::output_system_now(output.name()));
        return (texts::output_system().to_owned(), now);
    }
    let detail = match output.rate() {
        _ if !output.present() => Some(texts::output_missing().to_owned()),
        0 => None,
        rate => Some(texts::path_up_to(&format::bits_and_rate(output.bits(), rate))),
    };
    (output_name(Some(output)), detail)
}

/// What happens to the sound, in one line and one sentence.
pub fn verdict(path: &SoundPath) -> (&'static str, &'static str) {
    let has = |step| path.steps.contains(step);
    if path.exact {
        return if has(Steps::LOSSY) {
            (texts::path_as_it_is(), texts::path_as_it_is_detail())
        } else {
            (texts::path_original(), texts::path_original_detail())
        };
    }
    let why = if has(Steps::DAMAGED) {
        texts::path_changed_by_damage()
    } else if has(Steps::CONVERTED) {
        texts::path_changed_by_server()
    } else if [Steps::VOLUME, Steps::SAME_VOLUME, Steps::EQUALISER, Steps::CROSSFADE].into_iter().any(has) {
        texts::path_changed_by_settings()
    } else if [Steps::RESAMPLED, Steps::CHANNELS, Steps::FEWER_BITS, Steps::FROM_DSD, Steps::DSD_REFUSED].into_iter().any(has) {
        texts::path_changed_by_output()
    } else if has(Steps::MIXER) {
        texts::path_changed_by_system()
    } else {
        return (texts::path_not_known(), texts::path_not_known_detail());
    };
    (texts::path_changed(), why)
}

/// Every step between the file and the output that changes the sound: what it is, and the detail.
pub fn steps(path: &SoundPath, volume: f32, output: &str) -> Vec<(String, String)> {
    let file = &path.file;
    let known = |step, title: &str, detail: String| path.steps.contains(step).then(|| (title.to_owned(), detail));
    let channels = |n: u32| match n {
        1 => texts::path_mono().to_owned(),
        2 => texts::path_stereo().to_owned(),
        n => texts::path_channel_count(n.into()),
    };
    let rate = |hz| texts::format_kilohertz(&format::kilohertz(hz));
    [
        known(Steps::CONVERTED, texts::path_smaller_copy(), texts::path_smaller_copy_detail().into()),
        known(Steps::DAMAGED, texts::path_damaged(), texts::path_damaged_detail().into()),
        known(Steps::DSD_REFUSED, texts::path_dsd_refused(), texts::path_dsd_refused_detail(output)),
        known(Steps::FROM_DSD, texts::path_from_dsd(), texts::path_from_dsd_detail(&format::bits_and_rate(path.bits, path.rate))),
        known(Steps::SAME_VOLUME, texts::path_same_volume(), texts::path_same_volume_detail().into()),
        known(Steps::EQUALISER, texts::path_equaliser(), String::new()),
        known(Steps::CROSSFADE, texts::path_crossfade(), String::new()),
        known(Steps::RESAMPLED, &texts::path_resampled(&rate(path.rate)), texts::path_resampled_detail(&rate(file.rate))),
        known(Steps::CHANNELS, &texts::path_channels(&channels(path.channels)), texts::path_channels_detail(&channels(file.channels))),
        known(Steps::VOLUME, texts::path_volume(), texts::path_volume_detail((volume * 100.).round() as u64)),
        known(Steps::FEWER_BITS, &texts::path_fewer_bits(path.bits.into()), texts::path_fewer_bits_detail(file.bits.into())),
        known(Steps::MIXER, texts::path_mixer(), texts::path_mixer_detail().into()),
        known(Steps::DOP, texts::path_dop(), texts::path_dop_detail().into()),
        known(Steps::NOT_KNOWN, texts::path_system_unknown(), texts::path_system_unknown_detail().into()),
    ]
    .into_iter()
    .flatten()
    .collect()
}
