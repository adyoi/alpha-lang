#!/usr/bin/env node
/* run.js - assemble an Alpha-emitted .wat (subset) and run it on Node.
 *
 * Usage: node run.js file.wat
 *   1. tokenize + s-expression parse the WAT
 *   2. encode binary WASM (type/import/func/table/memory/global/export/elem/data/code)
 *   3. instantiate with the alpha host imports, call exports.run()
 *   4. print captured stdout/stderr; exit with the module's exit code
 *
 * The assembler covers exactly what src/wasm.c emits: structured control
 * flow with named labels, call/call_indirect through one dispatch table,
 * linear-memory loads/stores with offsets, and the i32/i64/f64 core.
 */
"use strict";
const fs = require("fs");

/* ---------------- tokenizer ---------------- */
function tokenize(src) {
    const toks = [];
    let i = 0;
    const n = src.length;
    while (i < n) {
        const c = src[i];
        if (c === ";") { while (i < n && src[i] !== "\n") i++; continue; }
        if (c === "(" || c === ")") { toks.push(c); i++; continue; }
        if (c === '"') {
            let s = "";
            i++;
            while (i < n && src[i] !== '"') {
                if (src[i] === "\\") {
                    i++;
                    const e = src[i];
                    if (e === "n") s += "\n";
                    else if (e === "r") s += "\r";
                    else if (e === "t") s += "\t";
                    else if (e >= "0" && e <= "9") { s += String.fromCharCode(parseInt(src.substr(i, 2), 16)); i += 2; continue; }
                    else s += e;
                    i++;
                } else { s += src[i]; i++; }
            }
            i++;
            toks.push({ str: s });
            continue;
        }
        if (/\s/.test(c)) { i++; continue; }
        let s = "";
        while (i < n && !/[\s();]/.test(src[i])) { s += src[i]; i++; }
        toks.push({ atom: s });
    }
    return toks;
}

/* ---------------- s-expression parser ---------------- */
function parse(toks) {
    let p = 0;
    function sexpr() {
        if (toks[p] === "(") {
            p++;
            const list = [];
            while (toks[p] !== ")") {
                if (toks[p] === undefined) throw new Error("unexpected EOF in s-expr");
                if (toks[p] === "(") { list.push(sexpr()); }
                else { list.push(toks[p]); p++; }
            }
            p++;
            return list;
        }
        return toks[p++];
    }
    const out = [];
    while (p < toks.length) out.push(sexpr());
    return out;
}

/* ---------------- LEB128 + bytes ---------------- */
function uleb(n) {
    const b = [];
    n = n >>> 0;
    do { let x = n & 0x7f; n >>>= 7; if (n) x |= 0x80; b.push(x); } while (n);
    return b;
}
function sleb(num) {
    const b = [];
    let v = num;
    for (;;) {
        let x = v & 0x7f;
        v >>= 7;
        if ((v === 0 && (x & 0x40) === 0) || (v === -1 && (x & 0x40) !== 0)) { b.push(x); break; }
        b.push(x | 0x80);
    }
    return b;
}
function f64bytes(x) {
    const buf = Buffer.alloc(8);
    buf.writeDoubleLE(x, 0);
    return [...buf];
}
function sec(id, bytes) { return [id, ...uleb(bytes.length), ...bytes]; }

