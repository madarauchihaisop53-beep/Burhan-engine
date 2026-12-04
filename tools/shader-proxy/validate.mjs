// Scratch validator (NOT part of the repo): GLSL ES 3.00 -> SPIR-V proxy check.
// glslang's ES path only emits SPIR-V. Mechanical, semantics-preserving adaptations:
//   1. #version 300 es -> 310 es (SPIR-V needs >= 310)
//   2. layout(location=N) on every user in/out
//   3. layout(binding=N) on every sampler and every uniform block
//   4. each loose non-opaque uniform is wrapped in its own std140 block (names unchanged)
// This checks syntax, types and most semantics. It is NOT a GLES 3.00 driver compile.
import glslangFactory from '@webgpu/glslang';
import fs from 'node:fs';
import path from 'node:path';
const glslang = glslangFactory();
const dir = process.argv[2];
const files = process.argv.slice(3);
const SAMPLER = /^uniform\s+((?:i|u)?sampler\w+)\s+(\w+)\s*;/;
const LOOSE = /^uniform\s+((?:bool|int|uint|float|i?vec[234]|u?vec[234]|mat[234]|mat[234]x[234])\s+(\w+)(\[\d+\])?)\s*;/;
const BLOCK = /^layout\s*\(([^)]*)\)\s*uniform\s/;
let failures = 0;
for (const f of files) {
  const name = path.basename(f);
  const stage = name.endsWith('.vert') ? 'vertex' : 'fragment';
  let src = fs.readFileSync(path.join(dir, f), 'utf8');
  if (!/^#version 300 es/m.test(src)) { console.log(`SKIP  ${name}: not ES 3.00`); continue; }
  src = src.replace(/^#version 300 es/m, '#version 310 es');
  let loc = 0;
  let bind = 0;
  const lines = src.split('\n').map((line) => {
    const t = line.trim();
    if (/^(in|out)\s+/.test(t) && !t.startsWith('layout')) {
      return line.replace(/^(\s*)(in|out)\s+/, `$1layout(location = ${loc++}) $2 `);
    }
    let m = t.match(SAMPLER);
    if (m) return line.replace(/uniform\s+/, `layout(binding = ${bind++}) uniform `);
    m = t.match(LOOSE);
    if (m) return `${line.match(/^\s*/)[0]}layout(std140, binding = ${bind++}) uniform UB_${m[2]} { ${m[1].replace(/\s*\[\d+\]$/, '')}${m[3] ?? ''}; };`;
    if (BLOCK.test(t) && !/binding/.test(t)) {
      return line.replace(/layout\s*\(/, `layout(binding = ${bind++}, `);
    }
    return line;
  });
  src = lines.join('\n');
  try {
    glslang.compileGLSL(src, stage);
    console.log(`OK    ${name} (${stage}; io=${loc} bindings=${bind})`);
  } catch (e) {
    failures++;
    console.log(`FAIL  ${name} (${stage}): ${String(e).slice(0, 200)}`);
  }
}
console.log(failures === 0 ? 'ALL OK' : `${failures} FAILED`);
process.exit(failures === 0 ? 0 : 1);
