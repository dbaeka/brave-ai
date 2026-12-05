import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';

const validClient = (client) => /^[A-Za-z0-9._ -]{1,64}$/.test(client);

export class SessionStore {
  constructor({ directory = path.join(os.homedir(), '.brave-ai') } = {}) { this.directory = directory; }

  fileFor(client) {
    if (!validClient(client)) throw new Error('Invalid client name for session store');
    return path.join(this.directory, `session-${client}.json`);
  }

  async load(client) {
    const file = this.fileFor(client);
    try {
      const stat = await fs.stat(file);
      if (stat.uid !== process.getuid?.() || (stat.mode & 0o077) !== 0) throw new Error(`Insecure Brave AI session file permissions: ${file}`);
      const data = JSON.parse(await fs.readFile(file, 'utf8'));
      return data?.client === client && typeof data.session === 'string' && /^[a-f0-9]{32}$/.test(data.session) ? data.session : null;
    } catch (error) {
      if (error.code === 'ENOENT') return null;
      throw error;
    }
  }

  async save(client, session) {
    const file = this.fileFor(client);
    await fs.mkdir(this.directory, { recursive: true, mode: 0o700 });
    await fs.chmod(this.directory, 0o700);
    const dirStat = await fs.stat(this.directory);
    if (dirStat.uid !== process.getuid?.() || (dirStat.mode & 0o077) !== 0) throw new Error(`Insecure Brave AI session directory: ${this.directory}`);
    const temp = `${file}.${process.pid}.${Math.random().toString(16).slice(2)}.tmp`;
    try {
      await fs.writeFile(temp, `${JSON.stringify({ session, client })}\n`, { mode: 0o600, flag: 'wx' });
      await fs.rename(temp, file);
      await fs.chmod(file, 0o600);
    } finally { await fs.rm(temp, { force: true }); }
  }

  async clear(client) { await fs.rm(this.fileFor(client), { force: true }); }
}