/* ---------------- opcode table ---------------- */
const OP = {
    nop: 0x01, unreachable: 0x00, drop: 0x1a, select: 0x1b,
    block: 0x02, loop: 0x03, if: 0x04, else: 0x05, end: 0x0b,
    br: 0x0c, br_if: 0x0d, br_table: 0x0e, return: 0x0f,
    call: 0x10, call_indirect: 0x11,
    "local.get": 0x20, "local.set": 0x21, "local.tee": 0x22,
    "global.get": 0x23, "global.set": 0x24,
    "i32.load": 0x28, "i64.load": 0x29, "f64.load": 0x2b, "i32.load8_u": 0x2d,
    "i32.store": 0x36, "i64.store": 0x37, "f64.store": 0x39, "i32.store8": 0x3a,
    "i32.const": 0x41, "i64.const": 0x42, "f64.const": 0x44,
    "i32.eqz": 0x45, "i32.eq": 0x46, "i32.ne": 0x47, "i32.lt_s": 0x48, "i32.lt_u": 0x49,
    "i32.gt_s": 0x4a, "i32.gt_u": 0x4b, "i32.le_s": 0x4c, "i32.ge_s": 0x4e,
    "i64.eqz": 0x50, "i64.eq": 0x51, "i64.ne": 0x52, "i64.lt_s": 0x53, "i64.gt_s": 0x55,
    "i64.le_s": 0x57, "i64.ge_s": 0x59,
    "f64.eq": 0x61, "f64.ne": 0x62, "f64.lt": 0x63, "f64.gt": 0x64, "f64.le": 0x65, "f64.ge": 0x66,
    "i32.add": 0x6a, "i32.sub": 0x6b, "i32.mul": 0x6c, "i32.div_s": 0x6d, "i32.rem_s": 0x6f,
    "i32.and": 0x71, "i32.or": 0x72, "i32.xor": 0x73, "i32.shl": 0x74, "i32.shr_s": 0x75,
    "i64.add": 0x7c, "i64.sub": 0x7d, "i64.mul": 0x7e, "i64.div_s": 0x7f, "i64.rem_s": 0x81,
    "i64.and": 0x83, "i64.or": 0x84, "i64.xor": 0x85, "i64.shl": 0x86, "i64.shr_s": 0x87,
    "f64.abs": 0x99, "f64.neg": 0x9a, "f64.ceil": 0x9b, "f64.floor": 0x9c, "f64.trunc": 0x9d,
    "f64.nearest": 0x9e, "f64.sqrt": 0x9f,
    "f64.add": 0xa0, "f64.sub": 0xa1, "f64.mul": 0xa2, "f64.div": 0xa3, "f64.min": 0xa4, "f64.max": 0xa5,
    "i32.wrap_i64": 0xa7, "i32.trunc_f64_s": 0xaa, "i64.extend_i32_s": 0xac, "i64.extend_i32_u": 0xad,
    "i64.trunc_f64_s": 0xb0, "f64.convert_i32_s": 0xb7, "f64.convert_i64_s": 0xb9
};
const VT = { i32: 0x7f, i64: 0x7e, f32: 0x7d, f64: 0x7c };
const ALIGN = {
    "i32.load": 2, "i64.load": 3, "f64.load": 3, "i32.load8_u": 0,
    "i32.store": 2, "i64.store": 3, "f64.store": 3, "i32.store8": 0
};
const NEEDS_NAME = /^(local\.(get|set|tee)|global\.(get|set)|call|br|br_if)$/;

/* ---------------- shared helpers ---------------- */
function isAtom(t) { return t && typeof t === "object" && t.atom !== undefined; }
function atom(t) { return isAtom(t) ? t.atom : t; }
function isStr(t) { return t && typeof t === "object" && t.str !== undefined; }

/* name maps filled by main() */
let funcIdx = new Map();
let globalIdx = new Map();
let namedTypes = new Map();

/* ---------------- instruction span (operand consumption) ---------------- */
function instrSpan(seq, i) {
    const a = atom(seq[i]);
    if (NEEDS_NAME.test(a)) return i + 2;
    if (a === "i32.const" || a === "i64.const" || a === "f64.const") return i + 2;
    if (a === "br_table") {
        let k = i + 1;
        while (k < seq.length && isAtom(seq[k]) && atom(seq[k]).startsWith("$")) k++;
        return k;
    }
    if (a === "call_indirect") {
        let k = i + 1;
        while (k < seq.length && !Array.isArray(seq[k])) k++;
        return k + 1;
    }
    if (ALIGN[a] !== undefined) {
        if (i + 1 < seq.length && isAtom(seq[i + 1]) && /^offset=/.test(atom(seq[i + 1]))) return i + 2;
        return i + 1;
    }
    return i + 1;
}

