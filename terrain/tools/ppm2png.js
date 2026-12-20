#!/usr/bin/env node
/*
 * ppm2png.js —— PGM/PPM -> PNG + 滑块扫描拼版（纯 node，内置 zlib，无第三方依赖）
 *
 * 用法：
 *   node ppm2png.js <outdir>
 *
 * 读书笔记（为什么能不用任何库做 PNG）：
 *   PNG 的像素数据是一个 zlib 流，里面放的是"每行以 filter 字节(0=none)开头"的
 *   RGB 字节序列。node 自带 zlib.deflateSync，所以自己拼 IDAT 就够了。
 *   文件结构是若干 chunk：
 *     IHDR(宽 高 位深 颜色类型 压缩 滤波 隔行) -> IDAT(zlib 流) -> IEND
 *   颜色类型 2 = 真彩色 RGB，位深 8。
 *   CRC32 必须正确，否则图片查看器会直接拒绝文件。
 *
 * 产出：
 *   gray_octaves1.png / gray_octaves4.png / terrain_default.png   —— 512x512 原尺寸
 *   slider_scan.png  —— 3 列(persistence) × 4 行(octaves) 的缩略图对照，每格带标签
 */

'use strict';

const fs = require('fs');
const path = require('path');
const zlib = require('zlib');

/* ---------------- PNG 编码 ---------------- */

const CRC_TABLE = (() => {
  const t = new Int32Array(256);
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
    t[n] = c;
  }
  return t;
})();

function crc32(buf) {
  let c = -1;
  for (let i = 0; i < buf.length; i++) c = CRC_TABLE[(c ^ buf[i]) & 0xff] ^ (c >>> 8);
  return (c ^ -1) >>> 0;
}

function chunk(type, data) {
  const len = Buffer.alloc(4);
  len.writeUInt32BE(data.length, 0);
  const typeBuf = Buffer.from(type, 'ascii');
  const body = Buffer.concat([typeBuf, data]);
  const crc = Buffer.alloc(4);
  crc.writeUInt32BE(crc32(body), 0);
  return Buffer.concat([len, body, crc]);
}

/** rgb: Buffer，长度 = w*h*3 */
function encodePng(w, h, rgb) {
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(w, 0);
  ihdr.writeUInt32BE(h, 4);
  ihdr[8] = 8;   // bit depth
  ihdr[9] = 2;   // color type 2 = RGB
  ihdr[10] = 0;  // compression: deflate
  ihdr[11] = 0;  // filter method
  ihdr[12] = 0;  // interlace: none

  // 每行前加一个 filter 字节 0（None）
  const stride = w * 3;
  const raw = Buffer.alloc((stride + 1) * h);
  for (let y = 0; y < h; y++) {
    raw[y * (stride + 1)] = 0;
    rgb.copy(raw, y * (stride + 1) + 1, y * stride, y * stride + stride);
  }
  const idat = zlib.deflateSync(raw, { level: 9 });

  return Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
    chunk('IHDR', ihdr),
    chunk('IDAT', idat),
    chunk('IEND', Buffer.alloc(0)),
  ]);
}

/* ---------------- PNM 读取（P5 灰度 / P6 彩色） ---------------- */

function readPnm(file) {
  const buf = fs.readFileSync(file);
  // PNM 头：magic、宽、高、maxval，之间可以夹空白和 # 注释
  let pos = 0;
  const tokens = [];
  while (tokens.length < 4 && pos < buf.length) {
    const c = buf[pos];
    if (c === 0x23) {                       // '#': 跳过整行注释
      while (pos < buf.length && buf[pos] !== 0x0a) pos++;
      continue;
    }
    if (c === 0x20 || c === 0x09 || c === 0x0a || c === 0x0d) { pos++; continue; }
    let start = pos;
    while (pos < buf.length && ![0x20, 0x09, 0x0a, 0x0d].includes(buf[pos])) pos++;
    tokens.push(buf.toString('ascii', start, pos));
  }
  pos++; // 头后紧跟一个单字节空白
  const magic = tokens[0];
  const w = parseInt(tokens[1], 10);
  const h = parseInt(tokens[2], 10);
  const maxval = parseInt(tokens[3], 10);
  if (maxval !== 255) throw new Error(`${file}: only maxval=255 supported, got ${maxval}`);
  if (magic !== 'P5' && magic !== 'P6') throw new Error(`${file}: unsupported magic ${magic}`);

  const ch = magic === 'P6' ? 3 : 1;
  const need = w * h * ch;
  if (buf.length - pos < need) {
    throw new Error(`${file}: truncated pixel data (have ${buf.length - pos}, need ${need})`);
  }
  return { w, h, ch, data: buf.subarray(pos, pos + need) };
}

