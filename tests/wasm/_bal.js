"use strict";
const fs = require("fs");
const s = fs.readFileSync(process.argv[2], "utf8");
const lines = s.split("\n");

function balOf(region) {
    let bal = 0, inStr = false;
    for (const line of region) {
        let i = 0;
        while (i < line.length) {
            const c = line[i];
            if (!inStr && c === ";") break;
            if (inStr) {
                if (c === "\\") { i += 2; continue; }
                if (c === '"') inStr = false;
                i++;
                continue;
            }
            if (c === '"') { inStr = true; i++; continue; }
            if (c === "(") bal++;
            if (c === ")") bal--;
            i++;
        }
    }
    return bal;
}

/* region = from one "(func $x" / "(import" / "(elem" / "(data" line to the next */
let start = -1, name = "?";
const bad = [];
for (let li = 0; li <= lines.length; li++) {
    const isBoundary = li === lines.length ||
        /^  \((func|import|elem|data|memory|table|global|export|type) /.test(lines[li]);
    if (isBoundary) {
        if (start >= 0) {
            const b = balOf(lines.slice(start, li));
            if (b !== 0) bad.push(name + " @" + (start + 1) + " bal=" + b);
        }
        start = li;
        if (li < lines.length) {
            const m = lines[li].match(/^\s*\((\w+)\s+(\$[\w]+)/);
            name = m ? m[2] : lines[li].trim().slice(0, 20);
        }
    }
}
console.log(bad.length ? bad.join("\n") : "all balanced");