#!/usr/bin/env node
// Drives examples/crdt_markdown in a real browser: one Markdown source, two peers in one window,
// each its own CRDT document, wired through the y-protocols sync. The example logs every source
// change as `md <A|B> <bytes> <hash of the text>`; this script types on one replica and reads
// the line the other replica prints, then types on both at once and waits for them to agree.
//
// How it finds the editors: the window splits into two halves, each a title over a mono source
// editor (the upper canvas) and a read-only preview (the lower one). A click in the upper part of a
// half lands in that peer's source, so no focus-ring walking is needed.
//
// usage: node tests/web/crdt_markdown.mjs <page-url> <chromium-executable>
import { chromium } from 'playwright-core';

const usage = `usage: node tests/web/crdt_markdown.mjs <page-url> <chromium-executable>

  node tests/web/crdt_markdown.mjs http://127.0.0.1:8080/crdt_markdown.html \\
      ~/.cache/ms-playwright/chromium-1254/chrome-linux64/chrome`;

const [url, executablePath] = process.argv.slice(2);
if (!url || !executablePath) {
  console.error(usage);
  process.exit(2);
}

const READY = 'md ready';
const CHANGE = /^md (A|B) (\d+) ([0-9a-f]{16})$/;
// `peers <A|B> <count> <name>@<block>:<byte>...`: the carets this peer sees, one entry per peer.
const PEERS = /^peers (A|B) (\d+)((?: \S+@\d+:\d+)*)$/;
const START_WAIT_MS = 20000;
const SETTLED_MS = 1000; // how long the app must have been up: the service worker reloads the page once
const CONVERGE_WAIT_MS = 8000;
const TYPING_GAP_MS = 120;

// Upper canvas of each half, well below the title and above the preview.
const SOURCE = { A: { x: 264, y: 140 }, B: { x: 864, y: 140 } };

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

async function until(check, timeoutMs) {
  const deadline = Date.now() + timeoutMs;
  for (;;) {
    const found = check();
    if (found != null) return found;
    if (Date.now() > deadline) return null;
    await sleep(50);
  }
}

const lines = []; // { text, at }: every console line, in order
const changes = []; // { peer, bytes, hash }: the change lines, in order
const peerMarks = []; // { peer, marks: [{ name, block, byte }] }: the presence lines, in order
let page;
let browser;
let cdp;

const lastOf = (peer) => changes.filter((change) => change.peer === peer).at(-1);
const linesSince = (mark, peer) => changes.slice(mark).filter((change) => change.peer === peer).length;

// The two peers agree when their last logged lines carry the same text, which the byte count and
// the hash pin down without sending the text itself.
function agreeing(minBytes) {
  const a = lastOf('A');
  const b = lastOf('B');
  if (!a || !b || a.bytes <= minBytes) return null;
  return a.bytes === b.bytes && a.hash === b.hash ? a : null;
}

async function fail(reason) {
  console.error(`FAIL: ${reason}`);
  if (lines.length > 0) {
    console.error('last lines from the page:');
    for (const { text } of lines.slice(-12)) console.error(`  ${text}`);
  }
  await browser?.close().catch(() => {});
  process.exit(1);
}

// A click gives the canvas the keyboard and the editor a caret. focus() covers a browser that does
// not hand the canvas the keyboard on a click.
async function clickAt(field) {
  await page.locator('#canvas').click({ position: field });
  if ((await page.evaluate(() => document.activeElement?.id)) !== 'canvas') {
    await page.evaluate(() => document.getElementById('canvas')?.focus());
  }
  await sleep(150);
}

// ASCII characters reach SDL through keypress, which Playwright's typing produces. A non-ASCII
// character does not: the browser sends beforeinput/textInput for it, never keypress, and the SDL
// emscripten backend listens for keypress only. A CDP char event does produce one, with the UTF-16
// code unit as charCode, so the emoji arrives as a lone surrogate and SDL turns it into U+FFFD on
// both peers -- which is fine, the check is that the two agree, not which bytes they hold.
async function typeText(text) {
  for (const character of text) {
    if (character === '\n') {
      await page.keyboard.press('Enter');
    } else if (character.codePointAt(0) < 0x80) {
      await page.keyboard.type(character);
    } else {
      await cdp.send('Input.dispatchKeyEvent', {
        type: 'char',
        text: character,
        unmodifiedText: character,
        key: character,
      });
    }
    await sleep(TYPING_GAP_MS);
  }
}

