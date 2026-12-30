// Static promises about the source tree and the CI workflow.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const root = path.resolve(process.argv[2] || path.join(__dirname, '..'));
const failures = [];
function files(dir) {
    const full = path.join(root, dir);
    if (!fs.existsSync(full)) return [];
    return fs.readdirSync(full, {withFileTypes: true}).flatMap(entry => {
        const name = `${dir}/${entry.name}`;
        return entry.isDirectory() ? files(name) : [name];
    });
}
const read = name => fs.readFileSync(path.join(root, name), 'utf8');
function forbid(names, pattern, why, allowed = () => false) {
    for (const name of names) {
        read(name).split('\n').forEach((line, i) => {
            if (pattern.test(line) && !allowed(name, line)) failures.push(`${name}:${i + 1}: ${why}: ${line.trim().slice(0, 120)}`);
        });
    }
}
const native = [...files('src'), ...files('engine')].filter(f => /\.(c|cc|cpp|h|hpp)$/.test(f));
const code = [...files('src'), ...files('engine'), ...files('qml')];
const program = code.filter(f => !f.endsWith('CMakeLists.txt'));
assert(native.length > 5 && program.length > 8, 'no sources found: the check would check nothing');

// The setup window, at the user's click, runs two scripts and fetches two pinned
// files. Nothing else may, and these exact lines only.
const installs = [/start\("sh", \{path, "--version", engineVersion,/, /start\("bash", \{m_sources\.integration, "--install",/];
const downloads = [/"https:\/\/raw\.githubusercontent\.com\/NVIDIA\/NeMo-Speech\.cpp\/v%1\/scripts\/"/,
                   /"https:\/\/huggingface\.co\/ggml-org\/SmolLM2-135M-GGUF\/resolve\/"/];
const setupLine = patterns => (name, line) => name === 'src/setup.cpp' && patterns.some(p => p.test(line));

// No shell: a transcript must never be interpreted as a command.
forbid(native, /(?<![\w.])(system|popen|wordexp)\s*\(|\bexec(l|lp|le)\s*\(|startCommand|QProcess::execute|["'](\/usr)?(\/bin\/)?(ba|da|z)?sh["']/,
       'shell or command-line execution', setupLine(installs));

// Process arguments are visible to every user: no dictated text in them.
for (const name of native) {
    const text = read(name);
    for (const match of text.matchAll(/\b\w*(?:[Pp]rocess|[Kk]eys|[Bb]ackend)\w*\s*\.\s*start(?:Detached)?\s*\(([^;]*);/g))
        if (/heard|formatted|pending|transcript|finalText|\btext\b/i.test(match[1]))
            failures.push(`${name}: dictated text in process arguments: ${match[0].slice(0, 160)}`);
}

// Nothing of the user leaves the machine. Build files may fetch exactly the two pinned dependencies.
forbid(program, /\bhttps?:\/\/(?!(127\.0\.0\.1|localhost)\b)|\bwss?:\/\/(?!(127\.0\.0\.1|localhost)\b)/, 'non-local URL', setupLine(downloads));
const allowed = [
    'https://github.com/ggml-org/llama.cpp/archive/refs/tags/b13759.tar.gz',
    'https://github.com/festvox/flite/archive/6c9f20dc915b17f5619340069889db0aa007fcdc.tar.gz'];
for (const name of code.filter(f => f.endsWith('CMakeLists.txt')))
    for (const [url] of read(name).matchAll(/https?:\/\/[^\s")]+/g))
        if (!allowed.includes(url)) failures.push(`${name}: unexpected download ${url}`);

// The server only ever listens on the loopback address.
forbid(native, /0\.0\.0\.0|QHostAddress::Any/, 'listens beyond localhost');

// The finished text is pasted once; deleting keys are never sent (14 = Backspace).
forbid(native.filter(f => f.startsWith('src/')), /["']14:[01]["']|replacementEdit|backspaces/i, 'deletion keys or live-typing code');

// Spoken punctuation is removed.
const gone = /formatPunctuation|punctuationEnabled|setPunctuationEnabled|punctuation_(enabled|spans|rules)|PunctuationSpan|punctuationToggle|commandGuide|commandHelp|CommandGuide|punctuation\.svg|spokenPunctuation/;
const shipped = [...program, ...files('packaging'), 'CMakeLists.txt'].filter(f => !f.endsWith('.png'));
forbid(shipped, gone, 'spoken punctuation is removed');
if (fs.existsSync(path.join(root, 'qml/icons/punctuation.svg'))) failures.push('qml/icons/punctuation.svg still exists');

// No secrets.
const everything = [...program, ...files('packaging'), ...files('scripts'), ...files('tests'), ...files('.github'), 'CMakeLists.txt']
    .filter(f => !/\.(png|ico|mp3)$/.test(f) && f !== 'tests/policy_test.cjs');
forbid(everything, /AKIA[0-9A-Z]{16}|gh[pousr]_[A-Za-z0-9]{30,}|github_pat_[A-Za-z0-9_]{30,}|\bsk-[A-Za-z0-9_-]{24,}|hf_[A-Za-z0-9]{30,}|xox[baprs]-[A-Za-z0-9-]{20,}|-----BEGIN [A-Z ]*PRIVATE KEY-----/,
       'looks like a secret');

// The workflow keeps its safety properties.
const workflows = files('.github/workflows');
assert(workflows.includes('.github/workflows/ci.yml'), 'no CI workflow');
for (const name of workflows) {
    const text = read(name);
    const must = (ok, what) => { if (!ok) failures.push(`${name}: ${what}`); };
    for (const [, used] of text.matchAll(/^\s*(?:- )?uses:\s*(\S+)/gm))
        must(/^[\w.-]+\/[\w./-]+@[0-9a-f]{40}$/.test(used), `action not pinned to a commit: ${used}`);
    for (const [, image] of text.matchAll(/^\s*image:\s*(\S+)/gm))
        must(/@sha256:[0-9a-f]{64}$/.test(image), `image not pinned by digest: ${image}`);
    must(!/pull_request_target|workflow_run/.test(text), 'privileged trigger');
    must(/^permissions:\n {2}contents: read\n(?! )/m.test(text), 'top-level permissions must be contents: read only');
    // Only the job "publish" may write, checked below.
    must((text.match(/permissions:/g) || []).length === 1 + (/^ {2}publish:$/m.test(text) ? 1 : 0), 'a job widens permissions');
    must(!/secrets\.|GITHUB_TOKEN|continue-on-error|\|\|\s*true\b|(curl|wget)[^\n]*\|\s*(ba)?sh\b/.test(text), 'forbidden construct');
    must(!/git push|gh pr merge|auto-?merge/i.test(text), 'CI must not push or merge in another way');
    must(/branches-ignore: \[main\]/.test(text) && /pull_request:\n {4}branches: \[main\]/.test(text), 'triggers');
    const checkouts = (text.match(/actions\/checkout@/g) || []).length;
    must((text.match(/persist-credentials: false/g) || []).length === checkouts, 'checkout keeps credentials');
    // No attacker-controlled expression inside a script.
    for (const [block] of text.matchAll(/^( +)(?:- )?run:(?: [|>]\n(?:\1 .*\n|\n)+| .*\n(?:\1 {2}.*\n)*)/gm))
        must(!/\$\{\{\s*github\./.test(block), 'github context interpolated into a script');
    const jobsText = text.slice(text.indexOf('\njobs:\n') + 7);
    const jobs = [...jobsText.matchAll(/^ {2}([\w-]+):\n/gm)];
    const names = jobs.map(job => job[1]);
    jobs.forEach((job, i) => {
        const body = jobsText.slice(job.index, i + 1 < jobs.length ? jobs[i + 1].index : undefined);
        must(/^ {4}timeout-minutes: \d+$/m.test(body), `job ${job[1]} has no timeout`);
        // The owner's wish: main moves to the tested commit once everything has passed.
        if (job[1] === 'publish') {
            must(/^ {4}needs: required$/m.test(body), 'publish must wait for required');
            must(body.includes("\n    if: github.event_name == 'push' && github.ref == 'refs/heads/notch-ui'\n"), 'publish runs only for a push to notch-ui');
            must(/^ {4}permissions:\n {6}contents: write\n {4}\S/m.test(body), 'publish may only write contents');
            must(!/uses:/.test(body), 'publish runs no action and no code of the repository');
            must((body.match(/gh api/g) || []).length === 1 && body.includes('git/refs/heads/main') && body.includes('-f sha="$GITHUB_SHA" -F force=false'),
                 'publish only moves main forward to the tested commit');
            return;
        }
        must(!/permissions:|github\.token/.test(body), `job ${job[1]} has write access`);
        if (job[1] !== 'required') {
            must(!/^ {4}if:/m.test(body), `job ${job[1]} can be skipped`);
            return;
        }
        const needs = (body.match(/^ {4}needs: \[(.*)\]$/m) || [, ''])[1].split(',').map(s => s.trim()).sort();
        assert.deepEqual(needs, names.filter(n => n !== 'required' && n !== 'publish').sort(), 'required must need every job');
        must(/^ {4}if: always\(\)$/m.test(body), 'required must always run');
        for (const n of needs) must(body.includes(`needs.${n}.result`) && body.includes(`"$${n.toUpperCase()}" == success`),
                                    `required ignores the result of ${n}`);
    });
    must(names.includes('required'), 'no job named required');
}

if (failures.length) {
    console.error(failures.join('\n'));
    console.error(`${failures.length} policy violation(s)`);
    process.exit(1);
}
console.log(`policy checks passed: ${program.length} source files`);
