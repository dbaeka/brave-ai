import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import net from 'node:net';
import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { BridgeClient, BridgeError, discoverEndpoint } from '../src/client.mjs';
import { SessionStore } from '../src/session-store.mjs';
import { runScript } from '../src/run.mjs';

const secret = 'a'.repeat(64);
const session = 'b'.repeat(32);
const cli = fileURLToPath(new URL('../bin/brave-ai.mjs', import.meta.url));

async function fixture(handler = async (req) => defaultResult(req)) {
  const dir = await fs.mkdtemp(path.join(os.tmpdir(), 'brave-ai-test-'));
  const socketPath = path.join(dir, 'bridge.sock');
  const requests = [];
  const sockets = new Set();
  let server;
  const srv = net.createServer((socket) => {
    sockets.add(socket);
    socket.on('close', () => sockets.delete(socket));
    let buffer = '';
    socket.on('data', async (chunk) => {
      buffer += chunk.toString();
      for (;;) {
        const end = buffer.indexOf('\n');
        if (end < 0) break;
        const req = JSON.parse(buffer.slice(0, end));
        buffer = buffer.slice(end + 1);
        requests.push(req);
        try {
          const reply = await handler(req, socket, requests);
          if (reply !== null) socket.write(`${JSON.stringify({ id: req.id, ...reply })}\n`);
        } catch (error) { socket.write(`${JSON.stringify({ id: req.id, error: { code: error.code || 'failed', message: error.message } })}\n`); }
      }
    });
  });
  await new Promise((resolve) => srv.listen(socketPath, resolve));
  server = srv;
  const endpoint = { protocol: 1, socket: socketPath, secret, pid: process.pid, browser: 'Brave' };
  const discovery = path.join(dir, 'bridge.json');
  await fs.writeFile(discovery, JSON.stringify(endpoint), { mode: 0o600 });
  return {
    dir, discovery, endpoint, requests,
    async close() { for (const socket of sockets) socket.destroy(); await new Promise((resolve) => server.close(resolve)); await fs.rm(dir, { recursive: true, force: true }); },
  };
}
function defaultResult(req) {
  if (req.method === 'hello') return { result: { protocol: 1, browser_version: 'test', session, resumed: Boolean(req.params.session) } };
  if (['session.close', 'space.setAction', 'space.finish', 'space.navigate', 'space.moveMouse', 'space.click', 'space.type', 'space.scroll'].includes(req.method)) return { result: {} };
  // The browser saves the picture itself and returns the path.
  if (req.method === 'space.screenshot') return { result: { path: process.env.FAKE_SHOT, bytes: 8, untrusted: ['file'] } };
  if (req.method === 'space.create') return { result: { task_id: 'task-1' } };
  if (req.method === 'space.createTab') return { result: { tab_id: 7 } };
  if (req.method === 'space.observe') return { result: { url: 'https://example.com/', title: 'Example' } };
  if (req.method === 'space.status') return { result: { state: 'agent', tabs: [7], action: '' } };
  return { error: { code: 'unknown_method', message: 'Unknown method' } };
}
async function connected(f, options = {}) {
  const client = new BridgeClient(f.endpoint, options);
  const hello = await client.hello();
  return { client, hello };
}
function runCli(args, env = {}) {
  return new Promise((resolve) => {
    const child = spawn(process.execPath, [cli, ...args], { env: { ...process.env, ...env }, stdio: ['ignore', 'pipe', 'pipe'] });
    let stdout = ''; let stderr = '';
    child.stdout.setEncoding('utf8').on('data', (x) => { stdout += x; });
    child.stderr.setEncoding('utf8').on('data', (x) => { stderr += x; });
    child.on('close', (code) => resolve({ code, stdout, stderr }));
  });
}

test('discovery reports missing, insecure, and dead endpoints', async () => {
  const dir = await fs.mkdtemp(path.join(os.tmpdir(), 'brave-ai-discovery-'));
  await assert.rejects(discoverEndpoint({ file: path.join(dir, 'missing') }), /discovery file not found/);
  const unsafe = path.join(dir, 'unsafe.json');
  await fs.writeFile(unsafe, '{}', { mode: 0o644 });
  await assert.rejects(discoverEndpoint({ file: unsafe }), /permissions must be 0600/);
  const stale = path.join(dir, 'stale.json');
  await fs.writeFile(stale, JSON.stringify({ protocol: 1, socket: path.join(dir, 'none.sock'), secret, pid: 2147483647 }), { mode: 0o600 });
  await assert.rejects(discoverEndpoint({ file: stale }), /stale/);
  await fs.rm(dir, { recursive: true, force: true });
});

