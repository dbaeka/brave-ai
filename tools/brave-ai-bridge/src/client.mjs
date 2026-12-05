import net from 'node:net';
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';

export class BridgeError extends Error {
  constructor(code, message, options) {
    super(message, options);
    this.name = 'BridgeError';
    this.code = code;
  }
}

const MAX_FRAME = 65_536;
const encodeFrame = (value) => {
  const frame = Buffer.from(`${JSON.stringify(value)}\n`, 'utf8');
  if (frame.length > MAX_FRAME) throw new BridgeError('bad_request', 'Request exceeds the 65536-byte frame limit');
  return frame;
};

export async function discoverEndpoint({ file = process.env.BRAVE_AI_BRIDGE_FILE || path.join(os.homedir(), '.brave-ai', 'bridge.json') } = {}) {
  let stat;
  let raw;
  try {
    stat = await fs.stat(file);
    if (stat.uid !== process.getuid?.()) throw new BridgeError('unauthorized', `Bridge discovery file is not owned by this user: ${file}`);
    if ((stat.mode & 0o077) !== 0) throw new BridgeError('unauthorized', `Bridge discovery file permissions must be 0600 or stricter: ${file}`);
    raw = await fs.readFile(file, 'utf8');
  } catch (error) {
    if (error instanceof BridgeError) throw error;
    if (error.code === 'ENOENT') throw new BridgeError('not_found', `Brave AI bridge discovery file not found: ${file}; start Brave with the external-agent bridge enabled`);
    throw new BridgeError('failed', `Cannot read Brave AI bridge discovery file: ${error.message}`, { cause: error });
  }
  let endpoint;
  try { endpoint = JSON.parse(raw); } catch (error) { throw new BridgeError('bad_request', `Invalid bridge discovery file: ${error.message}`); }
  if (endpoint?.protocol !== 1 || typeof endpoint.socket !== 'string' || !path.isAbsolute(endpoint.socket) || !/^[a-f0-9]{64}$/.test(endpoint.secret) || !Number.isSafeInteger(endpoint.pid) || endpoint.pid < 1) {
    throw new BridgeError('bad_request', 'Invalid Brave AI bridge discovery file');
  }
  try { process.kill(endpoint.pid, 0); } catch (error) {
    if (error.code === 'ESRCH') throw new BridgeError('not_found', `Brave AI bridge is stale (browser process ${endpoint.pid} is not running)`);
    if (error.code !== 'EPERM') throw new BridgeError('failed', `Cannot verify Brave AI bridge process: ${error.message}`, { cause: error });
  }
  return endpoint;
}

export class BridgeClient {
  constructor(endpoint, { client = 'brave-ai-cli', session = null, timeout = 30_000, socketFactory = net.createConnection } = {}) {
    this.endpoint = endpoint;
    this.client = client;
    this.session = session;
    this.timeout = timeout;
    this.socketFactory = socketFactory;
    this.socket = null;
    this.buffer = Buffer.alloc(0);
    this.nextId = 1;
    this.pending = new Map();
    this.closed = false;
  }

  async connect() {
    if (this.socket) return;
    const socket = this.socketFactory(this.endpoint.socket);
    this.socket = socket;
    socket.on('data', (chunk) => this.#onData(chunk));
    socket.on('error', (error) => this.#failAll(new BridgeError('failed', `Brave AI bridge connection failed: ${error.message}`, { cause: error })));
    socket.on('close', () => {
      this.closed = true;
      this.#failAll(new BridgeError('failed', 'Brave AI bridge disconnected'));
    });
    await new Promise((resolve, reject) => {
      if (socket.readyState === 'open') return resolve();
      const onConnect = () => { cleanup(); resolve(); };
      const onError = (error) => { cleanup(); reject(new BridgeError('not_found', `Cannot connect to Brave AI bridge (stale endpoint or browser stopped): ${error.message}`, { cause: error })); };
      const cleanup = () => { socket.off('connect', onConnect); socket.off('error', onError); };
      socket.once('connect', onConnect);
      socket.once('error', onError);
    });
  }

  async hello() {
    await this.connect();
    const params = { protocol: [1], client: this.client, secret: this.endpoint.secret };
    if (this.session) params.session = this.session;
    let result;
    try { result = await this.request('hello', params); }
    catch (error) {
      if (!this.session || error.code !== 'session_not_found') throw error;
      this.session = null;
      result = await this.request('hello', { protocol: [1], client: this.client, secret: this.endpoint.secret });
    }
    this.session = result.session;
    return result;
  }

  request(method, params = {}, { timeout = this.timeout } = {}) {
    if (!this.socket || this.closed) return Promise.reject(new BridgeError('failed', 'Bridge client is not connected'));
    const id = this.nextId++;
    let frame;
    try { frame = encodeFrame({ id, method, params }); } catch (error) { return Promise.reject(error); }
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new BridgeError('failed', `Brave AI bridge request timed out: ${method}`));
      }, timeout);
      this.pending.set(id, { resolve, reject, timer });
      this.socket.write(frame, (error) => {
        if (!error) return;
        const pending = this.pending.get(id);
        if (!pending) return;
        this.pending.delete(id);
        clearTimeout(timer);
        reject(new BridgeError('failed', `Cannot write to Brave AI bridge: ${error.message}`, { cause: error }));
      });
    });
  }

  async call(method, params, options) { return this.request(method, params, options); }

  #onData(chunk) {
    this.buffer = Buffer.concat([this.buffer, chunk]);
    if (this.buffer.length > MAX_FRAME && this.buffer.indexOf(0x0a) === -1) {
      this.#failAll(new BridgeError('bad_request', 'Bridge response exceeds the 65536-byte frame limit'));
      this.socket.destroy();
      return;
    }
    let newline;
    while ((newline = this.buffer.indexOf(0x0a)) !== -1) {
      const line = this.buffer.subarray(0, newline);
      this.buffer = this.buffer.subarray(newline + 1);
      if (line.length + 1 > MAX_FRAME) {
        this.#failAll(new BridgeError('bad_request', 'Bridge response exceeds the 65536-byte frame limit'));
        this.socket.destroy();
        return;
      }
      let response;
      try { response = JSON.parse(line.toString('utf8')); }
      catch (error) {
        this.#failAll(new BridgeError('bad_request', `Invalid JSON from Brave AI bridge: ${error.message}`));
        this.socket.destroy();
        return;
      }
      const pending = this.pending.get(response.id);
      if (!pending) continue;
      this.pending.delete(response.id);
      clearTimeout(pending.timer);
      if (response.error) pending.reject(new BridgeError(response.error.code || 'failed', response.error.message || 'Brave AI bridge request failed'));
      else if (Object.hasOwn(response, 'result')) pending.resolve(response.result);
      else pending.reject(new BridgeError('bad_request', 'Malformed response from Brave AI bridge'));
    }
    if (this.buffer.length > MAX_FRAME) {
      this.#failAll(new BridgeError('bad_request', 'Bridge response exceeds the 65536-byte frame limit'));
      this.socket.destroy();
    }
  }

  #failAll(error) {
    for (const pending of this.pending.values()) { clearTimeout(pending.timer); pending.reject(error); }
    this.pending.clear();
  }

  close() {
    this.closed = true;
    this.socket?.end();
  }
}
