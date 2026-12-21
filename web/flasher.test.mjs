import test from "node:test";
import { readFileSync } from "node:fs";
import assert from "node:assert/strict";
import {
  parseHexText,
  chipFromBootloaderVersion,
  flashParsedImage,
  cobsEncode,
  cobsDecode,
  crc16X25,
  encodeMhiHello,
  encodeMhiFrame,
  decodeMhiFrame,
  LEGACY_ENTRY,
  MSG_HELLO,
  MSG_HELLO_ACK,
  MSG_ACK,
  MSG_ENTER_BOOTLOADER,
  EP256,
  EP512,
  FlashError,
} from "./flasher.js";

const FINGERPRINT = ":102800002f08b000889fbe008a9fbe008c9fbe002c";
const FINGERPRINT_512 = ":108800002f08b000889fbe008a9fbe008c9fbe00cc";
const HELLO_ACK_1 = "0003010201010101023104018002040204e101030e1f01020701010588139001011d134e3936303041206e6174697665206d6f64656d05302e362e31a9a800";
const HELLO_ACK_2 = "0003020201010101023104028002040204e101030e1f01020701010588139001011d134e3936303041206e6174697665206d6f64656d05302e362e31c7d200";
const ENTRY_ACK_1 = "00030103010201010101038e7d00";
const fromHex = (text) => Uint8Array.from(Buffer.from(text, "hex"));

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
    helloTimeoutMs: 0, getallDelayMs: 0, bootTimeoutMs: 100,
    versionTimeoutMs: 100, firstLineDelayMs: 0, responseTimeoutMs: 100,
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

test("MHI framing matches the Python host vectors", () => {
  assert.equal(crc16X25(new TextEncoder().encode("123456789")), 0x906e);
  assert.deepEqual(cobsEncode(new Uint8Array()), fromHex("01"));
  assert.deepEqual(cobsEncode(Uint8Array.of(0)), fromHex("0101"));
  assert.deepEqual(cobsEncode(Uint8Array.of(0x11, 0x22)), fromHex("031122"));
  assert.deepEqual(cobsEncode(Uint8Array.of(0x11, 0, 0x22)), fromHex("02110222"));
  const sequence = Uint8Array.from({ length: 254 }, (_, i) => i + 1);
  assert.deepEqual(cobsDecode(cobsEncode(sequence)), sequence);
  assert.equal(cobsEncode(sequence).length, 255);

  const hello = encodeMhiFrame(MSG_HELLO, encodeMhiHello());
  assert.equal(
    Buffer.from(hello).toString("hex"),
    "0003010101010101021406010180020701010f0b6e696e6f746e632d776562645800",
  );
  assert.throws(() => decodeMhiFrame(fromHex(HELLO_ACK_2).slice(1, -1)),
    /Unsupported MHI frame version/);

  const ackFrame = fromHex(HELLO_ACK_1);
  const decoded = decodeMhiFrame(ackFrame.slice(1, -1));
  assert.equal(decoded.type, MSG_HELLO_ACK);
  assert.equal(decoded.version, 1);
  assert.equal(cobsDecode(ackFrame.slice(1, -1)).length, 9 + decoded.payload.length + 2);
});

class ScriptedBoardChannel {
  constructor(options = {}) {
    this.legacyOnly = options.legacyOnly ?? false;
    this.silent = options.silent ?? false;
    this.rx = [];
    this.writes = [];
    this.chunks = [];
    this.inFrame = false;
    this.frame = [];
    this.inBootloader = false;
    this.line = "";
  }

  emit(bytes) {
    for (const byte of bytes) this.rx.push(byte);
  }

  async write(bytes) {
    for (const byte of bytes) this.writes.push(byte);
    this.chunks.push(Uint8Array.from(bytes));
    if (this.silent) return;
    if (!this.inBootloader && Buffer.from(bytes).equals(Buffer.from(LEGACY_ENTRY))) {
      this.inBootloader = true;
      this.emit([0x4b]);
      return;
    }
    for (const byte of bytes) this.onByte(byte);
  }

  onByte(byte) {
    if (!this.inBootloader) {
      if (byte === 0) {
        if (this.inFrame) {
          if (this.frame.length) this.onFrame(Uint8Array.from(this.frame));
          this.frame = [];
          this.inFrame = false;
        } else {
          this.inFrame = true;
          this.frame = [];
        }
      } else if (this.inFrame) {
        if (this.frame.length < 657) this.frame.push(byte);
      }
      return;
    }
    if (byte === 0x56) {
      this.emit([0x64]);
      return;
    }
    if (byte === 0x0a) {
      const line = this.line.trim().toLowerCase();
      this.line = "";
      this.emit([line === ":00000001ff" ? 0x5a : 0x4b]);
      return;
    }
    this.line += String.fromCharCode(byte);
  }