/** 统一取成 RGB Buffer */
function toRgb(pnm) {
  if (pnm.ch === 3) return Buffer.from(pnm.data);
  const out = Buffer.alloc(pnm.w * pnm.h * 3);
  for (let i = 0; i < pnm.w * pnm.h; i++) {
    const g = pnm.data[i];
    out[i * 3] = g;
    out[i * 3 + 1] = g;
    out[i * 3 + 2] = g;
  }
  return out;
}

/* ---------------- 简单位图字（5x7 点阵，只有拼版标签用得上的字符） ---------------- */

// 每个字符 5 列 x 7 行，'#' 为点亮
const FONT = {
  '0': ['01110', '10001', '10011', '10101', '11001', '10001', '01110'],
  '1': ['00100', '01100', '00100', '00100', '00100', '00100', '01110'],
  '2': ['01110', '10001', '00001', '00010', '00100', '01000', '11111'],
  '3': ['11111', '00010', '00100', '00010', '00001', '10001', '01110'],
  '4': ['00010', '00110', '01010', '10010', '11111', '00010', '00010'],
  '5': ['11111', '10000', '11110', '00001', '00001', '10001', '01110'],
  '6': ['00110', '01000', '10000', '11110', '10001', '10001', '01110'],
  '7': ['11111', '00001', '00010', '00100', '01000', '01000', '01000'],
  '8': ['01110', '10001', '10001', '01110', '10001', '10001', '01110'],
  '9': ['01110', '10001', '10001', '01111', '00001', '00010', '01100'],
  'A': ['01110', '10001', '10001', '11111', '10001', '10001', '10001'],
  'B': ['11110', '10001', '10001', '11110', '10001', '10001', '11110'],
  'C': ['01110', '10001', '10000', '10000', '10000', '10001', '01110'],
  'D': ['11100', '10010', '10001', '10001', '10001', '10010', '11100'],
  'E': ['11111', '10000', '10000', '11110', '10000', '10000', '11111'],
  'F': ['11111', '10000', '10000', '11110', '10000', '10000', '10000'],
  'G': ['01110', '10001', '10000', '10111', '10001', '10001', '01111'],
  'H': ['10001', '10001', '10001', '11111', '10001', '10001', '10001'],
  'I': ['01110', '00100', '00100', '00100', '00100', '00100', '01110'],
  'J': ['00111', '00010', '00010', '00010', '00010', '10010', '01100'],
  'K': ['10001', '10010', '10100', '11000', '10100', '10010', '10001'],
  'L': ['10000', '10000', '10000', '10000', '10000', '10000', '11111'],
  'M': ['10001', '11011', '10101', '10101', '10001', '10001', '10001'],
  'N': ['10001', '11001', '10101', '10011', '10001', '10001', '10001'],
  'O': ['01110', '10001', '10001', '10001', '10001', '10001', '01110'],
  'P': ['11110', '10001', '10001', '11110', '10000', '10000', '10000'],
  'Q': ['01110', '10001', '10001', '10001', '10101', '10010', '01101'],
  'R': ['11110', '10001', '10001', '11110', '10100', '10010', '10001'],
  'S': ['01111', '10000', '10000', '01110', '00001', '00001', '11110'],
  'T': ['11111', '00100', '00100', '00100', '00100', '00100', '00100'],
  'U': ['10001', '10001', '10001', '10001', '10001', '10001', '01110'],
  'V': ['10001', '10001', '10001', '10001', '10001', '01010', '00100'],
  'W': ['10001', '10001', '10001', '10101', '10101', '11011', '10001'],
  'X': ['10001', '10001', '01010', '00100', '01010', '10001', '10001'],
  'Y': ['10001', '10001', '01010', '00100', '00100', '00100', '00100'],
  'Z': ['11111', '00001', '00010', '00100', '01000', '10000', '11111'],
  '.': ['00000', '00000', '00000', '00000', '00000', '01100', '01100'],
  '=': ['00000', '00000', '11111', '00000', '11111', '00000', '00000'],
  ' ': ['00000', '00000', '00000', '00000', '00000', '00000', '00000'],
  '%': ['11001', '11010', '00010', '00100', '01000', '01011', '10011'],
  '/': ['00001', '00010', '00010', '00100', '01000', '01000', '10000'],
  '-': ['00000', '00000', '00000', '11111', '00000', '00000', '00000'],
  ':': ['00000', '01100', '01100', '00000', '01100', '01100', '00000'],
};

