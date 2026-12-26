// Writes the shared files of the web app (Svelte 5, Vite).
import { MORE_CONTRAST, THEMES, isNumber, kebab, parts } from './read.mjs';

const px = n => (n === 0 ? '0' : String(+n.toFixed(4)).replace(/^(-?)0\./, '$1.') + 'px');
const short = n => String(+n.toFixed(4)).replace(/^(-?)0\./, '$1.');
const css = c => (c.a === 1 ? '#' + [c.r, c.g, c.b].map(v => v.toString(16).padStart(2, '0')).join('') : 'rgb(' + c.r + ' ' + c.g + ' ' + c.b + ' / ' + short(c.a) + ')');
const shadow = list => (list.length ? list.map(s => (s.inset ? 'inset ' : '') + [s.x, s.y, s.blur, s.spread].map(px).join(' ') + ' ' + css(s.colour)).join(', ') : 'none');
const js = s => "'" + s.replace(/\\/g, '\\\\').replace(/'/g, "\\'").replace(/\n/g, '\\n') + "'";

export function tokens(t, about) {
  const theme = name => [
    ...Object.entries(t.colours).map(([k, v]) => '--' + kebab(k) + ': ' + css(v[name]) + ';'),
    ...Object.entries(t.shadows).map(([k, v]) => '--shadow-' + kebab(k) + ': ' + shadow(v[name]) + ';'),
    '--ink: ' + [t.colours.text[name].r, t.colours.text[name].g, t.colours.text[name].b].join(' ') + ';',
    'color-scheme: ' + name + ';',
  ];
  const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
  const type = (k, s) => ['--type-' + kebab(k) + ': ' + s.weight + ' ' + px(s.size) + '/' + px(s.line) + ' var(--font);', '--tracking-' + kebab(k) + ': ' + (s.tracking ? short(s.tracking) + 'em' : '0') + ';', ...(s.word ? ['--words-' + kebab(k) + ': ' + short(s.word) + 'em;'] : [])];
  const sizes = (layout, base) => [
    ...Object.entries(t.sizes).filter(([, v]) => !base || !same(v[layout], v[base])).map(([k, v]) => '--' + kebab(k) + ': ' + (/(Ratio|Inset|Rise)$/.test(k) && v[layout] < 3 ? short(v[layout]) : px(v[layout])) + ';'),
    ...Object.entries(t.type).filter(([, v]) => !base || !same(v[layout], v[base])).flatMap(([k, v]) => type(k, v[layout])),
  ];
  const block = (selector, lines, indent = '') => indent + selector + ' {\n' + lines.map(l => indent + '  ' + l).join('\n') + '\n' + indent + '}\n';
  const [dark, light] = THEMES.map(theme);
  const contrast = name => Object.entries(MORE_CONTRAST).map(([k, instead]) => '--' + kebab(k) + ': ' + css(t.colours[instead][name]) + ';');
  const both = [
    '--font: "Inter", system-ui, sans-serif;',
    '--a: var(--neutral-fill);', '--at: var(--neutral-fill);', '--tt: var(--neutral-fill);', '--ona: var(--neutral-on-fill);',
    ...Object.entries(t.durations).map(([k, v]) => '--time-' + kebab(k) + ': ' + v + 'ms;'),
    ...Object.entries(t.curves).map(([k, v]) => '--curve-' + kebab(k) + ': cubic-bezier(' + v.map(short).join(', ') + ');'),
    ...Object.entries(t.gradients).map(([k, v]) => '--mask-' + kebab(k) + ': linear-gradient(' + v.map(s => 'rgb(0 0 0 / ' + short(s.alpha) + ') ' + short(s.at * 100) + '%').join(', ') + ');'),
    ...Object.entries(t.effects).filter(([k]) => !/Blur$/.test(k)).map(([k, v]) => '--' + kebab(k) + ': ' + short(v) + ';'),
    ...Object.entries(t.effects).filter(([k]) => /Blur$/.test(k)).map(([k, v]) => '--' + kebab(k) + ': ' + px(v) + ';'),
  ];
  const all = [...dark, ...both, ...sizes('wide')], names = all.map(l => l.split(':')[0]);
  const clash = names.find((n, i) => names.indexOf(n) !== i);
  if (clash) throw new Error('two tokens become ' + clash + ' in CSS');
  return about('/*', ' */') + block(':root', all)
    + block(':root[data-theme="light"]', light)
    + '@media (prefers-contrast: more) {\n' + block(':root', contrast('dark'), '  ') + block(':root[data-theme="light"]', contrast('light'), '  ') + '}\n'
    + '@media (max-width: ' + t.breakpoints.narrowMax + 'px) {\n' + block(':root', sizes('narrow', 'wide'), '  ') + '}\n'
    + '@media (max-width: ' + t.breakpoints.phoneMax + 'px) {\n' + block(':root', sizes('phone', 'narrow'), '  ') + '}\n';
}

// Numbers that scripts need. Only what an app imports ends up in its bundle.
export function numbers(t, about) {
  const same = v => v.phone === v.narrow && v.narrow === v.wide;
  return about('//')
    + Object.entries(t.breakpoints).map(([k, v]) => 'export const ' + k + ' = ' + v + ';').join('\n') + '\n\n'
    + '// Fading masks: position from 0 to 1, opacity.\n' + Object.entries(t.gradients).map(([k, v]) => 'export const ' + k + 'Mask = ' + JSON.stringify(v.map(s => [s.at, s.alpha])) + ';').join('\n') + '\n\n'
    + '// Milliseconds.\n' + Object.entries(t.durations).map(([k, v]) => 'export const ' + k + 'Time = ' + v + ';').join('\n') + '\n\n'
    + '// Sizes in px: one number, or [phone, narrow, wide].\n' + Object.entries(t.sizes).map(([k, v]) => 'export const ' + k + ' = ' + (same(v) ? v.wide : JSON.stringify([v.phone, v.narrow, v.wide])) + ';').join('\n') + '\n\n'
    + '// Columns by the width of the page (not of the window): [from this width, columns], or the least width of a column.\n'
    + Object.entries(t.columns).map(([k, v]) => 'export const ' + k + 'Columns: Columns = ' + JSON.stringify({ phone: v.phone, ...(v.desktop.least ? { least: v.desktop.least } : { steps: v.desktop }) }) + ';').join('\n')
    + '\nexport type Columns = { phone: number; least?: number; steps?: number[][] };\n';
}

export function texts(list, about) {
  const template = form => '`' + parts(form).map(p => (p.name ? '\${' + (isNumber(p.name) ? 'number(' + p.name + ')' : p.name) + '}' : p.text.replace(/[\\`$]/g, '\\$&'))).join('') + '`';
  const one = ({ name, forms, plural, names }) => {
    if (!names.length) return 'export const ' + name + ' = ' + js(forms.other) + ';';
    const args = names.map(n => n + ': ' + (isNumber(n) ? 'number' : 'string')).join(', ');
    return 'export const ' + name + ' = (' + args + ') => ' + (plural ? 'n === 1 ? ' + template(forms.one) + ' : ' : '') + template(forms.other) + ';';
  };
  return about('//') + "// 12345 as '12,345'.\nexport const number = (n: number) => String(n).replace(/\\B(?=(\\d{3})+$)/g, ',');\n\n" + list.map(one).join('\n') + '\n';
}

export function sprite(list, about) {
  const inner = svg => svg.replace(/^<svg[^>]*>|<\/svg>$/g, '');
  return about('<!--', ' -->') + '<svg xmlns="http://www.w3.org/2000/svg">' + list.map(i => '<symbol id="i-' + i.id + '" viewBox="0 0 ' + i.width + ' ' + i.height + '">' + inner(i.svg) + '</symbol>').join('') + '</svg>\n';
}

export const icons = (list, about) => about('//') + 'export type IconName =\n' + list.map(i => "  | '" + i.id + "'").join('\n') + ';\n';
