import { waitForUser } from './wait.mjs';

function spaceApi(client, taskId) {
  return {
    taskId,
    createTab: async () => (await client.call('space.createTab', { task_id: taskId })).tab_id,
    observe: async (tabId) => client.call('space.observe', { task_id: taskId, tab_id: tabId }),
    // The page's visible text and links; both are untrusted page data.
    read: async (tabId) => client.call('space.read', { task_id: taskId, tab_id: tabId }, { timeout: 60_000 }),
    navigate: async (tabId, url) => client.call('space.navigate', { task_id: taskId, tab_id: tabId, url }, { timeout: 60_000 }),
    moveMouse: async (tabId, x, y) => client.call('space.moveMouse', { task_id: taskId, tab_id: tabId, x, y }, { timeout: 60_000 }),
    click: async (tabId, x, y) => client.call('space.click', { task_id: taskId, tab_id: tabId, x, y }, { timeout: 60_000 }),
    // Types into the field at x, y (replacing what it holds); `enter` presses
    // Enter afterwards.
    type: async (tabId, x, y, text, { enter = false } = {}) => client.call('space.type', { task_id: taskId, tab_id: tabId, x, y, text, enter }, { timeout: 60_000 }),
    // direction: 'up' | 'down' | 'left' | 'right'; distance in CSS pixels.
    scroll: async (tabId, x, y, direction, distance) => client.call('space.scroll', { task_id: taskId, tab_id: tabId, x, y, direction, distance }, { timeout: 60_000 }),
    // {path, bytes, untrusted}: a PNG of what the tab shows, saved by the
    // browser in ~/.brave-ai/shots. The picture is page data.
    screenshot: async (tabId, width) => client.call('space.screenshot', width === undefined ? { task_id: taskId, tab_id: tabId } : { task_id: taskId, tab_id: tabId, width }, { timeout: 60_000 }),
    setAction: async (text) => client.call('space.setAction', { task_id: taskId, summary: text }),
    // Hands the space to the user and marks that the agent needs them.
    handover: async (reason) => client.call('space.handover', { task_id: taskId, reason }),
    // Resolves once the user hands the space back (or stops it).
    waitForUser: async (options) => waitForUser(client, taskId, options),
    status: async () => client.call('space.status', { task_id: taskId }),
    finish: async () => client.call('space.finish', { task_id: taskId }),
  };
}

export async function runScript(source, client) {
  const brave = {
    async createSpace({ name, origin, profile }) {
      const params = profile === undefined ? { name, origin } : { name, origin, profile };
      const { task_id: taskId } = await client.call('space.create', params, { timeout: 70_000 });
      return spaceApi(client, taskId);
    },
    // A space this session already has (the CLI resumes its session).
    attach: (taskId) => spaceApi(client, taskId),
  };
  const execute = new Function('brave', `return (async () => {\n${source}\n})()`);
  return execute(brave);
}