/** 在 RGB canvas 上画文字，scale 为放大倍数 */
function drawText(cv, x0, y0, text, scale, color) {
  const [r, g, b] = color;
  let x = x0;
  for (const chRaw of String(text).toUpperCase()) {
    const glyph = FONT[chRaw] || FONT[' '];
    for (let gy = 0; gy < 7; gy++) {
      for (let gx = 0; gx < 5; gx++) {
        if (glyph[gy][gx] !== '1') continue;
        for (let sy = 0; sy < scale; sy++) {
          for (let sx = 0; sx < scale; sx++) {
            const px = x + gx * scale + sx;
            const py = y0 + gy * scale + sy;
            if (px < 0 || py < 0 || px >= cv.w || py >= cv.h) continue;
            const i = (py * cv.w + px) * 3;
            cv.data[i] = r;
            cv.data[i + 1] = g;
            cv.data[i + 2] = b;
          }
        }
      }
    }
    x += 6 * scale;
  }
}

function textWidth(text, scale) {
  return String(text).length * 6 * scale;
}

/* ---------------- 画布小工具 ---------------- */

function makeCanvas(w, h, bg) {
  const data = Buffer.alloc(w * h * 3);
  for (let i = 0; i < w * h; i++) {
    data[i * 3] = bg[0];
    data[i * 3 + 1] = bg[1];
    data[i * 3 + 2] = bg[2];
  }
  return { w, h, data };
}

function fillRect(cv, x0, y0, w, h, color) {
  const [r, g, b] = color;
  for (let y = y0; y < y0 + h; y++) {
    if (y < 0 || y >= cv.h) continue;
    for (let x = x0; x < x0 + w; x++) {
      if (x < 0 || x >= cv.w) continue;
      const i = (y * cv.w + x) * 3;
      cv.data[i] = r;
      cv.data[i + 1] = g;
      cv.data[i + 2] = b;
    }
  }
}

/** 把 src(RGB, sw x sh) 缩放绘制到 dst 的 (dx,dy) 处，尺寸 dw x dh（最近邻） */
function blitScaled(dst, src, sw, sh, dx, dy, dw, dh) {
  for (let y = 0; y < dh; y++) {
    const ty = dy + y;
    if (ty < 0 || ty >= dst.h) continue;
    const sy = Math.min(sh - 1, Math.floor((y * sh) / dh));
    for (let x = 0; x < dw; x++) {
      const tx = dx + x;
      if (tx < 0 || tx >= dst.w) continue;
      const sx = Math.min(sw - 1, Math.floor((x * sw) / dw));
      const si = (sy * sw + sx) * 3;
      const di = (ty * dst.w + tx) * 3;
      dst.data[di] = src[si];
      dst.data[di + 1] = src[si + 1];
      dst.data[di + 2] = src[si + 2];
    }
  }
}

/** 1 像素描边，方便看清每格边界 */
function strokeRect(cv, x0, y0, w, h, color) {
  fillRect(cv, x0, y0, w, 1, color);
  fillRect(cv, x0, y0 + h - 1, w, 1, color);
  fillRect(cv, x0, y0, 1, h, color);
  fillRect(cv, x0 + w - 1, y0, 1, h, color);
}

/* ---------------- 主流程 ---------------- */

