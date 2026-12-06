#!/usr/bin/env node
import fs from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { BridgeClient, BridgeError, discoverEndpoint } from '../src/client.mjs';
import { SessionStore } from '../src/session-store.mjs';
import { runScript } from '../src/run.mjs';
import { waitForUser } from '../src/wait.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const packageInfo = JSON.parse(await fs.readFile(path.join(root, 'package.json'), 'utf8'));
const clientName = process.env.BRAVE_AI_CLIENT || 'brave-ai-cli';

function flags(args, allowed, required = allowed) {
  const values = {};
  for (let i = 0; i < args.length; i++) {
    const flag = args[i];
    if (!flag.startsWith('--') || !allowed.includes(flag.slice(2))) throw new Error(`Unknown flag: ${flag}`);
    const name = flag.slice(2);
    if (Object.hasOwn(values, name)) throw new Error(`Duplicate flag: ${flag}`);
    if (i + 1 >= args.length || args[i + 1].startsWith('--')) throw new Error(`Missing value for ${flag}`);
    values[name] = args[++i];
  }
  for (const name of required) if (!Object.hasOwn(values, name)) throw new Error(`Missing required flag: --${name}`);
  return values;
}

// The bridge takes integers; flags arrive as strings.
function integers(values, names) {
  for (const name of names) {
    if (!Object.hasOwn(values, name)) continue;
    if (!/^\d{1,9}$/.test(values[name])) throw new Error(`--${name} must be a non-negative integer`);
    values[name] = Number(values[name]);
  }
  return values;
}

async function createConnectedClient() {
  const store = new SessionStore();
  const session = await store.load(clientName);
  const endpoint = await discoverEndpoint();
  const client = new BridgeClient(endpoint, { client: clientName, session });
  try {
    const hello = await client.hello();
    await store.save(clientName, hello.session);
    return { client, store, hello };
  } catch (error) { client.close(); throw error; }
}

