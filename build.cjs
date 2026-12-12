'use strict';
const { spawnSync } = require('node:child_process');
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');

function run(tool, args, capture = false) {
  const r = spawnSync(tool, args, { cwd: __dirname, windowsHide: true, encoding: 'utf8', stdio: capture ? 'pipe' : 'inherit' });
  if (r.error || r.status !== 0) throw r.error || Error(tool + ' failed: ' + (r.stderr || r.status));
  return r.stdout?.trim();
}
function build({ output = path.join(__dirname, 'out'), work = path.join(__dirname, 'build/package'), gpu = false } = {}) {
  const git = (...args) => run('git', args, true);
  const sourceCommit = git('rev-parse', 'HEAD');
  if (git('rev-parse', '--is-shallow-repository') !== 'false') throw Error('Fetch the full EF-Vulkan-Libs history before packaging');
  const revision = git('rev-list', '--count', '--first-parent', 'HEAD');
  const version = '0.1.0.' + revision;
  run('cmake', ['-S', __dirname, '-B', work, '-A', 'x64', '-DREVISION=' + revision, '-DREV_COMMIT=' + sourceCommit, '-DEF_GPU_TEST=' + (gpu ? 'ON' : 'OFF')]);
  run('cmake', ['--build', work, '--config', 'Release', '--parallel', '1', '--', '/nr:false']);
  run('ctest', ['--test-dir', work, '-C', 'Release', '--output-on-failure']);
  const files = {};
  const pack = (name, source) => {
    const bytes = fs.readFileSync(source);
    const file = path.join(output, name);
    fs.mkdirSync(path.dirname(file), { recursive: true });
    fs.writeFileSync(file, bytes);
    files[name] = crypto.createHash('sha256').update(bytes).digest('hex');
  };
  pack('d3d11.dll', path.join(work, 'Release/d3d11.dll'));
  pack('LICENSE', path.join(__dirname, 'LICENSE'));
  pack('licenses/MinHook.txt', path.join(__dirname, 'vendor/minhook/LICENSE.txt'));
  pack('licenses/PCRE2.md', path.join(__dirname, 'vendor/pcre2/LICENCE.md'));
  pack('licenses/SPIRV-Reflect.txt', path.join(__dirname, 'vendor/spirv-reflect/LICENSE'));
  pack('licenses/glslang.txt', path.join(__dirname, 'vendor/glslang/LICENSE.txt'));
  pack('licenses/SPIRV-Tools.txt', path.join(__dirname, 'vendor/SPIRV-Tools/LICENSE'));
  pack('licenses/SPIRV-Headers.txt', path.join(__dirname, 'vendor/SPIRV-Headers/LICENSE'));
  pack('licenses/Vulkan-Headers.txt', path.join(__dirname, 'vendor/Vulkan-Headers/LICENSES/MIT.txt'));
  const manifest = {
    source: 'https://github.com/QAQ-Revival/EF-Vulkan-Libs', sourceCommit,
    sourceDirty: !!git('status', '--porcelain', '--untracked-files=no'),
    version, backend: 'vulkan-native', vendor: 'nvidia', activityProtocol: 1, files
  };
  fs.writeFileSync(path.join(output, 'component.json'), JSON.stringify(manifest, null, 2) + '\n');
  return manifest;
}
if (require.main === module) build({ gpu: process.argv.includes('--gpu') });
module.exports = { build };
