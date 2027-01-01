// Host-side SHA3 implementation for sha3_port.wat (browser/Node)
function rotl64(x, n){ return (x << n) | (x >> (64n-n)); } // not used; JS BigInt impl below
function sha3_256_hex_js(bytes){ /* minimal: use SubtleCrypto? no SHA3 */ return null; }
// Practical host: expects globalThis.alphaSha3 provided by runtime.
// For Node/browser, wire to a JS SHA3 impl. This file provides the WASM import glue.
export function makeSha3Imports(memory, sha3){
  const td = new TextDecoder(); const te = new TextEncoder();
  function writeHex(outPtr, hex){ const b=te.encode(hex); new Uint8Array(memory.buffer).set(b, outPtr); }
  return {
    host: {
      sha3_256_hex(ptr,len,outPtr){ const bytes=new Uint8Array(memory.buffer,ptr,len); writeHex(outPtr, sha3.sha3_256(bytes)); },
      sha3_512_hex(ptr,len,outPtr){ const bytes=new Uint8Array(memory.buffer,ptr,len); writeHex(outPtr, sha3.sha3_512(bytes)); },
      shake256_hex(ptr,len,outLen,outPtr){ const bytes=new Uint8Array(memory.buffer,ptr,len); writeHex(outPtr, sha3.shake256(bytes,outLen)); },
    }
  };
}
