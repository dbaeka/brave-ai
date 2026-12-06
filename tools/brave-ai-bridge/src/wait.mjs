// Waits while the user has the space (for example to log in). Returns the
// first status in which the agent is in control again, or the user stopped the
// task; with `timed_out: true` if the user took longer than `timeoutMs`.
export async function waitForUser(client, taskId, { timeoutMs = 600_000, intervalMs = 1000 } = {}) {
  const deadline = Date.now() + timeoutMs;
  for (;;) {
    const status = await client.call('space.status', { task_id: taskId });
    if (status.state !== 'user') return status;
    if (Date.now() >= deadline) return { ...status, timed_out: true };
    await new Promise((resolve) => setTimeout(resolve, intervalMs));
  }
}