test('discovery reports connect refused without attempting browser startup', async () => {
  const dir = await fs.mkdtemp(path.join(os.tmpdir(), 'brave-ai-refused-'));
  const endpoint = { protocol: 1, socket: path.join(dir, 'absent.sock'), secret, pid: process.pid };
  const client = new BridgeClient(endpoint);
  await assert.rejects(client.connect(), /Cannot connect.*stale endpoint/);
  await fs.rm(dir, { recursive: true, force: true });
});

test('hello sends the secret but never exposes it in CLI output', async () => {
  const f = await fixture();
  try {
    const result = await runCli(['hello'], { BRAVE_AI_BRIDGE_FILE: f.discovery, HOME: f.dir });
    assert.equal(result.code, 0, result.stderr);
    assert.equal(JSON.parse(result.stdout).protocol, 1);
    assert.ok(!result.stdout.includes(secret));
    assert.ok(!result.stderr.includes(secret));
    assert.equal(f.requests[0].params.secret, secret);
  } finally { await f.close(); }
});

test('session resumes after disconnect and session_not_found retries without session', async () => {
  const f = await fixture();
  try {
    const first = await connected(f);
    first.client.close();
    const next = await connected(f, { session: first.hello.session });
    assert.equal(next.hello.resumed, true);
    next.client.close();
    let firstSessionHello = true;
    const retry = await fixture((req) => {
      if (req.method === 'hello' && req.params.session && firstSessionHello) {
        firstSessionHello = false;
        return { error: { code: 'session_not_found', message: 'expired' } };
      }
      return { result: defaultResult(req).result };
    });
    try {
      const c = new BridgeClient(retry.endpoint, { session });
      await c.hello();
      assert.equal(retry.requests.length, 2);
      assert.equal(retry.requests[0].params.session, session);
      assert.equal(Object.hasOwn(retry.requests[1].params, 'session'), false);
      c.close();
    } finally { await retry.close(); }
  } finally { await f.close(); }
});

test('client enforces outgoing and incoming frame caps', async () => {
  const f = await fixture();
  try {
    const { client } = await connected(f);
    await assert.rejects(client.call('space.create', { name: 'x'.repeat(70_000), origin: 'https://example.com' }), /65536-byte/);
    client.close();
  } finally { await f.close(); }
  const huge = await fixture((req, socket) => {
    if (req.method === 'hello') return { result: { protocol: 1, session, resumed: false } };
    socket.write(JSON.stringify({ id: req.id, result: { payload: 'x'.repeat(65_540) } }) + '\n');
    return null;
  });
  try {
    const { client } = await connected(huge);
    await assert.rejects(client.call('space.status', {}), /65536-byte/);
    client.close();
  } finally { await huge.close(); }
});

test('request timeout and consent_timeout retain protocol error codes', async () => {
  const f = await fixture(async (req) => {
    if (req.method === 'space.create') return { error: { code: 'consent_timeout', message: 'Consent expired' } };
    if (req.method === 'space.status') return null;
    return { result: defaultResult(req).result };
  });
  try {
    const { client } = await connected(f, { timeout: 20 });
    await assert.rejects(client.call('space.create', {}, { timeout: 70_000 }), (error) => error instanceof BridgeError && error.code === 'consent_timeout');
    await assert.rejects(client.call('space.status', {}), (error) => error instanceof BridgeError && error.code === 'failed' && /timed out/.test(error.message));
    client.close();
  } finally { await f.close(); }
});

test('CLI rejects unknown flags with nonzero status and human stderr', async () => {
  const f = await fixture();
  try {
    const result = await runCli(['action', '--task', 'task-1', '--wat', 'no'], { BRAVE_AI_BRIDGE_FILE: f.discovery, HOME: f.dir });
    assert.equal(result.code, 1);
    assert.match(result.stderr, /Unknown flag: --wat/);
    assert.equal(result.stdout, '');
  } finally { await f.close(); }
});

test('CLI sends ids and coordinates as integers, not strings', async () => {
  const f = await fixture();
  const env = { BRAVE_AI_BRIDGE_FILE: f.discovery, HOME: f.dir };
  try {
    for (const args of [
      ['observe', '--task', '5', '--tab', '9'],
      ['navigate', '--task', '5', '--tab', '9', '--url', 'https://example.com/a'],
      ['move', '--task', '5', '--tab', '9', '--x', '10', '--y', '20'],
      ['click', '--task', '5', '--tab', '9', '--x', '10', '--y', '20'],
    ]) {
      const result = await runCli(args, env);
      assert.equal(result.code, 0, `${args[0]}: ${result.stderr}`);
    }
    const sent = Object.fromEntries(f.requests.filter((r) => r.method !== 'hello').map((r) => [r.method, r.params]));
    assert.deepEqual(sent['space.observe'], { task_id: 5, tab_id: 9 });
    assert.deepEqual(sent['space.navigate'], { task_id: 5, tab_id: 9, url: 'https://example.com/a' });
    assert.deepEqual(sent['space.moveMouse'], { task_id: 5, tab_id: 9, x: 10, y: 20 });
    assert.deepEqual(sent['space.click'], { task_id: 5, tab_id: 9, x: 10, y: 20 });
    const bad = await runCli(['click', '--task', 'five', '--tab', '9', '--x', '1', '--y', '2'], env);
    assert.equal(bad.code, 1);
    assert.match(bad.stderr, /--task must be a non-negative integer/);
  } finally { await f.close(); }
});