  onFrame(frame) {
    if (this.legacyOnly) return;
    let message;
    try {
      message = decodeMhiFrame(frame);
    } catch {
      return;
    }
    if (message.type === MSG_HELLO) {
      this.emit(fromHex(HELLO_ACK_1));
    } else if (message.type === MSG_ENTER_BOOTLOADER && message.seq === 1) {
      this.emit(fromHex(ENTRY_ACK_1));
      this.emit([0x4b]);
      this.inBootloader = true;
    }
  }

  async readByte() {
    return this.rx.length ? this.rx.shift() : null;
  }

  async drain() {
    return 0;
  }
}

test("flashes through the native MHI draft handshake", async () => {
  const image = parseHexText(HEX);
  const channel = new ScriptedBoardChannel();
  const logs = [];
  const count = await flashParsedImage(channel, image, {
    drainQuietMs: 0, drainTotalMs: 0, probeTimeoutMs: 0,
    helloTimeoutMs: 100, entryAckTimeoutMs: 100, bootTimeoutMs: 100,
    getallDelayMs: 0, versionTimeoutMs: 100, firstLineDelayMs: 0,
    responseTimeoutMs: 100, log: (m) => logs.push(m),
  });
  assert.equal(count, 5);
  assert.deepEqual(channel.chunks[0], encodeMhiFrame(MSG_HELLO, encodeMhiHello()));
  assert.equal(decodeMhiFrame(channel.chunks[1].slice(1, -1)).type, MSG_ENTER_BOOTLOADER);
  const logText = logs.join("\n");
  assert.match(logText, /Probing native MHI handshake/);
  assert.match(logText, /Native MHI session: N9600A native modem firmware 0\.6\.1/);
  assert.match(logText, /MHI HELLO: received/);
  assert.match(logText, /Native ENTER_BOOTLOADER: received/);
  assert.match(logText, /Bootloader version: d \(dsPIC33EP256GP\)/);
  assert.doesNotMatch(logText, /using legacy bootloader entry/);
});

test("flashes an older board via legacy entry after a single native probe", async () => {
  const image = parseHexText(HEX);
  const channel = new ScriptedBoardChannel({ legacyOnly: true });
  const logs = [];
  const count = await flashParsedImage(channel, image, {
    drainQuietMs: 0, drainTotalMs: 0, probeTimeoutMs: 0,
    helloTimeoutMs: 100, bootTimeoutMs: 100,
    getallDelayMs: 0, versionTimeoutMs: 100, firstLineDelayMs: 0,
    responseTimeoutMs: 100, log: (m) => logs.push(m),
  });
  assert.equal(count, 5);
  assert.deepEqual(channel.chunks[0], encodeMhiFrame(MSG_HELLO, encodeMhiHello()));
  assert.deepEqual(channel.chunks[1], Uint8Array.of(0x52));
  assert.ok(channel.chunks.some((chunk) => Buffer.from(chunk).equals(Buffer.from(LEGACY_ENTRY))));
  assert.match(logs.join("\n"), /No native MHI response; using legacy bootloader entry/);
});

test("reports raw received bytes when the serial link is silent", async () => {
  const image = parseHexText(HEX);
  const channel = new ScriptedBoardChannel({ silent: true });
  const logs = [];
  await assert.rejects(flashParsedImage(channel, image, {
    drainQuietMs: 0, drainTotalMs: 0, probeTimeoutMs: 0,
    helloTimeoutMs: 0, entryAckTimeoutMs: 0, bootTimeoutMs: 0,
    getallDelayMs: 0, versionTimeoutMs: 100, firstLineDelayMs: 0,
    responseTimeoutMs: 100, log: (m) => logs.push(m),
  }), /bootloader mode not detected/);
  const logText = logs.join("\n");
  assert.match(logText, /MHI HELLO: no bytes received\./);
  assert.match(logText, /No native MHI response; using legacy bootloader entry\./);
  assert.match(logText, /Probe R: no bytes received\./);
  assert.match(logText, /GETALL flush: no bytes received\./);
  assert.match(logText, /Waiting for bootloader K: no bytes received\./);
  assert.match(logText, /Version probe V: no bytes received\./);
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
