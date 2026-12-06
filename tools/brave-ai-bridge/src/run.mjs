export async function runScript(source, client) {
  const brave = {
    async createSpace({ name, origin, profile }) {
      const params = profile === undefined ? { name, origin } : { name, origin, profile };
      const { task_id: taskId } = await client.call('space.create', params, { timeout: 70_000 });
      return {
        taskId,
        createTab: async () => (await client.call('space.createTab', { task_id: taskId })).tab_id,
        observe: async (tabId) => client.call('space.observe', { task_id: taskId, tab_id: tabId }),
        navigate: async (tabId, url) => client.call('space.navigate', { task_id: taskId, tab_id: tabId, url }, { timeout: 60_000 }),
        moveMouse: async (tabId, x, y) => client.call('space.moveMouse', { task_id: taskId, tab_id: tabId, x, y }, { timeout: 60_000 }),
        click: async (tabId, x, y) => client.call('space.click', { task_id: taskId, tab_id: tabId, x, y }, { timeout: 60_000 }),
        setAction: async (text) => client.call('space.setAction', { task_id: taskId, summary: text }),
        status: async () => client.call('space.status', { task_id: taskId }),
        finish: async () => client.call('space.finish', { task_id: taskId }),
      };
    },
  };
  const execute = new Function('brave', `return (async () => {\n${source}\n})()`);
  return execute(brave);
}