test('type, scroll and screenshot send typed params and validate flags', async () => {
  const f = await fixture();
  const env = { BRAVE_AI_BRIDGE_FILE: f.discovery, HOME: f.dir };
  try {
    const out = path.join(f.dir, 'shot.png');
    process.env.FAKE_SHOT = path.join(f.dir, 'server-shot.png');
    await fs.writeFile(process.env.FAKE_SHOT, 'fake-png');
    for (const args of [
      ['type', '--task', '5', '--tab', '9', '--x', '10', '--y', '20', '--text', 'hello world', '--enter', 'true'],
      ['scroll', '--task', '5', '--tab', '9', '--x', '10', '--y', '20', '--direction', 'down', '--distance', '600'],
      ['screenshot', '--task', '5', '--tab', '9', '--width', '800', '--out', out],
    ]) {
      const result = await runCli(args, env);
      assert.equal(result.code, 0, `${args[0]}: ${result.stderr}`);
    }
    const sent = Object.fromEntries(f.requests.filter((r) => r.method !== 'hello').map((r) => [r.method, r.params]));
    assert.deepEqual(sent['space.type'], { task_id: 5, tab_id: 9, x: 10, y: 20, text: 'hello world', enter: true });
    assert.deepEqual(sent['space.scroll'], { task_id: 5, tab_id: 9, x: 10, y: 20, direction: 'down', distance: 600 });
    assert.deepEqual(sent['space.screenshot'], { task_id: 5, tab_id: 9, width: 800 });
    assert.equal((await fs.readFile(out)).toString(), 'fake-png');
    assert.equal((await fs.stat(out)).mode & 0o777, 0o600);
    const badDirection = await runCli(['scroll', '--task', '5', '--tab', '9', '--x', '1', '--y', '2', '--direction', 'sideways', '--distance', '5'], env);
    assert.equal(badDirection.code, 1);
    assert.match(badDirection.stderr, /--direction must be up, down, left or right/);
    const badEnter = await runCli(['type', '--task', '5', '--tab', '9', '--x', '1', '--y', '2', '--text', 'a', '--enter', 'yes'], env);
    assert.equal(badEnter.code, 1);
    assert.match(badEnter.stderr, /--enter must be true or false/);
  } finally { await f.close(); }
});

test('space create sends the profile only when given, and rejects bad names', async () => {
  const f = await fixture();
  const env = { BRAVE_AI_BRIDGE_FILE: f.discovery, HOME: f.dir };
  try {
    assert.equal((await runCli(['space', 'create', '--name', 'A', '--origin', 'https://example.com'], env)).code, 0);
    assert.equal((await runCli(['space', 'create', '--name', 'B', '--origin', 'https://example.com', '--profile', 'work'], env)).code, 0);
    const created = f.requests.filter((r) => r.method === 'space.create').map((r) => r.params);
    assert.deepEqual(created[0], { name: 'A', origin: 'https://example.com' });
    assert.deepEqual(created[1], { name: 'B', origin: 'https://example.com', profile: 'work' });
    const bad = await runCli(['space', 'create', '--name', 'C', '--origin', 'https://example.com', '--profile', 'Not Valid'], env);
    assert.equal(bad.code, 1);
    assert.match(bad.stderr, /--profile must be/);
    assert.equal(f.requests.filter((r) => r.method === 'space.create').length, 2);
  } finally { await f.close(); }
});

test('run mode offers multi-step API over one connection', async () => {
  const f = await fixture();
  try {
    const { client } = await connected(f);
    const value = await runScript("const space = await brave.createSpace({name:'Research', origin:'https://example.com'}); const tab = await space.createTab(); const observed = await space.observe(tab); await space.setAction('Reading'); const status = await space.status(); await space.finish(); return {taskId:space.taskId, tab, observed, status};", client);
    assert.deepEqual(value, { taskId: 'task-1', tab: 7, observed: { url: 'https://example.com/', title: 'Example' }, status: { state: 'agent', tabs: [7], action: '' } });
    assert.equal(f.requests.filter((request) => request.method === 'hello').length, 1);
    client.close();
  } finally { await f.close(); }
});

