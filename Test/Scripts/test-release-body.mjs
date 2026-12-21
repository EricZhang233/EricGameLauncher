import assert from 'node:assert/strict';
import { readFileSync, existsSync, readdirSync } from 'node:fs';

const workflow = readFileSync(new URL('../../.github/workflows/post_release.yml', import.meta.url), 'utf8');
const buildWorkflow = readFileSync(new URL('../../.github/workflows/build_release.yml', import.meta.url), 'utf8');
assert.match(buildWorkflow, /path: \$\{\{ steps\.package\.outputs\.installer_path \}\}/);
assert.doesNotMatch(buildWorkflow, /package_path|package_name/);
assert.equal(existsSync(new URL('../../.github/workflows/validate.yml', import.meta.url)), false);
assert.doesNotMatch(workflow, /needs\.validate|needs: validate|^  validate:/m);
assert.match(workflow, /build:\r?\n    needs: prepare_release/);
assert.match(workflow, /needs: \[prepare_release, build, upload_asset, publish_notes\]/);
for (const name of readdirSync(new URL('../../.github/workflows/', import.meta.url))) {
  const contents = readFileSync(new URL('../../.github/workflows/' + name, import.meta.url), 'utf8');
  assert.doesNotMatch(contents, /dotnet test|Test\/Scripts\/validate\.ps1|workflows\/validate\.yml/);
}
const AsyncFunction = Object.getPrototypeOf(async function () {}).constructor;
function script(job) {
  const section = workflow.split(new RegExp(`\\r?\\n  ${job}:`))[1].split(/\r?\n  [a-z_]+:/)[0];
  const source = section.split(/script: \|\r?\n/)[1].split(/\r?\n/).map(line => line.slice(12)).join('\n');
  return new AsyncFunction('github', 'context', 'require', source);
}
const prepare = script('prepare_release');
const finalize = script('publish_notes');
const upload = script('upload_asset');
const pending = '正在构建，稍后将在此显示更新日志和软件包\n\n[build-in-progress]';
const notes = '\uFEFFTagged release title\r\n\r\nVerified package is ready.\r\n';
let checks = 0;
async function check(name, execute, options = {}) {
  const release = {id: 17, tag_name: 'v1.2.5', published_at: '2026-10-20T12:00:00Z', ...options.release};
  const updates = [];
  let error;
  const github = {rest: {repos: {
    getRelease: async args => {
      assert.deepEqual(args, {owner: 'fixture', repo: 'fixture', release_id: 17});
      if (options.missingRelease) throw Object.assign(new Error('missing release'), {status: 404});
      return {data: {...release, draft: false, ...options.current}};
    },
    updateRelease: async args => {
      if (options.denied) throw Object.assign(new Error('permission denied'), {status: 403});
      const expected = {owner: 'fixture', repo: 'fixture', release_id: 17, body: options.body};
      if (options.title !== undefined) expected.name = options.title;
      assert.deepEqual(args, expected);
      updates.push(args);
    },
  }}};
  const requireFixture = module => {
    assert.equal(module, 'fs');
    return {readFileSync(path, encoding) {
      assert.equal(path, '.releasenote.md');
      assert.equal(encoding, 'utf8');
      return options.notes ?? notes;
    }};
  };
  try { await execute(github, {repo: {owner: 'fixture', repo: 'fixture'}, payload: {release}}, requireFixture); }
  catch (caught) { error = caught; }
  assert.equal(Boolean(error), Boolean(options.error), name);
  assert.equal(updates.length, options.error ? 0 : 1, name);
  checks++;
  console.log('PASS ' + name);
}
await check('preparation replaces only the body with the exact requested message', prepare, {body: pending});
await check('preparation carries forward a manually set hold', prepare, {current: {body: '[NO-RELEASE]'}, body: pending + '\n\n[no-release]'});
await check('preparation refuses an uppercase version prefix', prepare, {release: {tag_name: 'V1.2.5'}, error: true});
await check('preparation refuses a non-version tag even when it starts with v', prepare, {release: {tag_name: 'vpreview'}, error: true});
await check('finalization writes the first line as title and preserves the remaining newlines', finalize,
  {title: 'Tagged release title', body: '\r\nVerified package is ready.\r\n'});