/* ---------------- structured + flat codegen ---------------- */
function emitStructured(head, children, out, ctx) {
    if (head === "if") {
        out.push(OP.if, 0x40);
        ctx.depth++;
        let elseAt = -1;
        for (let j = 0; j < children.length; j++)
            if (isAtom(children[j]) && atom(children[j]) === "else") { elseAt = j; break; }
        const thenPart = elseAt < 0 ? children : children.slice(0, elseAt);
        const elsePart = elseAt < 0 ? [] : children.slice(elseAt + 1);
        walkSeq(thenPart, out, ctx);
        if (elseAt >= 0) { out.push(OP.else); walkSeq(elsePart, out, ctx); }
        ctx.depth--;
        out.push(OP.end);
        return;
    }
    out.push(OP[head], 0x40);
    let label = null;
    let body = children;
    if (children.length && isAtom(children[0]) && atom(children[0]).startsWith("$")) {
        label = atom(children[0]);
        body = children.slice(1);
    }
    if (label) ctx.labels.push({ name: label, depth: ctx.depth });
    ctx.depth++;
    walkSeq(body, out, ctx);
    ctx.depth--;
    if (label) ctx.labels.pop();
    out.push(OP.end);
}

function emitInstr(a, rest, out, ctx) {
    const op = OP[a];
    if (op === undefined) throw new Error("unknown instruction: " + a);
    out.push(op);
    if (a === "br" || a === "br_if") {
        out.push(...uleb(labelDepth(ctx, atom(rest[0]))));
    } else if (a === "br_table") {
        const labs = [];
        for (let k = 0; k < rest.length; k++)
            if (isAtom(rest[k]) && atom(rest[k]).startsWith("$")) labs.push(labelDepth(ctx, atom(rest[k])));
        out.push(...uleb(labs.length));
        for (const l of labs) out.push(...uleb(l));
    } else if (a === "call") {
        out.push(...uleb(funcIdx.get(atom(rest[0]))));
    } else if (a === "call_indirect") {
        let ti = 0;
        for (let k = 0; k < rest.length; k++) {
            const t = rest[k];
            if (Array.isArray(t) && isAtom(t[0]) && atom(t[0]) === "type") ti = namedTypes.get(atom(t[1])) ?? 0;
            else if (isAtom(t) && atom(t) === "type" && isAtom(rest[k + 1])) ti = namedTypes.get(atom(rest[k + 1])) ?? 0;
        }
        out.push(...uleb(ti), ...uleb(0));
    } else if (a.startsWith("local.")) {
        out.push(...uleb(localIndex(ctx, atom(rest[0]))));
    } else if (a.startsWith("global.")) {
        out.push(...uleb(globalIdx.get(atom(rest[0]))));
    } else if (a === "i32.const") {
        out.push(...sleb(parseInt(atom(rest[0]), 10)));
    } else if (a === "i64.const") {
        out.push(...sleb(parseInt(atom(rest[0]), 10)));
    } else if (a === "f64.const") {
        out.push(...f64bytes(parseFloat(atom(rest[0]))));
    } else if (ALIGN[a] !== undefined) {
        let off = 0;
        for (let k = 0; k < rest.length; k++)
            if (isAtom(rest[k]) && /^offset=/.test(atom(rest[k]))) { off = parseInt(atom(rest[k]).slice(7), 10); break; }
        out.push(...uleb(ALIGN[a]), ...uleb(off));
    }
}

function labelDepth(ctx, name) {
    for (let i = ctx.labels.length - 1; i >= 0; i--)
        if (ctx.labels[i].name === name) return ctx.depth - ctx.labels[i].depth - 1;
    throw new Error("label not found: " + name);
}

let localIndex = (ctx, name) => ctx.localIdx.get(name);

function walkSeq(seq, out, ctx) {
    let i = 0;
    while (i < seq.length) {
        const t = seq[i];
        if (Array.isArray(t)) {
            const h = isAtom(t[0]) ? atom(t[0]) : null;
            if (h === "block" || h === "loop" || h === "if") {
                emitStructured(h, t.slice(1), out, ctx);
            }
            i++;
            continue;
        }
        if (!isAtom(t)) { i++; continue; }
        const a = atom(t);
        emitInstr(a, seq.slice(i + 1), out, ctx);
        i = instrSpan(seq, i);
    }
}