async function main(args) {
  const command = args.shift();
  if (!command) throw new Error('Usage: brave-ai <hello|space|tab|observe|read|navigate|move|click|type|scroll|screenshot|action|handover|wait|status|finish|session|run|skill|version>');
  if (command === 'skill') {
    if (args.length) throw new Error(`Unknown argument: ${args[0]}`);
    process.stdout.write(await fs.readFile(path.join(root, 'guide/GUIDE.md'), 'utf8'));
    return;
  }
  if (command === 'version') {
    if (args.length) throw new Error(`Unknown argument: ${args[0]}`);
    print({ name: packageInfo.name, version: packageInfo.version });
    return;
  }
  if (command === 'run') {
    let source;
    if (args[0] === '-e') {
      if (args.length !== 2) throw new Error('Usage: brave-ai run -e <script>');
      source = args[1];
    } else {
      if (args.length) throw new Error(`Unknown argument: ${args[0]}`);
      source = await readStdin();
    }
    const { client } = await createConnectedClient();
    try { print(await runScript(source, client)); } finally { client.close(); }
    return;
  }

  let parsed;
  let operation;
  if (command === 'hello') {
    if (args.length) throw new Error(`Unknown argument: ${args[0]}`);
  } else if (command === 'space') {
    operation = args.shift();
    if (operation !== 'create') throw new Error(`Unknown space command: ${operation ?? ''}`);
    parsed = flags(args, ['name', 'origin', 'profile'], ['name', 'origin']);
    // A named profile is its own isolated, persistent browser session; omit it
    // for the default AI browsing profile.
    if (Object.hasOwn(parsed, 'profile') && !/^[a-z0-9][a-z0-9-]{0,23}$/.test(parsed.profile)) {
      throw new Error('--profile must be 1-24 characters of a-z, 0-9 and -');
    }
  } else if (command === 'tab') {
    operation = args.shift();
    if (operation !== 'create') throw new Error(`Unknown tab command: ${operation ?? ''}`);
    parsed = integers(flags(args, ['task']), ['task']);
  } else if (command === 'observe' || command === 'read' || command === 'status' || command === 'finish') {
    parsed = integers(flags(args, command === 'observe' || command === 'read' ? ['task', 'tab'] : ['task']), ['task', 'tab']);
  } else if (command === 'handover') {
    // --wait SECONDS keeps the connection open until the user hands the space
    // back (or the time is up).
    parsed = integers(flags(args, ['task', 'reason', 'wait'], ['task', 'reason']), ['task', 'wait']);
  } else if (command === 'wait') {
    parsed = integers(flags(args, ['task', 'timeout'], ['task']), ['task', 'timeout']);
  } else if (command === 'action') parsed = integers(flags(args, ['task', 'summary']), ['task']);
  else if (command === 'navigate') parsed = integers(flags(args, ['task', 'tab', 'url']), ['task', 'tab']);
  else if (command === 'move' || command === 'click') parsed = integers(flags(args, ['task', 'tab', 'x', 'y']), ['task', 'tab', 'x', 'y']);
  else if (command === 'type') {
    // --enter true presses Enter after the text.
    parsed = integers(flags(args, ['task', 'tab', 'x', 'y', 'text', 'enter'], ['task', 'tab', 'x', 'y', 'text']), ['task', 'tab', 'x', 'y']);
    if (parsed.enter !== undefined && parsed.enter !== 'true' && parsed.enter !== 'false') throw new Error('--enter must be true or false');
  } else if (command === 'scroll') {
    parsed = integers(flags(args, ['task', 'tab', 'x', 'y', 'direction', 'distance']), ['task', 'tab', 'x', 'y', 'distance']);
    if (!['up', 'down', 'left', 'right'].includes(parsed.direction)) throw new Error('--direction must be up, down, left or right');
  } else if (command === 'screenshot') {
    // Prints the path of the PNG the browser saved (in ~/.brave-ai/shots, which
    // keeps the newest 20); --out FILE copies it there (mode 0600).
    parsed = integers(flags(args, ['task', 'tab', 'width', 'out'], ['task', 'tab']), ['task', 'tab', 'width']);
  } else if (command === 'session') {
    operation = args.shift();
    if (operation !== 'close' || args.length) throw new Error(`Unknown session command: ${operation ?? ''}`);
  } else throw new Error(`Unknown command: ${command}`);

  const { client, store, hello } = await createConnectedClient();
  try {
    let result;
    if (command === 'hello') result = hello;
    else if (command === 'space') result = await client.call('space.create', parsed, { timeout: 70_000 });
    else if (command === 'tab') result = await client.call('space.createTab', { task_id: parsed.task });
    else if (command === 'observe' || command === 'read' || command === 'status' || command === 'finish') {
      const method = { observe: 'space.observe', read: 'space.read', status: 'space.status', finish: 'space.finish' }[command];
      const tabbed = command === 'observe' || command === 'read';
      result = await client.call(method, tabbed ? { task_id: parsed.task, tab_id: parsed.tab } : { task_id: parsed.task }, { timeout: 60_000 });
    } else if (command === 'handover') {
      result = await client.call('space.handover', { task_id: parsed.task, reason: parsed.reason });
      if (parsed.wait) result = await waitForUser(client, parsed.task, { timeoutMs: parsed.wait * 1000 });
    } else if (command === 'wait') {
      result = await waitForUser(client, parsed.task, { timeoutMs: (parsed.timeout ?? 600) * 1000 });
    } else if (command === 'action') result = await client.call('space.setAction', { task_id: parsed.task, summary: parsed.summary });
    else if (command === 'navigate') result = await client.call('space.navigate', { task_id: parsed.task, tab_id: parsed.tab, url: parsed.url }, { timeout: 60_000 });
    else if (command === 'move' || command === 'click') {
      result = await client.call(command === 'move' ? 'space.moveMouse' : 'space.click', { task_id: parsed.task, tab_id: parsed.tab, x: parsed.x, y: parsed.y }, { timeout: 60_000 });
    } else if (command === 'type') {
      result = await client.call('space.type', { task_id: parsed.task, tab_id: parsed.tab, x: parsed.x, y: parsed.y, text: parsed.text, enter: parsed.enter === 'true' }, { timeout: 60_000 });
    } else if (command === 'scroll') {
      result = await client.call('space.scroll', { task_id: parsed.task, tab_id: parsed.tab, x: parsed.x, y: parsed.y, direction: parsed.direction, distance: parsed.distance }, { timeout: 60_000 });
    } else if (command === 'screenshot') {
      result = await client.call('space.screenshot', parsed.width === undefined ? { task_id: parsed.task, tab_id: parsed.tab } : { task_id: parsed.task, tab_id: parsed.tab, width: parsed.width }, { timeout: 60_000 });
      if (parsed.out) {
        // The browser keeps only its newest few pictures; --out keeps one.
        await fs.copyFile(result.path, parsed.out);
        await fs.chmod(parsed.out, 0o600);
        result = { ...result, path: path.resolve(parsed.out) };
      }
    } else {
      result = await client.call('session.close', {});
      await store.clear(clientName);
    }
    print(result);
  } finally { client.close(); }
}

function print(value) { process.stdout.write(`${JSON.stringify(value ?? {})}\n`); }
function readStdin() { return new Promise((resolve, reject) => { let source = ''; process.stdin.setEncoding('utf8'); process.stdin.on('data', (chunk) => { source += chunk; }); process.stdin.on('end', () => resolve(source)); process.stdin.on('error', reject); }); }

try { await main(process.argv.slice(2)); }
catch (error) {
  const message = error instanceof BridgeError ? error.message : error.message || String(error);
  process.stderr.write(`${message.replace(/[\r\n]+/g, ' ')}\n`);
  process.exitCode = 1;
}
