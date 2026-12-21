import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const workflow = readFileSync(new URL('../../.github/workflows/promote_prerelease.yml', import.meta.url), 'utf8');
const source = workflow.split(/script: \|\r?\n/)[1].split(/\r?\n/).map(line => line.slice(12)).join('\n');
const AsyncFunction = Object.getPrototypeOf(async function () {}).constructor;
const execute = new AsyncFunction('github', 'context', 'console', source);
assert.match(workflow, /actions: read/);
assert.match(workflow, /issues: read/);
let count = 1;

async function check(name, options, expected) {
  let promoted = false;
  const release = {
    id: 1, tag_name: 'v1.4.0', prerelease: true, body: '',
    assets: [{ name: 'EricGameLauncher_1.4.0.zip', size: 1 }, { name: 'EricGameLauncher_Setup_1.4.0.exe', size: 1 }],
    published_at: new Date(Date.now() - 72 * 3600000).toISOString(),
    ...options.release,
  };
  const github = {
    rest: {
      repos: {
        listReleases: async () => ({ data: options.empty ? [] : [release] }),
        getRelease: async () => ({ data: {...release, ...options.current} }),
        updateRelease: async args => { assert.equal(args.release_id, 1); promoted = true; },
      },
      git: {
        getRef: async () => ({ data: { object: { type: options.annotated ? 'tag' : 'commit', sha: options.annotated ? 'tag-object' : 'release-commit' } } }),
        getTag: async () => ({ data: { object: { type: 'commit', sha: 'release-commit' } } }),
      },
      actions: {
        listWorkflowRuns: async args => {
          assert.equal(args.head_sha, 'release-commit');
          assert.equal(args.workflow_id, 'post_release.yml');
          if (options.apiError) throw new Error('fixture API unavailable');
          assert.equal(args.status, undefined);
          const defaults = {id: 100, head_sha: 'release-commit', run_number: 100, run_attempt: 1, status: 'completed',
            conclusion: 'success', event: 'release', display_title: 'Package release ' + release.tag_name, created_at: new Date().toISOString()};
          return { data: { workflow_runs: (options.runs ?? [{}]).map(run => ({...defaults, ...run})) } };
        },
      },
      issues: { listForRepo() {} },
    },
    paginate: async (_method, args) => {
      assert.equal(args.labels, 'block-release');
      return options.blocked ? [{ number: 7 }] : [];
    },
  };
  try { await execute(github, { repo: { owner: 'fixture', repo: 'fixture' } }, { log() {} }); }
  catch (error) { if (!options.apiError) throw error; }
  assert.equal(promoted, expected, name);
  count++;
  console.log('PASS ' + name);
}

await check('empty release list is skipped', { empty: true }, false);
await check('stable release is skipped', { release: { prerelease: false } }, false);
await check('young prerelease is skipped', { release: { published_at: new Date().toISOString() } }, false);
await check('explicit no-release marker blocks promotion', { release: { body: '[NO-RELEASE]' } }, false);
await check('no-release marker in title blocks promotion', { release: { name: 'Test [NO-RELEASE]' } }, false);
await check('non-version tag and uppercase prefix are skipped', { release: { tag_name: 'V1.4.0' } }, false);
await check('an unfinished release body blocks promotion', { release: { body: '[build-in-progress]' } }, false);
await check('a hold added during the check still blocks promotion', { current: { body: '[no-release]' } }, false);
await check('absent validation blocks promotion', { runs: [] }, false);
await check('failed validation blocks promotion', { runs: [{ conclusion: 'failure' }] }, false);
await check('older success cannot hide newest failure', { runs: [{run_number: 100, conclusion: 'failure'}, {run_number: 99}] }, false);
await check('running validation cannot fall back to older success', { runs: [{run_number: 100, status: 'in_progress', conclusion: null}, {run_number: 99}] }, false);
await check('queued validation blocks promotion', { runs: [{status: 'queued', conclusion: null}] }, false);
await check('latest retry failure overrides previous attempt', { runs: [{run_attempt: 1}, {run_attempt: 2, conclusion: 'failure'}] }, false);
await check('PR validation cannot authorize promotion', { runs: [{event: 'pull_request'}] }, false);
await check('manual validation cannot authorize promotion', { runs: [{event: 'workflow_dispatch'}] }, false);
await check('push validation cannot authorize promotion', { runs: [{event: 'push'}] }, false);
await check('mismatched commit cannot authorize promotion', { runs: [{head_sha: 'other-commit'}] }, false);
await check('successful workflow for a different tag on the same commit cannot authorize promotion',
  { runs: [{display_title: 'Package release v9.8.7'}] }, false);
