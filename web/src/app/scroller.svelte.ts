// A part of the window that scrolls: where it is, and how to move it.
import { pageBottom, topBar } from '$/shared/tokens';
import { layout } from './layout.svelte';

/** What lies over it at the top and at the bottom, in px. Something that was scrolled into view is clear of that. */
type Covered = () => [above: number, below: number];

export class Scroller {
  readonly covered: Covered;
  top = $state.raw(0);
  width = $state.raw(0);
  height = $state.raw(0);
  /** The height of the whole page. When it changes, things may have moved. */
  content = $state.raw(0);
  /** The scroll bar is being dragged. Covers that are not in memory wait until the hand is still. */
  hurried = $state.raw(false);
  /** Tells what a long list shows at a height of the page, for the scroll bar. */
  name = $state.raw<((y: number) => string) | null>(null);
  #element: HTMLElement | undefined;

  constructor(covered: Covered) { this.covered = covered; }

  attach = (element: HTMLElement): (() => void) => {
    this.#element = element;
    const measure = () => { this.width = element.clientWidth; this.height = element.clientHeight; };
    measure();
    const sizes = new ResizeObserver(measure);
    sizes.observe(element);
    element.addEventListener('scroll', this.read, { passive: true });
    return () => { sizes.disconnect(); element.removeEventListener('scroll', this.read); };
  };

  /** Where it is now. The browser tells it only with the next picture. */
  read = (): number => (this.top = this.#element?.scrollTop ?? 0);

  /** For the element that holds the page. */
  attachContent = (element: HTMLElement): (() => void) => {
    const sizes = new ResizeObserver(() => { this.content = element.offsetHeight; });
    sizes.observe(element);
    return () => sizes.disconnect();
  };

  /** How far it can be scrolled. */
  get most(): number {
    void this.content;
    return this.#element ? this.#element.scrollHeight - this.height : 0;
  }

  /** Scrolls there at once. Long lists are drawn at the new place in the same step. */
  to(top: number): void {
    if (this.#element) this.#element.scrollTop = top;
    this.top = this.#element?.scrollTop ?? top;
  }

  /** Goes there smoothly. */
  glide(top: number): void { this.#element?.scrollTo({ top, behavior: layout.reducedMotion ? 'auto' : 'smooth' }); }

  /** Scrolls as little as is needed to see something. */
  reveal(top: number, height: number): void {
    const [above, below] = this.covered();
    if (top - above < this.top) this.to(top - above);
    else if (top + height + below > this.top + this.height) this.to(top + height + below - this.height);
  }

  /** Unless somebody types, or something on the page has the focus already. */
  focus(): void {
    if (document.activeElement?.matches('input') || this.#element?.contains(document.activeElement)) return;
    const title = this.#element?.querySelector('h1'); // so that a screen reader begins with it
    if (title) title.tabIndex = -1;
    (title ?? this.#element)?.focus({ preventScroll: true });
  }

  /** Where an element is in the whole page. */
  offsetOf(element: Element): number {
    return element.getBoundingClientRect().top - this.#element!.getBoundingClientRect().top + this.#element!.scrollTop;
  }
}

/** That of the page. It stays while pages come and go. */
export const scroller = new Scroller(() => [layout.phone ? topBar : 16, layout.size(pageBottom)]);
