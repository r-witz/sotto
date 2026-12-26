// Writes the shared files of the mobile app (Flutter). Only dart:ui is needed.
import { LAYOUTS, MORE_CONTRAST, THEMES, isNumber, parts } from './read.mjs';

const quote = s => "'" + s.replace(/\\/g, '\\\\').replace(/'/g, "\\'").replace(/\$/g, '\\$').replace(/\n/g, '\\n') + "'";
const hex = c => 'Color(0x' + [Math.round(c.a * 255), c.r, c.g, c.b].map(v => v.toString(16).padStart(2, '0')).join('').toUpperCase() + ')';
const colour = c => (c.a === 1 ? hex(c) : 'Color.from(alpha: ' + c.a + ', red: ' + part(c.r) + ', green: ' + part(c.g) + ', blue: ' + part(c.b) + ')');
const part = v => (v % 255 ? v + ' / 255' : String(v / 255));
const title = s => s[0].toUpperCase() + s.slice(1);

export function tokens(t, about) {
  const shadow = s => 'Shade(' + colour(s.colour) + ', ' + [s.x, s.y, s.blur, s.spread].join(', ') + (s.inset ? ', inset: true' : '') + ')';
  const style = s => 'TypeStyle(' + s.size + ', ' + s.line + ', ' + s.weight + (s.tracking ? ', letterSpacing: ' + +(s.tracking * s.size).toFixed(4) : '') + (s.word ? ', wordSpacing: ' + +(s.word * s.size).toFixed(4) : '') + (s.digits ? ', tabular: true' : '') + ')';
  const palette = (name, theme, instead) => '  static const ' + name + ' = Palette._(\n' + Object.keys(t.colours).map(k => '    ' + k + ': ' + colour(t.colours[instead[k] ?? k][theme]) + ',').join('\n') + '\n'
    + Object.entries(t.shadows).map(([k, v]) => '    shadow' + title(k) + ': [' + v[theme].map(shadow).join(', ') + '],').join('\n') + '\n  );';
  const fields = (list, type, prefix = '') => Object.keys(list).map(k => '  final ' + type + ' ' + (prefix ? prefix + title(k) : k) + ';').join('\n');
  const required = (list, prefix = '') => Object.keys(list).map(k => 'required this.' + (prefix ? prefix + title(k) : k)).join(', ');
  const flat = (name, list, type, value) => 'abstract final class ' + name + ' {\n' + Object.entries(list).map(([k, v]) => '  static const ' + type + ' ' + k + ' = ' + value(v) + ';').join('\n') + '\n}';
  const byLayout = (name, type, list, value) => 'final class ' + name + ' {\n  const ' + name + '._({' + required(list) + '});\n' + fields(list, type) + '\n\n'
    + LAYOUTS.map(l => '  static const ' + l + ' = ' + name + '._(\n' + Object.entries(list).map(([k, v]) => '    ' + k + ': ' + value(v[l]) + ',').join('\n') + '\n  );').join('\n') + '\n}';
  const columns = ([k, { phone, desktop }]) => '  static int ' + k + '(double pageWidth, {required bool phone}) => phone ? ' + phone + ' : ' + (desktop.least ? '_fitting(pageWidth, ' + desktop.least + ')' : desktop.map(([from, count]) => (from ? 'pageWidth >= ' + from + ' ? ' + count + ' : ' : String(count))).join('')) + ';';
  return about('//') + `import 'dart:ui';

/// A window up to phoneMax wide has the phone layout, up to narrowMax the narrow one, above that the wide one.
const double phoneMax = ${t.breakpoints.phoneMax};
const double narrowMax = ${t.breakpoints.narrowMax};

/// One layer of a shadow, as in CSS: the sigma of the blur is blur / 2.
final class Shade {
  const Shade(this.color, this.dx, this.dy, this.blur, this.spread, {this.inset = false});
  final Color color;
  final double dx, dy, blur, spread;
  final bool inset;
}

/// Size and line height in px, spacing in px, tabular: digits of equal width (the font feature tnum).
final class TypeStyle {
  const TypeStyle(this.size, this.lineHeight, this.weight, {this.letterSpacing = 0, this.wordSpacing = 0, this.tabular = false});
  final double size, lineHeight, weight, letterSpacing, wordSpacing;
  final bool tabular;
}

`
    + 'final class Palette {\n  const Palette._({' + required(t.colours) + ', ' + required(t.shadows, 'shadow') + '});\n' + fields(t.colours, 'Color') + '\n' + fields(t.shadows, 'List<Shade>', 'shadow') + '\n\n'
    + THEMES.map(n => palette(n, n, {}) + '\n\n  /// [' + n + '] for those who ask the system for more contrast.\n' + palette(n + 'Contrast', n, MORE_CONTRAST)).join('\n\n') + '\n}\n\n'
    + byLayout('Sizes', 'double', t.sizes, String) + '\n\n' + byLayout('Types', 'TypeStyle', t.type, style) + '\n\n'
    + flat('Effects', t.effects, 'double', String) + '\n\n' + flat('Times', t.durations, 'Duration', v => 'Duration(milliseconds: ' + v + ')') + '\n\n'
    + '/// Control points of cubic Bézier curves, as in CSS.\n' + flat('Curve4', t.curves, 'List<double>', v => '[' + v.join(', ') + ']') + '\n\n'
    + '/// Fading masks: position from 0 to 1, opacity.\n' + flat('Fades', t.gradients, 'List<(double, double)>', v => '[' + v.map(s => '(' + s.at + ', ' + s.alpha + ')').join(', ') + ']') + '\n\n'
    + '/// How many columns fit, by the width of the page (not of the window). phone: the window has the phone layout.\nabstract final class Columns {\n  static int _fitting(double pageWidth, double least) {\n    final gap = Sizes.wide.gridColumnGap;\n    final count = (pageWidth - 2 * Sizes.wide.pageMargin + gap) ~/ (least + gap);\n    return count < 1 ? 1 : count;\n  }\n\n'
    + Object.entries(t.columns).map(columns).join('\n') + '\n}\n';
}

export function texts(list, about) {
  const template = form => "'" + parts(form).map((p, i, all) => {
    if (!p.name) return quote(p.text).slice(1, -1);
    if (isNumber(p.name)) return '${number(' + p.name + ')}';
    return /^\w/.test(all[i + 1]?.text ?? '') ? '${' + p.name + '}' : '$' + p.name;
  }).join('') + "'";
  const one = ({ name, forms, plural, names }) => {
    if (!names.length) return '  static const ' + name + ' = ' + quote(forms.other) + ';';
    const args = names.map(n => (isNumber(n) ? 'int ' : 'String ') + n).join(', ');
    return '  static String ' + name + '(' + args + ') => ' + (plural ? 'n == 1 ? ' + template(forms.one) + ' : ' : '') + template(forms.other) + ';';
  };
  return about('//') + 'abstract final class Texts {\n  /// 12345 as "12,345".\n  static String number(int n) => n.toString().replaceAllMapped(RegExp(r\'\\B(?=(\\d{3})+$)\'), (_) => \',\');\n\n' + list.map(one).join('\n') + '\n}\n';
}

export function icons(list, about) {
  const layer = l => "IconLayer('" + l.path + "'" + (l.fill ? '' : ', fill: false') + (l.strokeWidth ? ', strokeWidth: ' + +l.strokeWidth.toFixed(3) : '') + (l.evenOdd ? ', evenOdd: true' : '') + (l.opacity < 1 ? ', opacity: ' + l.opacity : '') + ')';
  return about('//') + `/// One layer of an icon. path has only absolute M, L, C and Z commands, with single spaces between all parts.
/// Strokes have round ends and corners. A layer can be filled and stroked.
final class IconLayer {
  const IconLayer(this.path, {this.fill = true, this.strokeWidth = 0, this.evenOdd = false, this.opacity = 1});
  final String path;
  final bool fill, evenOdd;
  final double strokeWidth, opacity;
}

final class IconShape {
  const IconShape(this.layers, {this.width = 24, this.height = 24});
  final List<IconLayer> layers;
  final double width, height;
}

abstract final class SottoIcons {
` + list.map(i => '  static const ' + i.name + ' = IconShape([' + i.layers.map(layer).join(', ') + ']' + (i.width === 24 && i.height === 24 ? '' : ', width: ' + i.width + ', height: ' + i.height) + ');').join('\n') + '\n\n  static const all = {' + list.map(i => "'" + i.id + "': " + i.name).join(', ') + '};\n}\n';
}
