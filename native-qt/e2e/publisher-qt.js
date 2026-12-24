'use strict';

const fs = require('fs');
const path = require('path');

// Configure the child only. A developer Qt install can have plugins that the
// packaged runtime cannot load, even when they have the same major version.
function configurePublisherQt(env, executable) {
  if (process.platform !== 'win32') return;
  const root = path.dirname(path.resolve(executable));
  const hasPlugin = (dir, name) => fs.existsSync(path.join(dir, 'platforms', name));
  if (hasPlugin(root, 'qwindows.dll')) {
    env.QT_PLUGIN_PATH = root;
    env.QT_QPA_PLATFORM_PLUGIN_PATH = path.join(root, 'platforms');
    env.QT_QPA_PLATFORM = 'windows';
    return;
  }

  // Unpackaged developer builds may rely on a separate Qt installation.
  for (const dir of [
    env.QT_PLUGIN_PATH,
    'C:/vcpkg/installed/x64-windows/Qt6/plugins',
    path.resolve(__dirname, '../../../obs-studio/.deps/obs-deps-qt6-2025-08-23-x64/plugins')
  ].filter(Boolean)) {
    const offscreen = hasPlugin(dir, 'qoffscreen.dll');
    if (offscreen || hasPlugin(dir, 'qwindows.dll')) {
      env.QT_PLUGIN_PATH = dir;
      env.QT_QPA_PLATFORM ||= offscreen ? 'offscreen' : 'windows';
      return;
    }
  }
}

module.exports = { configurePublisherQt };
