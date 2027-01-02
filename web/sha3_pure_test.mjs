// sha3_pure_test.mjs -- compile and test web/sha3_pure.wat with installed wabt.
//
// Run from PowerShell:
//   node D:\Project\Alpha-Language\web\sha3_pure_test.mjs
//
// The WAT module imports nothing.  This test only uses wabt to assemble it and
// the standard WebAssembly runtime to instantiate it.

import { readFile } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import { createRequire } from 'node:module';
import path from 'node:path';

const require = createRequire(import.meta.url);
const wabtFactory = require(
  'C:/Users/x/AppData/Local/Temp/wabt_audit/node_modules/wabt/index.js'
);

const HERE = path.dirname(fileURLToPath(import.meta.url));
const WAT_PATH = path.join(HERE, 'sha3_pure.wat');

// Deliberately use the original port's low-memory convention.  All module
// scratch is at the top of the page, so these caller buffers do not overlap it.
const INPUT_PTR = 0;
const OUTPUT_PTR = 1024;

const results = [];

function record(name, ok, details = '') {
  results.push({ name, ok, details });
  console.log(`${ok ? 'PASS' : 'FAIL'}: ${name}${details ? ` -- ${details}` : ''}`);
}

function bytesOf(text) {
  return new TextEncoder().encode(text);
}

async function buildInstance() {
  const wabt = await wabtFactory();
  const source = await readFile(WAT_PATH, 'utf8');
  const module_ = wabt.parseWat('sha3_pure.wat', source);
  module_.validate();
  const { buffer } = module_.toBinary({ log: false, write_debug_names: false });

  const compiled = await WebAssembly.compile(buffer);
  const imports = WebAssembly.Module.imports(compiled);
  if (imports.length !== 0) {
    throw new Error(`sha3_pure.wat must have no imports; found: ${JSON.stringify(imports)}`);
  }

  const instance = await WebAssembly.instantiate(compiled, {});
  return instance;
}

function writeInput(instance, bytes) {
  const memory = new Uint8Array(instance.exports.memory.buffer);
  memory.set(bytes, INPUT_PTR);
}

function readOutput(instance, length) {
  const memory = new Uint8Array(instance.exports.memory.buffer);
  return Buffer.from(memory.slice(OUTPUT_PTR, OUTPUT_PTR + length)).toString('ascii');
}

function runSha3_256(instance, bytes) {
  writeInput(instance, bytes);
  const returned = instance.exports.sha3_256_hex(
    INPUT_PTR, bytes.length, OUTPUT_PTR
  );
  return { returned, hex: readOutput(instance, returned) };
}

function runSha3_512(instance, bytes) {
  writeInput(instance, bytes);
  const returned = instance.exports.sha3_512_hex(
    INPUT_PTR, bytes.length, OUTPUT_PTR
  );
  return { returned, hex: readOutput(instance, returned) };
}

function runShake256(instance, bytes, outputBytes) {
  writeInput(instance, bytes);
  const returned = instance.exports.shake256_hex(
    INPUT_PTR, bytes.length, outputBytes, OUTPUT_PTR
  );
  return { returned, hex: readOutput(instance, returned) };
}

function checkFixed(name, actual, expected, expectedReturned) {
  const lengthOk = actual.returned === expectedReturned;
  const hexOk = actual.hex === expected;
  if (lengthOk && hexOk) {
    record(name, true, `returned ${actual.returned}`);
  } else {
    record(
      name,
      false,
      `returned=${actual.returned} (expected ${expectedReturned}), ` +
      `hex=${actual.hex} (expected ${expected})`
    );
  }
}

function checkShake(name, actual, expectedHex, expectedOutputBytes) {
  const expectedReturned = expectedOutputBytes * 2;
  const lengthOk = actual.returned === expectedReturned;
  const hexOk = actual.hex === expectedHex;
  if (lengthOk && hexOk) {
    record(name, true, `${expectedOutputBytes} bytes -> ${actual.returned} hex chars`);
  } else {
    record(
      name,
      false,
      `returned=${actual.returned} (expected ${expectedReturned}), ` +
      `hex=${actual.hex} (expected ${expectedHex})`
    );
  }
}

async function main() {
  const instance = await buildInstance();

  const abc = bytesOf('abc');
  const empty = bytesOf('');
  const manyA = bytesOf('a'.repeat(200));

  checkFixed(
    'sha3_256("abc")',
    runSha3_256(instance, abc),
    '3a985da74fe225b2045c172d6bd390bd855f086e3e9d525b46bfe24511431532',
    64
  );

  checkFixed(
    'sha3_512("abc")',
    runSha3_512(instance, abc),
    'b751850b1a57168a5693cd924b6b096e08f621827444f70d884f5d0240d2712e' +
      '10e116e9192af3c91a7ec57647e3934057340b4cf408d5a56592f8274eec53f0',
    128
  );

  checkShake(
    'shake256("abc", 4 bytes)',
    runShake256(instance, abc, 4),
    '48336660',
    4
  );

  checkFixed(
    'sha3_256("")',
    runSha3_256(instance, empty),
    'a7ffc6f8bf1ed76651c14756a061d662f580ff4de43b49fa82d80a4b80f8434a',
    64
  );

  // Multi-block absorption for SHA3-256 and SHA3-512.
  checkFixed(
    'sha3_256("a" * 200)',
    runSha3_256(instance, manyA),
    'cce34485baf2bf2aca99b94833892a4f52896d3d153f7b840cc4f9fe695f1387',
    64
  );

  checkFixed(
    'sha3_512("a" * 200)',
    runSha3_512(instance, manyA),
    'eae6c85c6904f11075de9f9d5e1064371d000510fa3d2d79d40cf9be34892fb0' +
      '1859d0a0234e138bcb0ad5c84f6c0dca226a414b0c9a2897cb695f5185fe36ec',
    128
  );

  // 200 output bytes cross the 136-byte SHAKE squeeze block boundary.
  checkShake(
    'shake256("a" * 200, 200 bytes)',
    runShake256(instance, manyA, 200),
    'e49647491c9d12d125a2f75826c96f6307d2fabebcbb9fb1616d76b09499380e' +
      '8bcf60f72750879140e73fb7453a979b69d25efa8de613462f108ce7f2f1d7c5' +
      'e444637301336604f42850beddef9434234ccc7d84196841069a7105379ca1e5' +
      'c6f79db0e8a7ef1f1ac2f55a76c5c355ddcd4cbac02037a93e18b0091df839a0' +
      '2a53df3e5af7a2811b70369652d13019887159d3fc9e8d36f0691168b3c7ec1d8' +
      '8a1297c11c020ffa64166889651fcb8cc9e3170973701d8cf46faee26a9f8bae' +
      '301ba265a442bff',
    200
  );

  const failed = results.filter((r) => !r.ok).length;
  console.log('');
  console.log(`${results.length - failed}/${results.length} checks passed.`);
  if (failed > 0) {
    console.error(`${failed} check(s) failed.`);
    process.exit(1);
  }
}

main().catch((error) => {
  console.error('ERROR:', error?.stack || error);
  process.exit(1);
});
