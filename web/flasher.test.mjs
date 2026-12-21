import test from "node:test";
import { readFileSync } from "node:fs";
import assert from "node:assert/strict";
import {
  parseHexText,
  chipFromBootloaderVersion,
  flashParsedImage,
  EP256,
  EP512,
  FlashError,
} from "./flasher.js";

const FINGERPRINT = ":102800002f08b000889fbe008a9fbe008c9fbe002c";
const FINGERPRINT_512 = ":108800002f08b000889fbe008a9fbe008c9fbe00cc";

const APP = ":080000000002040000000000f2\n:0404000001020300f2";
const HEX = `${APP}\n:020000040005f5\n${FINGERPRINT}\n:00000001ff\n`;
const HEX512 = `${APP}\n:02000004000af0\n${FINGERPRINT_512}\n:00000001ff\n`;

class FakeChannel {
  constructor(responses) {
    this.responses = responses.slice();
    this.writes = [];
    this.buffer = [];
    this.closed = false;
  }
  async write(bytes) {
    const text = new TextDecoder("latin1").decode(bytes);
    this.writes.push(text);
  }
  async readByte() {
    if (this.buffer.length) return this.buffer.shift();
    return this.responses.length ? this.responses.shift() : null;
  }
  async drain() { return 0; }
}

test("validates Intel HEX and classifies the 256GP and 512GP fingerprints", () => {
  const parsed = parseHexText(HEX);
  assert.equal(parsed.target, EP256);
  assert.equal(parsed.lines.length, 5);
  const parsed512 = parseHexText(HEX512);
  assert.equal(parsed512.target, EP512);
  assert.throws(() => parseHexText(HEX.split(":00000001ff")[0]), /EOF/);
  assert.throws(() => parseHexText(":102800002f08b000889fbe008a9fbe008c9fbe002d\n:00000001ff\n"), /checksum/);
  assert.throws(() => parseHexText(":108800002f08b000889fbe008a9fbe008c9fbe00cd\n:00000001ff\n"), /checksum/);
});

test("bootloader letter case selects the chip", () => {
  assert.equal(chipFromBootloaderVersion("d"), EP256);
  assert.equal(chipFromBootloaderVersion("D"), EP512);
  assert.throws(() => chipFromBootloaderVersion("?"), FlashError);
});

test("flashes a tiny image after the legacy entry and version check", async () => {
  const image = parseHexText(HEX);
  const channel = new FakeChannel([
    // probe "R" gets nothing, legacy entry waits for K, version V -> d,
    // then one response per hex line: K, Z
    0x00, // probe R answer (not K)
    0x4B, // bootloader ready after legacy entry
    0x64, // V -> d (256GP)
    0x4B, 0x4B, 0x4B, 0x4B, 0x5A, // K per record, then Z
  ]);
  const logs = [];
  const count = await flashParsedImage(channel, image, {
    drainQuietMs: 0, drainTotalMs: 0, probeTimeoutMs: 0,
    getallDelayMs: 0, bootTimeoutMs: 100, versionTimeoutMs: 100,
    firstLineDelayMs: 0, responseTimeoutMs: 100,
    log: (m) => logs.push(m),
  });
  assert.equal(count, 5);
  assert.ok(channel.writes.join("").includes("\u00c0\r7\u00c0"));
  assert.ok(logs.some((m) => m.includes("Wrote 5 hex lines")));
});

test("validates the bundled stock restore image", () => {
  const stock = readFileSync(new URL("./stock/N9600A-v3-44.hex", import.meta.url), "utf8");
  assert.equal(parseHexText(stock).target, EP256);
});

test("rejects ambiguous, misplaced, incomplete and overlapping records", async () => {
  assert.throws(() => parseHexText(HEX.replace(FINGERPRINT, FINGERPRINT + "\n" + FINGERPRINT_512)), /conflicting chip/);
  assert.throws(() => parseHexText(HEX.replace(":020000040005f5\n", "")), /misplaced/);
  assert.throws(() => parseHexText(HEX.replace(APP, "")), /reset vector/);
  assert.throws(() => parseHexText(HEX.replace(":0404000001020300f2", "")), /application/);
  assert.throws(() => parseHexText(HEX.replace(":0404000001020300f2", ":04040000ffffff00fb")), /application/);
  assert.throws(() => parseHexText(HEX.replace(APP, APP + "\n:0404000001020400f1")), /conflicting data/);
  assert.throws(() => parseHexText(HEX.replace(APP, APP + "\n:0100000100fe")), /EOF/);
  const channel = new FakeChannel([]);
  await assert.rejects(flashParsedImage(channel, { ...parseHexText(HEX), target: EP512 }), /mismatched/);
  assert.deepEqual(channel.writes, []);
});

test("only the most recent selection can enable flashing", async (t) => {
  const elements = {};
  function element(id) {
    return elements[id] ??= {
      value: "mode9", files: [], style: {}, textContent: "",
      addEventListener(type, handler) { this[type] = handler; },
    };
  }
  const loads = [];
  const oldDocument = globalThis.document;
  const oldFetch = globalThis.fetch;
  const oldNavigator = Object.getOwnPropertyDescriptor(globalThis, "navigator");
  t.after(() => {
    globalThis.document = oldDocument;
    globalThis.fetch = oldFetch;
    if (oldNavigator) Object.defineProperty(globalThis, "navigator", oldNavigator);
    else delete globalThis.navigator;
  });
  globalThis.document = { getElementById: element, querySelector: element };
  globalThis.fetch = () => new Promise((resolve, reject) => loads.push({ resolve, reject }));
  const port = {
    async open() {},
    readable: { getReader: () => ({ read: () => new Promise(() => {}) }) },
    writable: { getWriter: () => ({}) },
  };
  Object.defineProperty(globalThis, "navigator", {
    configurable: true, value: { serial: { requestPort: async () => port } },
  });
  await import("./app.js");
  const { connectBtn, imageSelect, fileInput, flashBtn, imageInfo } = elements;
  await connectBtn.click();
  assert.equal(flashBtn.disabled, true);
  imageSelect.value = "file";
  imageSelect.change();
  loads[0].resolve({ ok: true, text: async () => HEX });
  await new Promise(setImmediate);
  assert.equal(flashBtn.disabled, true);

  fileInput.files = [{ name: "first.hex", text: async () => HEX }];
  await fileInput.change();
  assert.equal(flashBtn.disabled, false);
  let finishOld;
  fileInput.files = [{ name: "old.hex", text: () => new Promise(r => { finishOld = r; }) }];
  const old = fileInput.change();
  assert.equal(flashBtn.disabled, true);
  fileInput.files = [{ name: "new.hex", text: async () => HEX512 }];
  await fileInput.change();
  finishOld(HEX);
  await old;
  assert.match(imageInfo.innerHTML, /new\.hex/);
  assert.match(imageInfo.innerHTML, /512GP/);
  assert.equal(flashBtn.disabled, false);
  fileInput.files = [{ name: "bad.hex", text: async () => { throw new Error("read failed"); } }];
  await fileInput.change();
  assert.equal(flashBtn.disabled, true);
  assert.match(imageInfo.textContent, /read failed/);
});
