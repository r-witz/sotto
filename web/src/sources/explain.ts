// Why signing in did not work, in words that help.
//
// A browser does not tell a page why a server could not be reached: no network, a wrong address, a certificate that is not trusted and a server that lets
// no other website in all look the same. The service worker finds out a little more, because it may ask any server as long as it does not read the answer.
import { Problem, Source } from 'sotto';
import { sourceName } from '$/app/names';
import * as text from '$/shared/texts';
import { short } from './places';

export type Field = 'address' | 'user' | 'password';

/** How long the service worker may look for a server, in ms. */
const PATIENCE = 4000;
/** Browsers let a page with https speak to this computer without it. */
const HERE = /^(localhost|127\.[\d.]+|\[::1\])(:|\/|$)/;

/** Whether anything answers there. False also if there is no service worker to ask. */
function answers(url: string): Promise<boolean> {
  return new Promise((done) => {
    setTimeout(() => done(false), PATIENCE);
    const { port1, port2 } = new MessageChannel();
    port1.onmessage = ({ data }) => done(data as boolean);
    void navigator.serviceWorker?.ready.then(({ active }) => active?.postMessage(url, [port2]));
  });
}

/** Whether the page may read what it answers. Then it only has trouble of its own, such as a proxy whose server is not running. */
const letsIn = (url: string, type: Source): Promise<boolean> =>
  fetch(url.replace(/\/*$/, type === Source.JELLYFIN ? '/System/Ping' : type === Source.HIFI ? '/' : '/rest/ping'), { cache: 'no-store', signal: AbortSignal.timeout(PATIENCE) }).then(() => true, () => false);

async function unreachable(type: Source, address: string): Promise<string> {
  if (!navigator.onLine) return text.problemNoConnection;
  if (type === Source.PLEX) return text.problemServerGone(sourceName(type));
  const scheme = /^https?:/.exec(address)?.[0], host = short(address), port = type === Source.JELLYFIN ? ':8096' : type === Source.HIFI ? ':8000' : ':4533';
  // The same addresses that the backend tries.
  const tried = scheme ? [scheme + '//' + host] : ['https://' + host, 'http://' + host, ...(/:\d+/.test(host) ? [] : ['http://' + host.replace(/\/|$/, port + '$&')])];
  const there = tried[(await Promise.all(tried.map(answers))).indexOf(true)];
  if (there) return (await letsIn(there, type)) ? text.problemServerGone(sourceName(type)) : text.webServerRefuses;
  if (location.protocol === 'https:' && scheme !== 'https:' && !HERE.test(host)) return text.webOnlyHttps;
  return scheme === 'https:' ? text.webNoAnswer : text.problemServerGone(sourceName(type));
}

export async function explain(problem: Problem, type: Source, address: string): Promise<{ says: string; field: Field }> {
  switch (problem) {
    case Problem.SIGN_IN: return { says: type === Source.HIFI ? text.problemWrongKey : text.problemWrongPassword, field: 'password' };
    case Problem.NOT_ALLOWED: return { says: text.signInRefused, field: 'password' };
    case Problem.NO_CONNECTION: return { says: await unreachable(type, address), field: 'address' };
    case Problem.NOT_SUPPORTED: return { says: text.signInQuickConnectOff, field: 'address' };
    case Problem.NOT_FOUND: case Problem.SERVER: case Problem.BAD_ARGUMENT: return { says: text.problemNoServerThere, field: 'address' };
    default: return { says: text.problemSomethingWrong, field: 'address' };
  }
}