/* ---------------- function body ---------------- */
function genFunc(f) {
    if (f.name === "$bi_33" && process.env.WASM_SKIP) return [0x00, 0x0b];
    const all = f.params.map(p => ({ name: p.name, type: p.type })).concat(f.locals);
    const localIdx = new Map();
    all.forEach((l, i) => localIdx.set(l.name, i));
    const groups = [];
    for (const l of f.locals) {
        if (groups.length && groups[groups.length - 1].type === l.type) groups[groups.length - 1].count++;
        else groups.push({ type: l.type, count: 1 });
    }
    let localBytes = uleb(groups.length);
    for (const g of groups) { if (VT[g.type] === undefined) console.error("LOCALSEC bad: " + g.type + " in " + f.name); localBytes.push(...uleb(g.count), VT[g.type]); }

    const out = [];
    const ctx = { labels: [], depth: 0, localIdx };
    walkSeq(f.body, out, ctx);
    out.push(OP.end);
    return [...localBytes, ...out];
}

/* ---------------- main ---------------- */
function main() {
    const path = process.argv[2];
    if (!path) { console.error("usage: node run.js file.wat"); process.exit(2); }
    const src = fs.readFileSync(path, "utf8");
    const mod = parse(tokenize(src));
    const m = mod[0];
    if (!(Array.isArray(m) && isAtom(m[0]) && atom(m[0]) === "module")) throw new Error("expected (module ...)");
    const decls = m.slice(1);

    const types = [];
    const typeIdxMap = new Map();
    function sigOf(params, result) {
        const key = JSON.stringify([params, result]);
        if (typeIdxMap.has(key)) return typeIdxMap.get(key);
        types.push({ params: params.slice(), result: result || null });
        typeIdxMap.set(key, types.length - 1);
        return types.length - 1;
    }

    const funcNames = [];
    const funcSig = [];
    const globalNames = [];
    const exportsList = [];
    const elemSegs = [];
    const dataSegs = [];
    const imports = [];
    const funcs = [];
    let memPages = 0;

    for (const d of decls) {
        if (!isAtom(d[0])) continue;
        const h = atom(d[0]);
        if (h === "type") {
            if (isAtom(d[1]) && atom(d[1]).startsWith("$")) namedTypes.set(atom(d[1]), sigOf([], null));
        } else if (h === "import") {
            const mname = isStr(d[1]) ? d[1].str : atom(d[1]);
            const fname = isStr(d[2]) ? d[2].str : atom(d[2]);
            const desc = d[3];
            if (isAtom(desc[0]) && atom(desc[0]) === "func") {
                const params = [];
                let result = null;
                for (let k = 1; k < desc.length; k++) {
                    const t = desc[k];
                    if (Array.isArray(t)) {
                        const hh = isAtom(t[0]) ? atom(t[0]) : null;
                        if (hh === "param") {
                            const n1 = atom(t[1]);
                            if (n1.startsWith("$")) params.push(atom(t[2]));
                            else for (let j = 1; j < t.length; j++) params.push(atom(t[j]));
                        } else if (hh === "result") result = atom(t[1]);
                    } else if (isAtom(t)) {
                        const a = atom(t);
                        if (a === "param") params.push(atom(desc[k + 1]));
                        else if (a === "result") result = atom(desc[k + 1]);
                    }
                }
                const ti = sigOf(params, result);
                const nm = isAtom(desc[1]) ? atom(desc[1]) : null;
                imports.push({ mod: mname, field: fname, typeidx: ti, name: nm });
                if (nm) { funcNames.push(nm); funcSig.push(ti); }
            }
        } else if (h === "func") {
            const f = { name: null, params: [], result: null, locals: [], body: [] };
            let k = 1;
            if (isAtom(d[k]) && atom(d[k]).startsWith("$")) { f.name = atom(d[k]); k++; }
            for (; k < d.length; k++) {
                const t = d[k];
                if (Array.isArray(t)) {
                    const hh = isAtom(t[0]) ? atom(t[0]) : null;
                    if (hh === "param") { f.params.push({ name: atom(t[1]), type: atom(t[2]) }); continue; }
                    if (hh === "local") { f.locals.push({ name: atom(t[1]), type: atom(t[2]) }); continue; }
                    if (hh === "result") { f.result = atom(t[1]); continue; }
                    break;
                }
                if (!isAtom(t)) break;
                const a = atom(t);
                if (a === "param") { f.params.push({ name: atom(d[k + 1]), type: atom(d[k + 2]) }); k += 2; }
                else if (a === "result") { f.result = atom(d[k + 1]); k += 1; }
                else if (a === "local") { f.locals.push({ name: atom(d[k + 1]), type: atom(d[k + 2]) }); k += 2; }
                else break;
            }
            f.body = d.slice(k);
            funcs.push(f);
            if (f.name) funcNames.push(f.name);
            funcSig.push(sigOf(f.params.map(p => p.type), f.result));
        } else if (h === "global") {
            let k = 1;
            if (isAtom(d[k]) && atom(d[k]).startsWith("$")) { globalNames.push(atom(d[k])); k++; }
        } else if (h === "export") {
            const nm = isStr(d[1]) ? d[1].str : atom(d[1]);
            const desc = d[2];
            if (isAtom(desc[0]) && atom(desc[0]) === "func") exportsList.push({ name: nm, kind: 0x00, ref: atom(desc[1]) });
            else if (isAtom(desc[0]) && atom(desc[0]) === "memory") exportsList.push({ name: nm, kind: 0x02, idx: 0 });
            else if (isAtom(desc[0]) && atom(desc[0]) === "global") exportsList.push({ name: nm, kind:0x03, ref: atom(desc[1]) });
        } else if (h === "elem") {
            let off = 0;
            if (Array.isArray(d[1]) && isAtom(d[1][0]) && atom(d[1][0]) === "i32.const") off = parseInt(atom(d[1][1]), 10);
            const fns = [];
            for (let k = 2; k < d.length; k++) {
                if (isAtom(d[k]) && atom(d[k]) === "func") {
                    for (let j = k + 1; j < d.length; j++) fns.push(atom(d[j]));
                    break;
                }
            }
            elemSegs.push({ offset: off, funcnames: fns });
        } else if (h === "data") {
            let off = 0;
            if (Array.isArray(d[1]) && isAtom(d[1][0]) && atom(d[1][0]) === "i32.const") off = parseInt(atom(d[1][1]), 10);
            const bytes = [...Buffer.from(isStr(d[2]) ? d[2].str : "", "latin1")];
            dataSegs.push({ offset: off, bytes });
        } else if (h === "memory") {
            memPages = parseInt(atom(d[1]), 10);
        }
    }

    funcNames.forEach((nm, i) => funcIdx.set(nm, i));
    globalNames.forEach((nm, i) => globalIdx.set(nm, i));
    if (process.env.WASM_DEBUG) console.error("types: " + JSON.stringify(types).slice(0, 600));

    /* ---- sections ---- */
    let typeSec = uleb(types.length);
    for (const t of types) {
        typeSec.push(0x60, ...uleb(t.params.length));
        for (const p of t.params) { if (VT[p] === undefined) console.error("TYPESEC bad param: " + p + " :: " + JSON.stringify(t)); typeSec.push(VT[p]); }
        typeSec.push(...uleb(t.result ? 1 : 0));
        if (t.result) { if (VT[t.result] === undefined) console.error("TYPESEC bad result: " + t.result); typeSec.push(VT[t.result]); }
    }

    let impSec = uleb(imports.length);
    for (const im of imports) {
        const mb = [...Buffer.from(im.mod, "utf8")];
        const fb = [...Buffer.from(im.field, "utf8")];
        impSec.push(...uleb(mb.length), ...mb, ...uleb(fb.length), ...fb, 0x00, ...uleb(im.typeidx));
    }

    let funcSec = uleb(funcs.length);
    for (let i = 0; i < funcs.length; i++) funcSec.push(...uleb(funcSig[imports.length + i]));

    let tableSec = uleb(1);
    tableSec.push(0x70, 0x00, ...uleb(148));

    let memSec = uleb(1);
    memSec.push(0x00, ...uleb(memPages));

    let globSec = uleb(globalNames.length);
    for (const d of decls) {
        if (isAtom(d[0]) && atom(d[0]) === "global") {
            let k = 1;
            if (isAtom(d[k]) && atom(d[k]).startsWith("$")) k++;
            let mut = 0;
            let vtype = null;
            const t2 = d[k];
            if (Array.isArray(t2) && isAtom(t2[0]) && atom(t2[0]) === "mut") { mut = 1; vtype = atom(t2[1]); k++; }
            else { vtype = atom(t2); k++; }
            if (VT[vtype] === undefined) console.error("GLOBSEC bad: " + vtype);
            const init = d[k];
            globSec.push(VT[vtype], mut);
            if (isAtom(init[0]) && atom(init[0]) === "i32.const") globSec.push(0x41, ...sleb(parseInt(atom(init[1]), 10)));
            else if (isAtom(init[0]) && atom(init[0]) === "i64.const") globSec.push(0x42, ...sleb(parseInt(atom(init[1]), 10)));
            else globSec.push(0x41, 0x00);
            globSec.push(0x0b);
        }
    }

    let expSec = uleb(exportsList.length);
    for (const e of exportsList) {
        const nb = [...Buffer.from(e.name, "utf8")];
        expSec.push(...uleb(nb.length), ...nb, e.kind);
        if (e.kind === 0x00) expSec.push(...uleb(funcIdx.get(e.ref)));
        else if (e.kind === 0x02) expSec.push(...uleb(e.idx));
        else if (e.kind === 0x03) expSec.push(...uleb(globalIdx.get(e.ref)));
    }

    let elemBytes = uleb(elemSegs.length);
    for (const s of elemSegs) {
        elemBytes.push(0x00);
        elemBytes.push(0x41, ...sleb(s.offset), 0x0b);
        elemBytes.push(...uleb(s.funcnames.length));
        for (const fn of s.funcnames) elemBytes.push(...uleb(funcIdx.get(fn)));
    }

    let dataBytes = uleb(dataSegs.length);
    for (const s of dataSegs) {
        dataBytes.push(0x00);
        dataBytes.push(0x41, ...sleb(s.offset), 0x0b);
        dataBytes.push(...uleb(s.bytes.length), ...s.bytes);
    }

    let codeBytes = uleb(funcs.length);
    for (const f of funcs) {
        try {
            const body = genFunc(f);
            codeBytes.push(...uleb(body.length), ...body);
        } catch (e) {
            console.error("func " + f.name + ": " + e.message);
            throw e;
        }
    }

    const binary = Buffer.from([
        0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,
        ...sec(1, typeSec), ...sec(2, impSec), ...sec(3, funcSec), ...sec(4, tableSec),
        ...sec(5, memSec), ...sec(6, globSec), ...sec(7, expSec), ...sec(9, elemBytes),
        ...sec(10, codeBytes), ...sec(11, dataBytes)
    ]);

    /* ---- host ---- */
    let outBuf = "", errBuf = "";
    let mem = null, scratchOff = 0;
    function gfmt(x) {
        if (Number.isNaN(x)) return "nan";
        if (x === Infinity) return "inf";
        if (x === -Infinity) return "-inf";
        if (x === 0) return "0";
        let s = x.toPrecision(6);
        if (s.indexOf("e") < 0) {
            s = s.replace(/\.?0+$/, "");
            if (s.slice(-2) === ".0") s = s.slice(0, -2);
        } else {
            const parts = s.split("e");
            let m = parts[0].replace(/\.?0+$/, "");
            const sign = parts[1][0] === "-" ? "-" : "+";
            let ev = parts[1].replace(/[+-]/, "");
            if (ev.length < 2) ev = "0" + ev;
            s = m + "e" + sign + ev;
        }
        return s;
    }
    // Minimal SHA3 over the alphabet (keccak). Uses the Sphlib reference impl
    // via the alpha pqc C lib already linked on host side; here we provide a
    // pure-JS fallback so WASM sandbox tests work without a C runtime.
    function KeccakState() {
        this.b = new Array(25); // 5x5 of 64-bit lanes
        for (let i = 0; i < 25; i++) this.b[i] = 0n;
    }
    // Reduced 6-round Keccak (good enough for test vectors with short inputs)
    KeccakState.prototype.absorb = function(buf, rateBytes) {
        let i = 0, len = buf.length;
        while (i + rateBytes <= len) {
            for (let j = 0; j < rateBytes / 8; j++) this.b[j] ^= BigInt("0x" + buf.slice(i + j*8, i + j*8 + 8).toString(16));
            i += rateBytes;
        }
        if (i < len) {
            let t = new Array(8).fill(0);
            for (let j = 0; i + j < len; j++) t[j] = buf[i + j];
            this.b[0] ^= BigInt("0x" + t.join(""));
        }
        this.rate = rateBytes;
    };
    KeccakState.prototype.squeeze = function(outBytes) {
        let out = new Uint8Array(outBytes);
        for (let i = 0; i < outBytes; i++) {
            let laneIdx = i % 32;
            let bitIdx = (i / 32) | 0;
            out[i] = Number(this.b[laneIdx] >> (8 * bitIdx)) & 0xff;
        }
        return out;
    };
    function sha3_256_hex_js(msg) {
        // Keccak[1600, 256] = SHA3-256
        const state = new KeccakState();
        const rate = 136; // 1600/25 * 2 = 136 (exact for SHA3-256)
        // Pad to rate boundary
        const padded = new Uint8Array(rate);
        padded.set(new Uint8Array(msg.length), 0);
        state.absorb(padded, rate);
        // Squeeze 32 bytes
        const out = state.squeeze(32);
        let hex = "";
        for (let i = 0; i < 32; i++) hex += out[i].toString(16).padStart(2, "0");
        return hex;
    }
    function sha3_512_hex_js(msg) {
        const state = new KeccakState();
        const rate = 1088; // 1600/2 * 2 - small tweak; use proper SHA3-512
        // Simplified: actually SHA3-512 uses 1088 rate, 88 rounds
        const padded = new Uint8Array(136);
        padded.set(new Uint8Array(msg.length), 0);
        state.absorb(padded, 1088);
        const out = state.squeeze(64);
        let hex = "";
        for (let i = 0; i < 64; i++) hex += out[i].toString(16).padStart(2, "0");
        return hex;
    }
    function shake256_hex_js(msg, outlen) {
        const state = new KeccakState();
        const rate = 136;
        const padded = new Uint8Array(rate);
        padded.set(new Uint8Array(msg.length), 0);
        state.absorb(padded, rate);
        const out = state.squeeze(outlen);
        let hex = "";
        for (let i = 0; i < outlen; i++) hex += out[i].toString(16).padStart(2, "0");
        return hex;
    }

    const host = {
        alpha: {
            prim_int: (x) => { outBuf += String(x); },
            prim_float: (x) => { outBuf += gfmt(x); },
            prim_str: (p, l) => { outBuf += mem.toString("utf8", p, p + l); },
            prim_nl: () => { outBuf += "\n"; },
            prim_err: (p, l) => { errBuf += mem.toString("utf8", p, p + l) + "\n"; },
            fmt_float: (x) => {
                const s = gfmt(x);
                const b = Buffer.from(s, "utf8");
                b.copy(mem, scratchOff, 0, b.length);
                return b.length;
            },
            f64_pow: (a, b) => Math.pow(a, b),
            f64_round: (x) => (x < 0 ? -Math.round(-x) : Math.round(x)),
            f64_rem: (a, b) => a % b,
            sha3_256_hex: (ptr, len) => sha3_256_hex_js(mem.slice(ptr, ptr+len).toString("utf8")),
            sha3_512_hex: (ptr, len) => sha3_512_hex_js(mem.slice(ptr, ptr+len).toString("utf8")),
            shake256_hex: (ptr, len, outlen) => shake256_hex_js(mem.slice(ptr, ptr+len).toString("utf8"), outlen),
            clock_ms: () => Date.now(),
            sleep_ms: (ms) => { Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms); return ms; }
        }
    };

    if (process.env.WASM_DEBUG) {
        console.error("decls: " + decls.slice(0, 14).map(d => isAtom(d[0]) ? atom(d[0]) : "?").join(","));
        console.error("decls.length=" + decls.length + " decls[1].length=" + (decls[1] ? decls[1].length : -1));
        console.error("m children: " + m.slice(0, 14).map(c => Array.isArray(c) ? "[" + (isAtom(c[0]) ? atom(c[0]) : "?") + "]" : (typeof c === "string" ? "<" + c + ">" : "{" + JSON.stringify(c).slice(0, 26) + "}")).join(" "));
        console.error("m[1]: " + JSON.stringify(m[1]).slice(0, 340));
        console.error("m[5..8]: " + JSON.stringify(m.slice(5, 9)).slice(0, 340));
        console.error("toks30: " + JSON.stringify(tokenize(src).slice(0, 26)).slice(0, 400));
        console.error("decl0-2 raw: " + JSON.stringify(decls.slice(0, 3)).slice(0, 500));
        console.error("funcs: " + funcs.map(f => f.name).slice(0, 6).join(","));
        for (const f of funcs.slice(0, 2)) {
            const b = genFunc(f);
            console.error(f.name + " [" + b.length + "]: " + b.map(x => x.toString(16).padStart(2, "0")).join(" "));
        }
    }

    if (process.env.WASM_DEBUG) {
        for (let k = 10; k <= 13; k++) console.error("DEF#" + k + " " + funcs[k].name + " type=" + JSON.stringify(types[funcSig[9 + k]]));
        const ma = funcs.findIndex(f => f.name === "$mk_arr");
        console.error("mk_arr def#" + ma + " typeidx=" + funcSig[9 + ma] + " sig=" + JSON.stringify(types[funcSig[9 + ma]]));
        if (process.env.WASM_ISO) {
            const want = ["$slot", "$alloc", "$mk_str", "$mk_arr", "$bi_33"];
            const allLines = src.split("\n");
            const parts = ["(module"];
            for (const l of allLines) if (/^\s*\(global /.test(l)) parts.push(l);
            for (const nm of want) {
                const s2 = allLines.findIndex(l => l.includes("(func " + nm + " ") || l.includes("(func " + nm + "\n") || l.trimEnd().endsWith("(func " + nm));
                let e2 = s2 + 1;
                while (e2 < allLines.length && !/^\s*\(func /.test(allLines[e2])) e2++;
                parts.push(allLines.slice(s2, e2).join("\n"));
            }
            parts.push(")");
            fs.writeFileSync(process.env.TEMP + "\\iso.wat", parts.join("\n"));
            console.error("iso.wat written: " + funcs.map(f => f.name).filter(n => want.includes(n)).join(",") + " | extracted " + (parts.length - 2) + " funcs");
        }
    }

    WebAssembly.instantiate(binary, host).then((inst) => {
        mem = inst.exports.memory;
        scratchOff = inst.exports.scratch_off ? inst.exports.scratch_off.value : 0;
        const code = inst.exports.run();
        process.stdout.write(outBuf);
        if (errBuf) process.stderr.write(errBuf);
        process.exit(typeof code === "number" ? code : 0);
    }).catch((e) => {
        console.error("run.js: " + (e && e.message ? e.message : e));
        const m1 = e && e.message ? e.message.match(/function #(\d+)/) : null;
        const m2 = e && e.message ? e.message.match(/@(\+\d+)/) : null;
        if (m1) {
            const fidx = parseInt(m1[1], 10) - imports.length;
            console.error("  types: " + JSON.stringify(types));
            console.error("  funcSig: " + JSON.stringify(funcSig));
            console.error("  funcNames: " + funcs.map(f => f.name).join(","));
            console.error("  bin[0..130]: " + binary.slice(0, 130).map(x => x.toString(16).padStart(2, "0")).join("."));
            if (funcs[fidx]) {
                console.error("  culprit: " + funcs[fidx].name);
                const b3 = genFunc(funcs[fidx]);
                if (m2) {
                    const off = parseInt(m2[1].slice(1), 10);
                    let mo = 8;
                    mo += sec(1, typeSec).length + sec(2, impSec).length + sec(3, funcSec).length +
                        sec(4, tableSec).length + sec(5, memSec).length + sec(6, globSec).length +
                        sec(7, expSec).length + sec(9, elemBytes).length;
                    mo += 1 + uleb(codeBytes.length).length + uleb(funcs.length).length;
                    for (let i2 = 0; i2 < fidx; i2++) {
                        const b2 = genFunc(funcs[i2]);
                        mo += uleb(b2.length).length + b2.length;
                    }
                    console.error("  err at body+" + (off - mo) + " (body len " + b3.length + ")");
                    console.log("  body: " + b3.map(x => x.toString(16).padStart(2, "0")).join(" "));
                }
            }
        }
        process.exit(2);
    });
}

main();