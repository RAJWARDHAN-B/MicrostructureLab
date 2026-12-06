import { CanvasError, createCanvas, joinSession } from '@github/copilot-sdk/extension';
import declaration from './extension.json' with { type: 'json' };
import { createPage } from './page.mjs';

const servers = new Map();
const views = new Map();

const actionHandlers = {
  set_view: async ({ instanceId, input }) => {
    if (!input || !['current', 'target'].includes(input.view)) {
      throw new CanvasError('invalid_view', 'view must be "current" or "target".');
    }
    views.set(instanceId, input.view);
    return { view: input.view };
  },
  reset_view: async ({ instanceId }) => {
    views.set(instanceId, 'current');
    return { view: 'current' };
  },
};

const session = await joinSession({
  canvases: declaration.canvases.map(canvas => createCanvas({
    ...canvas,
    actions: canvas.actions.map(action => ({
      ...action,
      handler: actionHandlers[action.name],
    })),
    open: async ({ instanceId }) => {
      views.set(instanceId, views.get(instanceId) ?? 'current');
      const existing = servers.get(instanceId);
      if (existing) {
        return existing.url;
      }

      const server = await createPage({
        getView: () => views.get(instanceId) ?? 'current',
        setView: view => views.set(instanceId, view),
      });
      servers.set(instanceId, server);
      return server.url;
    },
    onClose: async ({ instanceId }) => {
      const server = servers.get(instanceId);
      if (server) {
        server.close();
        servers.delete(instanceId);
      }
      views.delete(instanceId);
    },
  })),
});