await check('finalization accepts body text immediately after the title', finalize,
  {notes: 'Another title\nBody\n', title: 'Another title', body: 'Body\n'});
await check('finalization retains a no-release marker from a live release title', finalize,
  {current: {name: 'Placeholder [NO-RELEASE]'}, title: 'Tagged release title', body: '\r\nVerified package is ready.\n\n[no-release]\n'});
for (const [name, execute] of [['preparation', prepare], ['finalization', finalize]]) {
  await check(`${name} protects a republished release`, execute, {current: {published_at: '2026-10-20T13:00:00Z'}, error: true});
  await check(`${name} protects a different tag`, execute, {current: {tag_name: 'v9.9.9'}, error: true});
  await check(`${name} does not publish or modify a draft`, execute, {current: {draft: true}, error: true});
  await check(`${name} does not recreate a deleted release`, execute, {missingRelease: true, error: true});
  await check(`${name} propagates update permission errors`, execute, {denied: true, error: true});
}
await check('empty final notes are rejected before modifying the release', finalize, {notes: ' \r\n ', error: true});
await check('release notes without a physical first-line title are rejected', finalize, {notes: '\nBody only\n', error: true});
await check('release notes with only a title are rejected', finalize, {notes: 'Title only', error: true});
const setupName = 'EricGameLauncher_Setup_1.4.1.exe';
for (const state of ['normal', 'missing', 'replaced', 'draft', 'republished', 'deleted-during-upload', 'wrong-setup-version', 'empty-setup']) {
  const calls = [];
  const release = {id: 17, tag_name: 'v1.4.1', published_at: 'original'};
  process.env.INSTALLER_PATH = '/fixture/' + (state === 'wrong-setup-version' ? 'EricGameLauncher_Setup_1.4.0.exe' : setupName);
  const repos = {
    getRelease: async ({release_id}) => {
      assert.equal(release_id, 17);
      if (state === 'missing') throw Object.assign(new Error('removed'), {status: 404});
      return {data: {...release, id: state === 'replaced' ? 18 : 17, draft: state === 'draft', published_at: state === 'republished' ? 'new' : 'original'}};
    },
    listReleaseAssets: () => {},
    deleteReleaseAsset: async args => { assert.equal(args.asset_id, 20); calls.push('delete:' + args.asset_id); },
    uploadReleaseAsset: async args => {
      assert.equal(args.release_id, 17);
      assert.equal(args.name, setupName);
      assert.equal(args.headers['content-type'], 'application/vnd.microsoft.portable-executable');
      assert.equal(args.headers['content-length'], args.data.length);
      if (state === 'deleted-during-upload') throw Object.assign(new Error('removed'), {status: 404});
      calls.push('upload:' + args.name);
    }
  };
  const github = {rest: {repos}, paginate: async (_, args) => { assert.equal(args.release_id, 17); return [{id: 19, name: 'EricGameLauncher_1.4.1.zip'}, {id: 20, name: setupName}, {id: 21, name: 'unrelated.txt'}]; }};
  const requireFixture = name => name === 'fs' ? {readFileSync: path => {
    assert.equal(path, '/fixture/' + setupName);
    return Buffer.from(state === 'empty-setup' ? '' : 'setup');
  }} : {basename: path => path.split('/').at(-1)};
  let failed = false;
  try { await upload(github, {repo: {owner: 'fixture', repo: 'fixture'}, payload: {release}}, requireFixture); }
  catch { failed = true; }
  assert.equal(failed, state !== 'normal');
  assert.equal(calls.some(call => call.startsWith('upload:')), state === 'normal');
  if (state === 'normal') assert.deepEqual(calls, ['delete:20', 'upload:' + setupName]);
  else if (state !== 'deleted-during-upload') assert.deepEqual(calls, []);
  checks++;
  console.log('PASS asset upload stays bound to original release: ' + state);
}
delete process.env.INSTALLER_PATH;
console.log(`${checks} checks passed.`);
