#!/usr/bin/env node
// Drives examples/crdt_review in a real browser: one rich text the user edits, an agent editing a
// fork of it, and the review that shows what the agent changed. The example logs
// `review agent <bytes> <hash>` for the agent's own replica, `review open <changes>` when the review
// starts, and `review original <changes> <bytes> <hash>` after every accept or reject; this script
// opens the review, accepts every change, and waits for the original to hash like the agent's copy.
//
// How it presses the buttons: each one carries a shortcut, so the review opens with Alt+R and every
// change is accepted with Alt+Shift+A, wherever the focus is. Alt rather than Ctrl, which the browser
// keeps for itself (Ctrl+R reloads the page before the app ever sees the key).
//
// It never clicks into the text editor: a focused editor keeps every Alt+letter for itself, the way
// macOS Option types a character, so the shortcut would never reach a button. The canvas is focused
// as an element, which is enough for the browser to deliver the keys, and nothing else.
//
// usage: node tests/web/crdt_review.mjs <page-url> <chromium-executable>
import { chromium } from 'playwright-core';

const usage = `usage: node tests/web/crdt_review.mjs <page-url> <chromium-executable>

  node tests/web/crdt_review.mjs http://127.0.0.1:8080/crdt_review.html \\
      ~/.cache/ms-playwright/chromium-1254/chrome-linux64/chrome`;

const [url, executablePath] = process.argv.slice(2);
if (!url || !executablePath) {
  console.error(usage);
  process.exit(2);
}

const READY = 'review ready';
const AGENT = /^review agent (\d+) ([0-9a-f]{16})$/;
const OPEN = /^review open (\d+)$/;
const ORIGINAL = /^review original (\d+) (\d+) ([0-9a-f]{16})$/;
const START_WAIT_MS = 20000;
const SETTLED_MS = 1000; // how long the app must have been up: the service worker reloads the page once
const ACTION_WAIT_MS = 8000;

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
let page;
let browser;

const lastOf = (pattern) => {
  for (let i = lines.length - 1; i >= 0; i--) {
    const found = pattern.exec(lines[i].text);
    if (found) return found;
  }
  return null;
};

async function fail(reason) {
  console.error(`FAIL: ${reason}`);
  if (lines.length > 0) {
    console.error('last lines from the page:');
    for (const { text } of lines.slice(-12)) console.error(`  ${text}`);
  }
  await browser?.close().catch(() => {});
  process.exit(1);
}

try {
  browser = await chromium.launch({
    executablePath,
    args: ['--use-angle=swiftshader', '--enable-unsafe-swiftshader'],
  });
  page = await browser.newPage({ viewport: { width: 900, height: 600 } });
  page.on('console', (message) => lines.push({ text: message.text().trimEnd(), at: Date.now() }));
  page.on('pageerror', (error) => lines.push({ text: `page error: ${error.message}`, at: Date.now() }));

  await page.goto(url, { waitUntil: 'load', timeout: START_WAIT_MS });
  await page.waitForSelector('#canvas', { timeout: START_WAIT_MS });
  // The canvas element takes focus, not the text editor: an editor with focus keeps Alt+letter to
  // itself, so a click into it would swallow every shortcut this script presses.
  await page.evaluate(() => document.getElementById('canvas')?.focus());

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

  const agent = lastOf(AGENT);
  if (agent === null) {
    await fail('the example logged no "review agent" line: the agent never edited its fork');
  }
  const agentBytes = Number(agent[1]);
  const agentHash = agent[2];
  console.log(`ok: the agent's copy holds ${agentBytes} bytes, ${agentHash}`);

  // Alt, not Ctrl: the browser keeps Ctrl+R (reload), Ctrl+N, Ctrl+P and the rest for itself.
  await page.keyboard.press('Alt+r');
  const opened = await until(() => lastOf(OPEN), ACTION_WAIT_MS);
  if (opened === null) {
    await fail(`the review did not open within ${ACTION_WAIT_MS} ms (no "review open" line)`);
  }
  const changes = Number(opened[1]);
  if (changes !== 3) {
    await fail(`the review lists ${changes} changes, expected 3 (an insertion, a deletion, a bold)`);
  }
  console.log(`ok: the review shows ${changes} changes`);

  // The review page is built on the next frame: its buttons exist a moment after the log line, and a
  // shortcut pressed before that reaches no widget.
  await sleep(200);

  await page.keyboard.press('Alt+Shift+A');
  const settled = await until(() => {
    const line = lastOf(ORIGINAL);
    return line !== null && Number(line[1]) === 0 ? line : null;
  }, ACTION_WAIT_MS);
  if (settled === null) {
    await fail(`the review did not settle within ${ACTION_WAIT_MS} ms (no "review original 0" line)`);
  }
  const [, , bytes, hash] = settled;
  if (Number(bytes) !== agentBytes || hash !== agentHash) {
    await fail(
      `the original holds ${bytes} bytes, ${hash} once every change is accepted, ` +
        `and the agent's copy ${agentBytes} bytes, ${agentHash}: the two must agree`,
    );
  }
  console.log(`ok: the original took every change (${bytes} bytes, ${hash})`);

  console.log('PASS: the agent\'s edits were reviewed and accepted into the original');
  await browser.close();
  process.exit(0);
} catch (error) {
  await fail(error.message);
}