test('read sends integer ids and returns the page text and links', async () => {
  const page = { text: 'Chats\nTrip', links: [{ text: 'Trip', href: 'https://a.test/c/1' }], untrusted: ['text', 'links'] };
  const f = await fixture(async (req) => (req.method === 'space.read' ? { result: page } : defaultResult(req)));
  try {
    const result = await runCli(['read', '--task', '5', '--tab', '9'], { BRAVE_AI_BRIDGE_FILE: f.discovery, HOME: f.dir });
    assert.equal(result.code, 0, result.stderr);
    assert.deepEqual(JSON.parse(result.stdout), page);
    assert.deepEqual(f.requests.find((r) => r.method === 'space.read').params, { task_id: 5, tab_id: 9 });
  } finally { await f.close(); }
});

test('handover asks the user, and --wait returns once the agent has control again', async () => {
  let polls = 0;
  const f = await fixture(async (req) => {
    if (req.method === 'space.handover') return { result: {} };
    if (req.method === 'space.status') {
      polls += 1;
      return { result: { state: polls < 3 ? 'user' : 'agent', tabs: [7], action: '', attention: polls < 3 ? 'Log in' : '' } };
    }
    return defaultResult(req);
  });
  try {
    const result = await runCli(['handover', '--task', '5', '--reason', 'Log in', '--wait', '30'], { BRAVE_AI_BRIDGE_FILE: f.discovery, HOME: f.dir });
    assert.equal(result.code, 0, result.stderr);
    assert.equal(JSON.parse(result.stdout).state, 'agent');
    assert.deepEqual(f.requests.find((r) => r.method === 'space.handover').params, { task_id: 5, reason: 'Log in' });
    assert.ok(polls >= 3, 'it keeps polling while the user has the space');
    const missing = await runCli(['handover', '--task', '5'], { BRAVE_AI_BRIDGE_FILE: f.discovery, HOME: f.dir });
    assert.equal(missing.code, 1);
    assert.match(missing.stderr, /Missing required flag: --reason/);
  } finally { await f.close(); }
});

test('wait stops at the timeout and says so; a stopped task ends the wait too', async () => {
  const f = await fixture(async (req) => (req.method === 'space.status'
    ? { result: { state: 'user', tabs: [7], action: '', attention: 'Log in' } }
    : defaultResult(req)));
  try {
    const { client } = await connected(f);
    const { waitForUser } = await import('../src/wait.mjs');
    const status = await waitForUser(client, 5, { timeoutMs: 30, intervalMs: 5 });
    assert.equal(status.timed_out, true);
    assert.equal(status.state, 'user');
    client.close();
  } finally { await f.close(); }
  const stopped = await fixture(async (req) => (req.method === 'space.status'
    ? { result: { state: 'stopped', tabs: [], action: '', attention: '' } }
    : defaultResult(req)));
  try {
    const { client } = await connected(stopped);
    const { waitForUser } = await import('../src/wait.mjs');
    assert.equal((await waitForUser(client, 5, { timeoutMs: 5000 })).state, 'stopped');
    client.close();
  } finally { await stopped.close(); }
});

test('run mode can read, hand over, wait and attach to an existing space', async () => {
  const f = await fixture(async (req) => {
    if (req.method === 'space.read') return { result: { text: 'Hi', links: [], untrusted: ['text', 'links'] } };
    if (req.method === 'space.handover') return { result: {} };
    return defaultResult(req);
  });
  try {
    const { client } = await connected(f);
    const value = await runScript("const space = brave.attach(5); await space.handover('Log in'); const back = await space.waitForUser({timeoutMs: 1000, intervalMs: 1}); return {back, page: await space.read(7)};", client);
    assert.equal(value.back.state, 'agent');
    assert.equal(value.page.text, 'Hi');
    assert.deepEqual(f.requests.find((r) => r.method === 'space.read').params, { task_id: 5, tab_id: 7 });
    client.close();
  } finally { await f.close(); }
});

test('session store persists only restrictive session/client data', async () => {
  const dir = await fs.mkdtemp(path.join(os.tmpdir(), 'brave-ai-store-'));
  const store = new SessionStore({ directory: dir });
  try {
    await store.save('test client', session);
    assert.equal(await store.load('test client'), session);
    const stat = await fs.stat(store.fileFor('test client'));
    assert.equal(stat.mode & 0o777, 0o600);
    assert.deepEqual(JSON.parse(await fs.readFile(store.fileFor('test client'), 'utf8')), { session, client: 'test client' });
  } finally { await fs.rm(dir, { recursive: true, force: true }); }
});