try {
  browser = await chromium.launch({
    executablePath,
    args: ['--use-angle=swiftshader', '--enable-unsafe-swiftshader'],
  });
  page = await browser.newPage({ viewport: { width: 1200, height: 700 } });
  cdp = await page.context().newCDPSession(page);
  page.on('console', (message) => {
    const text = message.text().trimEnd();
    lines.push({ text, at: Date.now() });
    const change = CHANGE.exec(text);
    if (change) {
      const [, peer, bytes, hash] = change;
      changes.push({ peer, bytes: Number(bytes), hash });
    }
    const presence = PEERS.exec(text);
    if (presence) {
      const [, peer, , entries] = presence;
      const marks = entries
        .trim()
        .split(' ')
        .filter((entry) => entry !== '')
        .map((entry) => {
          const [name, at] = entry.split('@');
          const [block, byte] = at.split(':').map(Number);
          return { name, block, byte };
        });
      peerMarks.push({ peer, marks });
    }
  });
  page.on('pageerror', (error) => lines.push({ text: `page error: ${error.message}`, at: Date.now() }));

  await page.goto(url, { waitUntil: 'load', timeout: START_WAIT_MS });
  await page.waitForSelector('#canvas', { timeout: START_WAIT_MS });

  // The page loads coi-serviceworker.js, which installs the COOP/COEP headers the threaded build
  // needs and reloads the page once; a ready line that has stood for a second means that is over.
  const running = await until(() => {
    const ready = lines.filter((line) => line.text === READY).at(-1);
    return ready && Date.now() - ready.at > SETTLED_MS ? ready.at : null;
  }, START_WAIT_MS);
  if (running === null) {
    await fail(`the app did not start within ${START_WAIT_MS} ms (no "${READY}" line)`);
  }
  console.log('ok: the app is up');

  // A has typed the sample after binding, and B got it through the sync session.
  const sample = await until(() => agreeing(0), CONVERGE_WAIT_MS);
  if (sample === null) {
    await fail(`the first source lines did not agree after ${CONVERGE_WAIT_MS} ms`);
  }
  console.log(`ok: B has A's sample (${sample.bytes} bytes, ${sample.hash})`);

  await clickAt(SOURCE.A);
  await page.keyboard.press('Control+End');
  await sleep(150);
  await typeText('\nHello é😀');
  const typed = await until(() => agreeing(sample.bytes), CONVERGE_WAIT_MS);
  if (typed === null) {
    await fail(`A's edit did not reach B within ${CONVERGE_WAIT_MS} ms`);
  }
  console.log(`ok: B followed A to ${typed.bytes} bytes, ${typed.hash}`);

  // Fast enough that a keystroke can arrive from the other side while this side is still typing.
  const mark = changes.length;
  const steps = [
    ['B', 'b'],
    ['A', 'a'],
    ['B', '1'],
    ['A', '1'],
  ];
  for (const [peer, character] of steps) {
    await clickAt(SOURCE[peer]);
    await typeText(character);
  }

  const settled = await until(() => {
    if (linesSince(mark, 'A') < steps.length || linesSince(mark, 'B') < steps.length) return null;
    return agreeing(typed.bytes);
  }, CONVERGE_WAIT_MS);
  if (settled === null) {
    await fail(
      `the two replicas did not agree within ${CONVERGE_WAIT_MS} ms after typing on both ` +
        `(${linesSince(mark, 'A')} A lines and ${linesSince(mark, 'B')} B lines since the start)`,
    );
  }

  console.log(`ok: both typed, and both ended on ${settled.bytes} bytes, ${settled.hash}`);

  // Presence: each editor publishes its caret, and each peer logs where it sees the other. Move B's
  // caret to the end and type there: A's next line must carry B at that caret, not at the top.
  const seenPeerLines = peerMarks.filter((line) => line.peer === 'A').length;
  await clickAt(SOURCE.B);
  await page.keyboard.press('Control+End');
  await sleep(150);
  await typeText('Z');
  const followed = await until(() => {
    const seen = peerMarks.filter((line) => line.peer === 'A').slice(seenPeerLines);
    return (
      seen.find((line) =>
        line.marks.some((mark) => mark.name === 'B' && (mark.block > 0 || mark.byte > 0)),
      ) ?? null
    );
  }, CONVERGE_WAIT_MS);
  if (followed === null) {
    await fail(`A did not log B's caret at its new position within ${CONVERGE_WAIT_MS} ms`);
  }
  const followedMark = followed.marks.find((mark) => mark.name === 'B');
  console.log(`ok: A sees B's caret at ${followedMark.block}:${followedMark.byte}`);

  console.log('PASS: each replica followed the other through the sync session');
  await browser.close();
  process.exit(0);
} catch (error) {
  await fail(error.message);
}
