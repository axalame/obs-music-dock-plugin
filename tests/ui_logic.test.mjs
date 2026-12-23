import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

function extractInlineScript(htmlPath) {
  const html = fs.readFileSync(htmlPath, 'utf8');
  const match = html.match(/<script>([\s\S]*?)<\/script>/);
  assert.ok(match, `No inline <script> found in ${htmlPath}`);
  return { html, script: match[1] };
}

for (const file of ['data/overlay.html', 'data/index.html']) {
  const { html, script } = extractInlineScript(file);
  // Syntax check via Node VM compiler (throws SyntaxError if invalid)
  new vm.Script(script, { filename: file });
  // Ensure no broken v1 endpoints remain
  assert.ok(!html.includes("`http://127.0.0.1:18789/overlay`"), `${file} still contains buggy /overlay copy URL`);
  assert.ok(!html.includes('innerHTML = options'), `${file} uses unsafe innerHTML for options`);
  console.log(`PASS: ${file} syntax & safety checks`);
}

// Verify CMakeLists.txt lists all src/*.cpp files and required Windows libs for Twir
const cmake = fs.readFileSync('CMakeLists.txt', 'utf8');
const cppFiles = fs.readdirSync('src').filter(f => f.endsWith('.cpp'));
for (const cpp of cppFiles) {
  assert.ok(cmake.includes(`src/${cpp}`), `CMakeLists.txt missing src/${cpp}`);
}
assert.ok(cmake.includes('winhttp'), 'CMakeLists.txt missing winhttp');
assert.ok(cmake.includes('bcrypt'), 'CMakeLists.txt missing bcrypt');
console.log(`PASS: CMakeLists.txt references all ${cppFiles.length} C++ sources + winhttp/bcrypt`);

// Verify Twir OAuth PKCE callback route and no client secrets
const httpCpp = fs.readFileSync('src/http_server.cpp', 'utf8');
const twirCpp = fs.readFileSync('src/twir_sync.cpp', 'utf8');
assert.ok(httpCpp.includes('/api/twir/callback'), 'http_server.cpp missing /api/twir/callback');
assert.ok(twirCpp.includes('code_challenge_method=S256'), 'twir_sync.cpp missing PKCE S256');
assert.ok(!twirCpp.includes('client_secret'), 'twir_sync.cpp should use public PKCE client without secret');
console.log('PASS: Twir OAuth PKCE checks');

const expectedThemes = ['card', 'bar', 'backdrop', 'float'];
const overlayHtml = fs.readFileSync('data/overlay.html', 'utf8');
const indexHtml = fs.readFileSync('data/index.html', 'utf8');
for (const t of expectedThemes) {
  assert.ok(overlayHtml.includes(`.overlay.theme-${t}`), `overlay.html missing .overlay.theme-${t}`);
  assert.ok(indexHtml.includes(`value="${t}"`), `index.html missing theme option ${t}`);
}
console.log('PASS: all 4 new glass themes registered in overlay.html & index.html');

// Verify Inno Setup script exists and handles both OBS 33+ and legacy
const iss = fs.readFileSync('installer/obs-music-dock.iss', 'utf8');
assert.ok(iss.includes('MajorVer >= 33'), 'ISS missing OBS 33 version check');
assert.ok(iss.includes('CleanupLegacyV1'), 'ISS missing legacy v1 cleanup');
assert.ok(iss.includes('IsObsRunning'), 'ISS missing running OBS check');
console.log('PASS: installer/obs-music-dock.iss structural checks');
