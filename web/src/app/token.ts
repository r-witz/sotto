/** The value of a name in shared/tokens.css, for what is drawn or moved by a script. */
export const token = (name: string): string => getComputedStyle(document.documentElement).getPropertyValue(name);
