// The emulator, off the page's thread: fm1-emu's wasm (vendor/fm1-emu/crates/fm1-web) running a
// raw image entered at 0x02000120, paced to wall time, its USB CDC-ACM console as messages.
//   page -> worker: {type:'boot', image:ArrayBuffer, mhz, jit} | {type:'input', data:Uint8Array}
//                   | {type:'key', id, down} | {type:'enc', enc, clicks} | {type:'pot', value}
//   worker -> page: {type:'output', data:Uint8Array} | {type:'frame', lcd, leds}
//                   | {type:'status', ...} | {type:'halt', why}
import { jitImports } from './jit.js';

const ENTRY = 0x02000120;
// felucca-bsp's raw image starts at _start (0x02000120); the emulator maps a file's first byte
// at XIP_BASE (0x02000000), so a raw image needs 0x120 bytes in front (the -emu.bin has them)
const PAD = 0x120;

let module;      // the compiled wasm, kept across boots
let x;           // the instance's exports
let running = false;
let timer = 0;
let base = null; // {wall, ms}: the wall time that emulated ms `ms` stands for
let stats = { wall: 0, ms: 0 };
let lastFrame = 0;
let lcdRevision = -1;

const dec = new TextDecoder();

async function instance() {
  module ??= await WebAssembly.compileStreaming(fetch('./fm1_web.wasm'));
  let ex;
  ex = (await WebAssembly.instantiate(module, { env: jitImports(() => ex) })).exports;
  return ex;
}

function copyIn(bytes) {
  const p = x.fm1_alloc(bytes.length);
  new Uint8Array(x.memory.buffer, p, bytes.length).set(bytes);
  return p;
}

function withPad(image) {
  const head = image.subarray(0, PAD);
  if (head.length === PAD && head.every((b) => b === 0xff)) return image; // already -emu.bin
  const out = new Uint8Array(PAD + image.length).fill(0xff, 0, PAD);
  out.set(image, PAD);
  return out;
}

async function boot({ image, mhz, jit }) {
  clearTimeout(timer);
  running = false;
  // a fresh instance each boot: the old machine's memory and compiled blocks go with it
  x = await instance();
  x.fm1_jit(jit ? 1 : 0, 0);
  const bytes = withPad(new Uint8Array(image));
  x.fm1_boot(copyIn(bytes), bytes.length, ENTRY, mhz);
  x.fm1_usb_plug();
  base = null;
  lcdRevision = -1;
  stats ={ wall: performance.now(), ms: 0 };
  running = true;
  postMessage({ type: 'status', booted: true, mhz, jit, size: bytes.length });
  tick();
}

// One slice of the page's time: run until emulated time catches up with the wall clock, or
// the slice's budget is spent (a firmware busier than real time runs as fast as it can).
function tick() {
  if (!running) return;
  const start = performance.now();
  if (!base) base = { wall: start, ms: x.fm1_ms() };
  const target = base.ms + (start - base.wall);
  let halted = 0;
  while (x.fm1_ms() < target && performance.now() - start < 25) {
    halted = x.fm1_step(100_000);
    if (halted) break;
    drain();
  }
  drain();
  // behind by more than a moment: don't owe it back as a burst, run on from here
  if (target - x.fm1_ms() > 200) base = { wall: performance.now(), ms: x.fm1_ms() };
  const now = performance.now();
  if (now - lastFrame >= 33) {
    lastFrame = now;
    frame();
  }
  if (now - stats.wall >= 500) {
    const ms = x.fm1_ms();
    postMessage({ type: 'status', speed: (ms - stats.ms) / (now - stats.wall), ms, cdc: !!x.fm1_cdc_connected() });
    stats = { wall: now, ms };
  }
  if (halted) {
    running = false;
    const n = x.fm1_halt_reason();
    postMessage({ type: 'halt', why: dec.decode(new Uint8Array(x.memory.buffer, x.fm1_text(), n).slice()) });
    return;
  }
  timer = setTimeout(tick, 4);
}

// The front panel's state for the page (~30 fps): the LCD (RGB565, 240x240) when it changed, the LEDs.
function frame() {
  const revision = x.fm1_lcd_revision();
  const lcd = revision !== lcdRevision ? new Uint16Array(x.memory.buffer, x.fm1_lcd(), 240 * 240).slice() : null;
  lcdRevision = revision;
  const leds = new Float32Array(x.memory.buffer, x.fm1_leds(), 41).slice();
  const transfer = [leds.buffer];
  if (lcd) transfer.push(lcd.buffer);
  postMessage({ type: 'frame', lcd, leds }, transfer);
}

function drain() {
  const n = x.fm1_cdc_take();
  if (n) {
    const data = new Uint8Array(x.memory.buffer, x.fm1_text(), n).slice();
    postMessage({ type: 'output', data }, [data.buffer]);
  }
}

onmessage = async ({ data: msg }) => {
  try {
    if (msg.type === 'boot') await boot(msg);
    else if (msg.type === 'input' && running && msg.data.length) x.fm1_cdc_send(copyIn(msg.data), msg.data.length);
    // the front panel: a key / button (matrix id), an encoder turned, the MASTER pot
    else if (msg.type === 'key' && x) x.fm1_key(msg.id, msg.down ? 1 : 0);
    else if (msg.type === 'enc' && x) x.fm1_enc(msg.enc, msg.clicks);
    else if (msg.type === 'pot' && x) x.fm1_pot(msg.value);
  } catch (e) {
    running = false;
    postMessage({ type: 'halt', why: String(e && e.stack || e) });
  }
};