function main() {
  const outdir = process.argv[2] || 'out';
  const read = (name) => readPnm(path.join(outdir, name));
  const writePng = (name, w, h, data) => {
    const p = path.join(outdir, name);
    fs.writeFileSync(p, encodePng(w, h, data));
    console.log(`PNG ${name}  ${w}x${h}  ${fs.statSync(p).size} bytes`);
  };

  /* 1) 三张大图：原尺寸 512x512 */
  for (const [src, dst] of [
    ['gray_octaves1.pgm', 'gray_octaves1.png'],
    ['gray_octaves4.pgm', 'gray_octaves4.png'],
    ['terrain_default.ppm', 'terrain_default.png'],
  ]) {
    const pnm = read(src);
    writePng(dst, pnm.w, pnm.h, toRgb(pnm));
  }

  /* 2) 滑块扫描拼版：3 列 persistence × 4 行 octaves */
  const P_AXIS = [0.3, 0.5, 0.7];
  const O_AXIS = [1, 2, 4, 6];
  const PAD = 12;
  const CELL = 176;             // 每格缩略图边长
  const TOP = 74;               // 顶部两行标题留白
  const LEFT = 132;             // 左侧 "octaves=N" 标签列宽
  const BOTTOM_LABEL = 12;      // 每格下方标签行高
  const gapY = 26;              // 每格上下额外间距（给标签）

  const cellW = CELL;
  const cellH = CELL + BOTTOM_LABEL + 6;
  const gridW = LEFT + P_AXIS.length * (cellW + PAD) + PAD;
  const gridH = TOP + O_AXIS.length * (cellH + gapY) + 18;

  const cv = makeCanvas(gridW, gridH, [18, 20, 26]);

  // 标题
  drawText(cv, PAD, 12, 'TERRAIN SLIDER SCAN', 2, [235, 238, 245]);
  drawText(cv, PAD, 34, '3 COLUMNS = PERSISTENCE 0.3/0.5/0.7   4 ROWS = OCTAVES 1/2/4/6', 1, [150, 200, 240]);
  drawText(cv, PAD, 46, 'SEED=1337 SCALE=50 EACH CELL 512X512 DOWNSCALED TO 176', 1, [110, 118, 132]);

  // 列标题
  P_AXIS.forEach((p, ci) => {
    const x = LEFT + PAD + ci * (cellW + PAD);
    const label = `PERSISTENCE ${p.toFixed(1)}`;
    drawText(cv, x + Math.max(0, Math.floor((cellW - textWidth(label, 1)) / 2)), TOP - 16,
             label, 1, [255, 210, 120]);
  });

  // 读数值摘要（用于标签下方的占比文字）
  let summary = [];
  const sumPath = path.join(outdir, 'slider_scan.txt');
  if (fs.existsSync(sumPath)) {
    const rows = fs.readFileSync(sumPath, 'utf8').split(/\r?\n/)
      .filter((l) => l && !l.startsWith('#'));
    summary = rows.map((l) => {
      const f = l.split('\t');
      return {
        p: parseFloat(f[0]), oct: parseInt(f[1], 10),
        mean: parseFloat(f[2]), sd: parseFloat(f[3]), rough: parseFloat(f[4]),
        water: parseFloat(f[7]), sand: parseFloat(f[8]),
        grass: parseFloat(f[9]), rock: parseFloat(f[10]),
      };
    });
  }

  O_AXIS.forEach((o, ri) => {
    const y = TOP + ri * (cellH + gapY);
    const rowLabel = `OCT ${o}`;
    drawText(cv, PAD, y + Math.floor(CELL / 2) - 4, rowLabel, 2, [200, 230, 200]);

    P_AXIS.forEach((p, ci) => {
      const x = LEFT + PAD + ci * (cellW + PAD);
      const name = `scan_p${String(Math.round(p * 100)).padStart(2, '0')}_o${o}.pgm`;
      let pnm;
      try {
        pnm = read(name);
      } catch (e) {
        fillRect(cv, x, y, CELL, CELL, [90, 30, 30]);
        drawText(cv, x + 6, y + 6, 'MISSING', 1, [255, 200, 200]);
        return;
      }
      blitScaled(cv, toRgb(pnm), pnm.w, pnm.h, x, y, CELL, CELL);
      strokeRect(cv, x, y, CELL, CELL, [70, 78, 92]);

      const s = summary.find((t) => t.oct === o && Math.abs(t.p - p) < 1e-6);
      const lab = s
        ? `ROUGH ${s.rough.toFixed(4)} SD ${s.sd.toFixed(3)}`
        : '';
      drawText(cv, x + 2, y + CELL + 3, lab, 1, [190, 220, 255]);
    });
  });

  // 底部说明：验收要点
  const footY = gridH - 14;
  drawText(cv, PAD, footY, 'CHECK A: SAME ROW, LEFT TO RIGHT -> ROUGH MUST INCREASE   CHECK B: SAME COLUMN, ROUGH/SD MUST NOT JUMP',
           1, [120, 230, 160]);

  writePng('slider_scan.png', cv.w, cv.h, cv.data);
  console.log(`slider_scan: ${P_AXIS.length} cols x ${O_AXIS.length} rows, canvas ${cv.w}x${cv.h}`);
}

main();
