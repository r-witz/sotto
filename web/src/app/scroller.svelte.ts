// The part of the window that scrolls. There is one, and it stays while pages come and go.
import { pageBottom, topBar } from '$/shared/tokens';
import { layout } from './layout.svelte';

/** Room above something that was scrolled into view, in px. */
const EDGE = 16;

class Scroller {
  top = $state.raw(0);
  width = $state.raw(0);
  height = $state.raw(0);
  /** The height of the whole page. When it changes, things may have moved. */
  content = $state.raw(0);
  #element: HTMLElement | undefined;

  attach = (element: HTMLElement): (() => void) => {
    this.#element = element;
    const measure = () => { this.width = element.clientWidth; this.height = element.clientHeight; };
    const read = () => { this.top = element.scrollTop; };
    measure();
    const sizes = new ResizeObserver(measure);
    sizes.observe(element);
    element.addEventListener('scroll', read, { passive: true });
    return () => { sizes.disconnect(); element.removeEventListener('scroll', read); };
  };

  /** For the element that holds the page. */
  attachContent = (element: HTMLElement): (() => void) => {
    const sizes = new ResizeObserver(() => { this.content = element.offsetHeight; });
    sizes.observe(element);
    return () => sizes.disconnect();
  };

  /** Scrolls there at once. Long lists are drawn at the new place in the same step. */
  to(top: number): void {
    if (this.#element) this.#element.scrollTop = top;
    this.top = this.#element?.scrollTop ?? top;
  }

  /** Scrolls as little as is needed to see something, clear of what lies over the page at the top and at the bottom. */
  reveal(top: number, height: number): void {
    const above = layout.phone ? topBar : EDGE, below = layout.size(pageBottom);
    if (top - above < this.top) this.to(top - above);
    else if (top + height + below > this.top + this.height) this.to(top + height + below - this.height);
  }

  focus(): void { this.#element?.focus({ preventScroll: true }); }

  /** Where an element is in the whole page. */
  offsetOf(element: Element): number {
    return element.getBoundingClientRect().top - this.#element!.getBoundingClientRect().top + this.#element!.scrollTop;
  }
}

export const scroller = new Scroller();
