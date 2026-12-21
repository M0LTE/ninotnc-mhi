import test from "node:test";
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
  const parsed = parseHexText(`${FINGERPRINT}\n:00000001ff\n`);
  assert.equal(parsed.target, EP256);
  assert.equal(parsed.lines.length, 2);
  const parsed512 = parseHexText(`${FINGERPRINT_512}\n:00000001ff\n`);
  assert.equal(parsed512.target, EP512);
  assert.throws(() => parseHexText(`${FINGERPRINT}\n`), /EOF/);
  assert.throws(() => parseHexText(":102800002f08b000889fbe008a9fbe008c9fbe002d\n:00000001ff\n"), /checksum/);
  assert.throws(() => parseHexText(":108800002f08b000889fbe008a9fbe008c9fbe00cd\n:00000001ff\n"), /checksum/);
});

test("bootloader letter case selects the chip", () => {
  assert.equal(chipFromBootloaderVersion("d"), EP256);
  assert.equal(chipFromBootloaderVersion("D"), EP512);
  assert.throws(() => chipFromBootloaderVersion("?"), FlashError);
});

test("flashes a tiny image after the legacy entry and version check", async () => {
  const image = parseHexText(`${FINGERPRINT}\n:00000001ff\n`);
  const channel = new FakeChannel([
    // probe "R" gets nothing, legacy entry waits for K, version V -> d,
    // then one response per hex line: K, Z
    0x00, // probe R answer (not K)
    0x4B, // bootloader ready after legacy entry
    0x64, // V -> d (256GP)
    0x4B, 0x5A, // hex line replies: K, Z
  ]);
  const logs = [];
  const count = await flashParsedImage(channel, image, {
    drainQuietMs: 0, drainTotalMs: 0, probeTimeoutMs: 0,
    getallDelayMs: 0, bootTimeoutMs: 100, versionTimeoutMs: 100,
    firstLineDelayMs: 0, responseTimeoutMs: 100,
    log: (m) => logs.push(m),
  });
  assert.equal(count, 2);
  assert.ok(channel.writes.join("").includes("\u00c0\r7\u00c0"));
  assert.ok(logs.some((m) => m.includes("Wrote 2 hex lines")));
});