await check('a successful run predating publication cannot authorize promotion',
  { runs: [{created_at: '2020-01-01T00:00:00Z'}] }, false);
await check('successful newest validation supersedes old failure', { runs: [{run_number: 99, conclusion: 'failure'}, {run_number: 100}] }, true);
await check('missing release package blocks promotion', { release: { assets: [] } }, false);
await check('ZIP alone cannot promote a dual-package release', { release: { assets: [{name: 'EricGameLauncher_1.4.0.zip', size: 1}] } }, false);
await check('installer alone cannot promote a dual-package release', { release: { assets: [{name: 'EricGameLauncher_Setup_1.4.0.exe', size: 1}] } }, false);
await check('empty installer blocks promotion', { release: { assets: [{name: 'EricGameLauncher_1.4.0.zip', size: 1}, {name: 'EricGameLauncher_Setup_1.4.0.exe', size: 0}] } }, false);
await check('empty ZIP blocks promotion', { release: { assets: [{name: 'EricGameLauncher_1.4.0.zip', size: 0}, {name: 'EricGameLauncher_Setup_1.4.0.exe', size: 1}] } }, false);
await check('installer for another version cannot authorize promotion', { release: { assets: [{name: 'EricGameLauncher_1.4.0.zip', size: 1}, {name: 'EricGameLauncher_Setup_1.3.1.exe', size: 1}] } }, false);
await check('legacy ZIP-only release remains supported', { release: { tag_name: 'v1.3.1', assets: [{name: 'EricGameLauncher_1.3.1.zip', size: 1}] } }, true);
await check('future major version also requires its installer', { release: { tag_name: 'v2.0.0', assets: [{name: 'EricGameLauncher_2.0.0.zip', size: 1}] } }, false);
await check('four-part versions accept matching dual packages', { release: { tag_name: 'v1.4.0.1', assets: [{name: 'EricGameLauncher_1.4.0.1.zip', size: 1}, {name: 'EricGameLauncher_Setup_1.4.0.1.exe', size: 1}] } }, true);
await check('v1.4.1 can promote with Setup alone', { release: { tag_name: 'v1.4.1', assets: [{name: 'EricGameLauncher_Setup_1.4.1.exe', size: 1}] } }, true);
await check('a ZIP cannot substitute for Setup from v1.4.1', { release: { tag_name: 'v1.4.1', assets: [{name: 'EricGameLauncher_1.4.1.zip', size: 1}] } }, false);
await check('an empty Setup blocks an EXE-only release', { release: { tag_name: 'v1.4.1', assets: [{name: 'EricGameLauncher_Setup_1.4.1.exe', size: 0}] } }, false);
await check('removing Setup during validation blocks promotion', { release: { tag_name: 'v1.4.1', assets: [{name: 'EricGameLauncher_Setup_1.4.1.exe', size: 1}] }, current: {assets: []} }, false);
await check('future major versions can promote with Setup alone', { release: { tag_name: 'v2.0.0', assets: [{name: 'EricGameLauncher_Setup_2.0.0.exe', size: 1}] } }, true);
await check('blocking issue prevents promotion', { blocked: true }, false);
await check('API failure prevents promotion', { apiError: true }, false);
await check('validated release can be promoted', {}, true);
await check('annotated tag validates the commit', { annotated: true }, true);
console.log(`${count} checks passed.`);
