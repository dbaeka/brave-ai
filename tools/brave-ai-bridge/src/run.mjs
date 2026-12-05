export async function runScript(source, client) {
  const brave = {
    async createSpace({ name, origin }) {
      const { task_id: taskId } = await client.call('space.create', { name, origin }, { timeout: 70_000 });
      return {
        taskId,
        createTab: async () => (await client.call('space.createTab', { task_id: taskId })).tab_id,
        observe: async (tabId) => client.call('space.observe', { task_id: taskId, tab_id: tabId }),
        setAction: async (text) => client.call('space.setAction', { task_id: taskId, summary: text }),
        status: async () => client.call('space.status', { task_id: taskId }),
        finish: async () => client.call('space.finish', { task_id: taskId }),
      };
    },
  };
  const execute = new Function('brave', `return (async () => {\n${source}\n})()`);
  return execute(brave);
}
