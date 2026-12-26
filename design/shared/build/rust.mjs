// Writes the shared files of the desktop app (Rust, GPUI).
import { LAYOUTS, THEMES, isNumber, parts, snake } from './read.mjs';

const f = n => (Number.isInteger(n) ? n + '.0' : String(n));
const quote = s => '"' + s.replace(/\\/g, '\\\\').replace(/"/g, '\\"').replace(/\n/g, '\\n') + '"';
const rgba = c => 'rgba(' + [c.r, c.g, c.b].map(v => '0x' + v.toString(16).padStart(2, '0')).join(', ') + ', ' + f(c.a) + ')';
const constant = name => snake(name).toUpperCase();

export function tokens(t, about, familyOf) {
  const fields = (list, type) => list.map(n => '    pub ' + snake(n) + ': ' + type + ',').join('\n');
  const shadow = s => 'Shadow { x: ' + f(s.x) + ', y: ' + f(s.y) + ', blur: ' + f(s.blur) + ', spread: ' + f(s.spread) + ', inset: ' + s.inset + ', colour: ' + rgba(s.colour) + ' }';
  const style = s => 'TypeStyle { family: ' + quote(familyOf(s)) + ', size: ' + f(s.size) + ', line_height: ' + f(s.line) + ', weight: ' + f(s.weight) + ', tabular: ' + s.digits + ' }';
  const theme = name => 'pub static ' + name.toUpperCase() + ': Theme = Theme {\n'
    + Object.entries(t.colours).map(([k, v]) => '    ' + snake(k) + ': ' + rgba(v[name]) + ',').join('\n') + '\n'
    + Object.entries(t.shadows).map(([k, v]) => '    shadow_' + snake(k) + ': &[' + v[name].map(shadow).join(', ') + '],').join('\n') + '\n};';
  const layout = (type, name, list, value) => 'pub static ' + name.toUpperCase() + '_' + type.toUpperCase() + ': ' + type + ' = ' + type + ' {\n'
    + Object.entries(list).map(([k, v]) => '    ' + snake(k) + ': ' + value(v[name]) + ',').join('\n') + '\n};';
  const flat = (list, type, value) => Object.entries(list).map(([k, v]) => '    pub const ' + constant(k) + ': ' + type + ' = ' + value(v) + ';').join('\n');
  const columns = ([name, { phone, desktop }]) => 'pub fn ' + snake(name) + '(' + (desktop.length === 1 ? '_' : '') + 'page_width: f32) -> usize {\n    '
    + (desktop.least ? 'fitting(page_width, ' + f(desktop.least) + ')' : desktop.map(([from, count]) => (from ? 'if page_width >= ' + f(from) + ' { ' + count + ' }' : '{ ' + count + ' }')).join(' else ').replace(/^\{ (\d+) \}$/, '$1'))
    + '\n}' + '\npub const PHONE_' + constant(name) + ': usize = ' + phone + ';';
  return about('//') + String.raw`#![allow(dead_code)]
use gpui::Rgba;

const fn rgba(r: u8, g: u8, b: u8, a: f32) -> Rgba {
    Rgba { r: r as f32 / 255.0, g: g as f32 / 255.0, b: b as f32 / 255.0, a }
}

/// One layer of a shadow, as in CSS: blur is twice the standard deviation.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Shadow {
    pub x: f32,
    pub y: f32,
    pub blur: f32,
    pub spread: f32,
    pub inset: bool,
    pub colour: Rgba,
}

/// Letter spacing, word spacing and optical size are built into the font family.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct TypeStyle {
    pub family: &'static str,
    pub size: f32,
    pub line_height: f32,
    pub weight: f32,
    /// Digits of equal width: the font feature "tnum".
    pub tabular: bool,
}

` + ['#[derive(Clone, Copy, Debug)]\npub struct Theme {', fields(Object.keys(t.colours), 'Rgba'), Object.keys(t.shadows).map(n => '    pub shadow_' + snake(n) + ": &'static [Shadow],").join('\n'), '}'].join('\n')
    + '\n\n' + THEMES.map(theme).join('\n\n')
    + '\n\n/// Sizes in px. Width of a window up to PHONE_MAX: phone; up to NARROW_MAX: narrow; above: wide.\npub const PHONE_MAX: f32 = ' + f(t.breakpoints.phoneMax) + ';\npub const NARROW_MAX: f32 = ' + f(t.breakpoints.narrowMax) + ';'
    + '\n\n#[derive(Debug)]\npub struct Sizes {\n' + fields(Object.keys(t.sizes), 'f32') + '\n}\n\n' + LAYOUTS.map(l => layout('Sizes', l, t.sizes, f)).join('\n\n')
    + '\n\n#[derive(Debug)]\npub struct Types {\n' + fields(Object.keys(t.type), 'TypeStyle') + '\n}\n\n' + LAYOUTS.map(l => layout('Types', l, t.type, style)).join('\n\n')
    + '\n\npub mod effects {\n' + flat(t.effects, 'f32', f) + '\n}'
    + '\n\n/// Milliseconds.\npub mod durations {\n' + flat(t.durations, 'u64', String) + '\n}'
    + '\n\n/// Control points of cubic Bézier curves, as in CSS.\npub mod curves {\n' + flat(t.curves, '[f32; 4]', v => '[' + v.map(f).join(', ') + ']') + '\n}'
    + '\n\n/// Fading masks: position from 0 to 1, opacity.\npub mod gradients {\n' + flat(t.gradients, '&[(f32, f32)]', v => '&[' + v.map(s => '(' + f(s.at) + ', ' + f(s.alpha) + ')').join(', ') + ']') + '\n}'
    + '\n\n/// How many columns fit, by the width of the page (not of the window).\npub mod columns {\n'
    + indent('fn fitting(page_width: f32, least: f32) -> usize {\n    let sizes = &super::WIDE_SIZES;\n    let gap = sizes.grid_column_gap;\n    (((page_width - 2.0 * sizes.page_margin + gap) / (least + gap)) as usize).max(1)\n}\n' + Object.entries(t.columns).map(columns).join('\n')) + '\n}\n';
}
const indent = s => s.split('\n').map(l => (l ? '    ' + l : l)).join('\n');

export function texts(list, about) {
  const one = ({ name, key, forms, plural, names }) => {
    const id = snake(name);
    if (!names.length) return '/// ' + key + '\npub fn ' + id + "() -> &'static str {\n    " + quote(forms.other) + '\n}';
    const args = names.map(n => snake(n) + ': ' + (isNumber(n) ? 'u64' : '&str')).join(', ');
    const format = form => {
      const p = parts(form), used = p.filter(x => x.name);
      return 'format!(' + [quote(p.map(x => (x.name ? '{}' : x.text.replace(/[{}]/g, '$&$&'))).join('')), ...used.map(x => (isNumber(x.name) ? 'number(' + snake(x.name) + ')' : snake(x.name)))].join(', ') + ')';
    };
    const body = plural ? 'if n == 1 { ' + format(forms.one) + ' } else { ' + format(forms.other) + ' }' : format(forms.other);
    return '/// ' + key + '\npub fn ' + id + '(' + args + ') -> String {\n    ' + body + '\n}';
  };
  return about('//') + '#![allow(dead_code)]\n\n' + String.raw`/// 12345 as "12,345".
pub fn number(n: u64) -> String {
    let digits = n.to_string();
    let mut out = String::with_capacity(digits.len() + digits.len() / 3);
    for (i, digit) in digits.chars().enumerate() {
        if i > 0 && (digits.len() - i) % 3 == 0 {
            out.push(',');
        }
        out.push(digit);
    }
    out
}

` + list.map(one).join('\n\n') + '\n';
}

export function icons(list, about) {
  return about('//') + '#![allow(dead_code)]\n\n/// The paths of the icons inside the assets of the app. All are 24 x 24, except the wordmark.\n'
    + list.map(i => 'pub const ' + constant(i.name) + ': &str = "shared/icons/' + i.file + '";').join('\n')
    + '\n\npub const WORDMARK_RATIO: f32 = ' + (list.find(i => i.id === 'wordmark').width / list.find(i => i.id === 'wordmark').height).toFixed(4) + ';\n'
    + '\npub const ALL: &[&str] = &[' + list.map(i => constant(i.name)).join(', ') + '];\n';
}

export const module = about => about('//') + ['format', 'icons', 'texts', 'tokens'].map(name => '#[rustfmt::skip]\npub mod ' + name + ';\n').join('');
