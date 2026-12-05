# Brave AI bridge CLI

The CLI talks only to Brave's same-user Unix-socket bridge. It never starts a browser. The browser must have the external-agent bridge enabled; task creation requires the user to approve the exact client and origin in Brave.

```sh
brave-ai hello
brave-ai space create --name "Research" --origin https://example.com
brave-ai tab create --task TASK_ID
brave-ai observe --task TASK_ID --tab TAB_ID
brave-ai action --task TASK_ID --summary "Reading the page"
brave-ai status --task TASK_ID
brave-ai finish --task TASK_ID
brave-ai session close
```

Use `brave-ai run` with a script on stdin, or `brave-ai run -e '...'`, to keep a sequence in one connection:

```js
const space = await brave.createSpace({ name: 'Research', origin: 'https://example.com' });
const tabId = await space.createTab();
const page = await space.observe(tabId);
await space.finish();
return page;
```

The script API provides `brave.createSpace({name, origin})`, returning `{taskId, createTab(), observe(tabId), setAction(text), status(), finish()}`. Each invocation resumes the saved CLI session. If status is `user` or `stopped`, STOP and do not retry or take further action: the user has taken control. This bridge is limited to creating spaces and tabs, setting an action label, observing URL/title, checking status, and finishing. It does not navigate, click, type, or provide Ego parity.
