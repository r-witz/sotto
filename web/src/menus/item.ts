// The menu of something in a list of several kinds.
import { Kind } from 'sotto';
import type { Item } from '$/backend/items';
import { openPlaylistMenu, openThingMenu } from './album';

export function openItemMenu({ clientX: x, clientY: y }: MouseEvent, { kind, id, title, detail, cover, playlist }: Item): void {
  void (playlist ? openPlaylistMenu({ x, y }, playlist) : openThingMenu({ x, y }, { kind, id, name: title }, { cover, title, detail, round: kind === Kind.ARTIST }));
}
