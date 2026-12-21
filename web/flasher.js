// Serial and Intel HEX flashing core for the NinoTNC web flasher.
// Runs in the browser with Web Serial; the test suite uses plain Node.

export const BAUD_RATE = 57600;
export const LEGACY_ENTRY = Uint8Array.from([0xC0, 0x0D, 0x37, 0xC0]);
export const LEGACY_GETALL = Uint8Array.from([0xC0, 0x0B, 0xC0]);
export const LEGACY_PROBE = Uint8Array.from([0x52]);
export const EOF_RECORD = ":00000001ff";

export const MSG_HELLO = 0x01;
export const MSG_HELLO_ACK = 0x02;
export const MSG_ACK = 0x03;
export const MSG_ENTER_BOOTLOADER = 0x2b;
export const MHI_VERSIONS = [1, 2];

export const EP256 = "dsPIC33EP256GP";
export const EP512 = "dsPIC33EP512GP";
const V344 = ":102800002f08b000889fbe008a9fbe008c9fbe002c";
const V444 = ":108800002f08b000889fbe008a9fbe008c9fbe00cc";

// Exact flashtnc.py signatures (version f, 1 May 2022).
export const FINGERPRINTS = new Map([
  [":108800007a00fa0000002200000f7800c3e8a900f7", EP512],
  [":10427c007a00fa0000002200000f7800c3e8a900c1", EP256],
  [":10427c007a00fa00403f9800ce389000010f780089", EP256],
  [":10427c007c00fa00503f980000002200000f7800ec", EP256],
  [":102800007c00fa00503f980000002200000f780082", EP256],
  [V344, EP256],
  [V444, EP512],
]);

export class FlashError extends Error {
  constructor(message) {
    super(message);
    this.name = "FlashError";
  }
}

export const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

export function chipFromBootloaderVersion(letter) {
  if (typeof letter !== "string" || letter.length !== 1) {
    throw new FlashError(`invalid bootloader version reply ${JSON.stringify(letter)}`);
  }
  if (letter >= "a" && letter <= "z") return EP256;
  if (letter >= "A" && letter <= "Z") return EP512;
  throw new FlashError(`unsupported bootloader version letter ${JSON.stringify(letter)}`);
}

export function classifyHexLines(lines) {
  let target = "unknown";
  for (const line of lines) {
    const match = FINGERPRINTS.get(line.trim());
    if (!match) continue;
    if (target !== "unknown" && match !== target) {
      throw new FlashError("conflicting chip fingerprints");
    }
    target = match;
  }
  return target;
}

export function parseHexText(text) {
  if (typeof text !== "string" || text.length === 0) {
    throw new Error("hex file is empty");
  }
  const lines = text
    .split(/\r?\n/)
    .map((line) => line.trim())
    .filter((line) => line !== "");
  if (lines.length === 0) throw new Error("hex file is empty");

  const target = classifyHexLines(lines);
  const limit = target === EP512 ? 0xaaff8 : 0x55ff8;
  const bootStart = target === EP512 ? 0xa8800 : 0x52800;
  const mem = new Map();
  let upper = 0;
  let currentLoader = false;
  for (let i = 0; i < lines.length; i++) {
    const line = lines[i];
    const lineno = i + 1;
    if (!line.startsWith(":")) {
      throw new Error(`line ${lineno}: hex record does not start with ':'`);
    }
    if (!/^[0-9a-fA-F]+$/.test(line.slice(1))) {
      throw new Error(`line ${lineno}: not valid hex`);
    }
    if ((line.length - 1) % 2 !== 0) {
      throw new Error(`line ${lineno}: not valid hex`);
    }
    const bytes = [];
    for (let p = 1; p < line.length; p += 2) {
      bytes.push(parseInt(line.slice(p, p + 2), 16));
    }
    if (bytes.length < 5 || bytes.length !== bytes[0] + 5) {
      throw new Error(`line ${lineno}: bad record length`);
    }
    const sum = bytes.reduce((a, b) => (a + b) & 0xFF, 0);
    if (sum !== 0) throw new Error(`line ${lineno}: bad checksum`);
    const offset = bytes[1] * 256 + bytes[2];
    const type = bytes[3];
    if (type !== 0 && offset !== 0) throw new Error(`line ${lineno}: bad control offset`);
    if (type === 0) {
      const address = upper + offset;
      if (address + bytes[0] > limit) throw new Error(`line ${lineno}: outside target memory`);
      if (line === V344 || line === V444) {
        if (address !== bootStart) throw new Error("misplaced bootloader fingerprint");
        currentLoader = true;
      }
      for (let j = 0; j < bytes[0]; j++) {
        const previous = mem.get(address + j);
        if (previous !== undefined && previous !== bytes[4 + j]) {
          throw new Error(`line ${lineno}: conflicting data`);
        }
        mem.set(address + j, bytes[4 + j]);
      }
    } else if (type === 1) {
      if (bytes[0] || lineno !== lines.length) throw new Error(`line ${lineno}: invalid or early EOF`);
    } else if (type === 2 || type === 4) {
      if (bytes[0] !== 2) throw new Error(`line ${lineno}: bad extended address`);
      upper = (bytes[4] * 256 + bytes[5]) * (type === 2 ? 16 : 65536);
    } else {
      throw new Error(`line ${lineno}: unsupported record type`);
    }
  }
  if (lines.at(-1).toLowerCase() !== EOF_RECORD) {
    throw new Error("hex file does not end with the :00000001ff EOF record");
  }
  for (let i = 0; i < 8; i++) {
    if (!mem.has(i)) throw new Error("missing reset vector");
  }
  if ([0, 1, 2].every((a) => mem.get(a) === 0xff)) throw new Error("erased reset vector");
  const entry = [0x400, 0x401, 0x402].map((a) => mem.get(a));
  if (currentLoader && (entry.includes(undefined) || entry.every((b) => b === 0xff))) {
    throw new Error("missing application entry");
  }
  return { lines: Object.freeze(lines), target };
}


export function bytesToHex(bytes, limit = 512) {
  const view = Array.from(bytes.slice(0, limit));
  const text = view.map((b) => b.toString(16).padStart(2, "0")).join(" ");
  return bytes.length > limit ? `${text} ... (${bytes.length} bytes)` : text;
}

export function crc16X25(bytes) {
  let crc = 0xffff;
  for (const byte of bytes) {
    crc ^= byte;
    for (let i = 0; i < 8; i++) {
      crc = (crc & 1) ? ((crc >>> 1) ^ 0x8408) : (crc >>> 1);
    }
  }
  return (crc ^ 0xffff) & 0xffff;
}

export function cobsEncode(bytes) {
  const data = Uint8Array.from(bytes);
  const out = [];
  let pos = 0;
  while (true) {
    const limit = Math.min(pos + 254, data.length);
    let zero = -1;
    for (let i = pos; i < limit; i++) {
      if (data[i] === 0) {
        zero = i;
        break;
      }
    }
    const stop = zero < 0 ? limit : zero;
    out.push(stop - pos + 1);
    for (let i = pos; i < stop; i++) out.push(data[i]);
    pos = stop;
    if (zero < 0) {
      if (pos >= data.length) break;
    } else {
      pos++;
      if (pos === data.length) {
        out.push(1);
        break;
      }
    }
  }
  return Uint8Array.from(out);
}

export function cobsDecode(bytes) {
  const data = Uint8Array.from(bytes);
  if (data.length === 0) throw new Error("empty COBS input");
  const out = [];
  let pos = 0;
  while (pos < data.length) {
    const code = data[pos++];
    if (code === 0) throw new Error("zero byte inside COBS stream");
    const end = pos + code - 1;
    if (end > data.length) throw new Error("COBS block overruns input");
    for (let i = pos; i < end; i++) out.push(data[i]);
    pos = end;
    if (code < 0xff && pos < data.length) out.push(0);
  }
  return Uint8Array.from(out);
}

export function encodeMhiHello(version, clientName = "ninotnc-web",
                              hostMaxFrame = 640, hostFeatures = 0x07) {
  const name = new TextEncoder().encode(clientName);
  if (name.length > 31) throw new Error("client name is too long");
  const out = Uint8Array.from([
    version & 0xff, version & 0xff,
    hostMaxFrame & 0xff, (hostMaxFrame >> 8) & 0xff,
    hostFeatures & 0xff, (hostFeatures >>> 8) & 0xff,
    (hostFeatures >>> 16) & 0xff, (hostFeatures >>> 24) & 0xff,
    name.length,
  ]);
  return Uint8Array.from([...out, ...name]);
}

export function encodeMhiFrame(msgType, payload = new Uint8Array(), options = {}) {
  const version = options.version ?? 1;
  const seq = (options.seq ?? 0) & 0xffff;
  const ack = (options.ack ?? 0) & 0xffff;
  const body = [
    version & 0xff, msgType & 0xff,
    seq & 0xff, (seq >> 8) & 0xff,
    ack & 0xff, (ack >> 8) & 0xff,
    0,
    payload.length & 0xff, (payload.length >> 8) & 0xff,
    ...payload,
  ];
  const crc = crc16X25(body);
  body.push(crc & 0xff, (crc >> 8) & 0xff);
  return Uint8Array.from([0x00, ...cobsEncode(body), 0x00]);
}

export function decodeMhiFrame(encoded, expectedVersion = null) {
  const raw = cobsDecode(encoded);
  if (raw.length < 11) throw new Error("MHI frame too short");
  const version = raw[0];
  const msgType = raw[1];
  const seq = raw[2] | (raw[3] << 8);
  const ack = raw[4] | (raw[5] << 8);
  const flags = raw[6];
  const length = raw[7] | (raw[8] << 8);
  if (raw.length !== 11 + length) throw new Error("MHI frame length mismatch");
  if (expectedVersion !== null && version !== expectedVersion) {
    throw new Error(`MHI version ${version} does not match ${expectedVersion}`);
  }
  const gotCrc = raw[9 + length] | (raw[10 + length] << 8);
  if (gotCrc !== crc16X25(raw.slice(0, 9 + length))) {
    throw new Error("MHI frame CRC mismatch");
  }
  return {
    version, type: msgType, seq, ack, flags,
    payload: Uint8Array.from(raw.slice(9, 9 + length)),
  };
}

function parseHelloAck(payload) {
  if (payload.length < 24) return null;
  const view = new DataView(payload.buffer, payload.byteOffset, payload.byteLength);
  let at = 23;
  const nameLen = payload[at++];
  if (at + nameLen + 1 > payload.length) return null;
  const name = new TextDecoder().decode(payload.slice(at, at + nameLen));
  at += nameLen;
  const fwLen = payload[at++];
  if (at + fwLen !== payload.length) return null;
  const fw = new TextDecoder().decode(payload.slice(at, at + fwLen));
  return {
    selectedVersion: payload[0],
    maxFrame: view.getUint16(1, true),
    maxDatagram: view.getUint16(3, true),
    clockHz: view.getUint32(5, true),
    capabilities: view.getUint32(9, true),
    features: view.getUint32(13, true),
    leaseMs: view.getUint16(17, true),
    ackTimeoutMs: view.getUint32(19, true),
    name, fw,
  };
}

async function readMhiFrame(channel, version, timeoutMs) {
  const deadline = Date.now() + timeoutMs;
  const raw = [];
  let body = [];
  while (true) {
    const remaining = deadline - Date.now();
    if (remaining <= 0) return { message: null, raw };
    const byte = await channel.readByte(remaining);
    if (byte === null) return { message: null, raw };
    raw.push(byte);
    if (byte === 0x00) {
      if (body.length) {
        const candidate = body;
        body = [];
        try {
          const msg = decodeMhiFrame(candidate, version);
          return { message: msg, raw, error: null };
        } catch (error) {
          // Ignore malformed bytes and keep looking for a valid frame.
          if (raw.length > 2048) return { message: null, raw, error };
        }
      }
    } else if (body.length < 657) {
      body.push(byte);
    } else {
      body = [];
    }
  }
}

export class RecordingChannel {
  constructor(inner) {
    this.inner = inner;
    this.bytes = [];
  }

  async write(bytes) {
    return this.inner.write(bytes);
  }

  async readByte(timeoutMs) {
    const byte = await this.inner.readByte(timeoutMs);
    if (byte !== null) this.bytes.push(byte);
    return byte;
  }

  async drain(quietMs, totalMs) {
    if (typeof this.inner.drainBytes === "function") {
      const { count, bytes } = await this.inner.drainBytes(quietMs, totalMs);
      for (const byte of bytes) this.bytes.push(byte);
      return count;
    }
    return this.inner.drain(quietMs, totalMs);
  }

  takeReceived() {
    const out = Uint8Array.from(this.bytes);
    this.bytes.length = 0;
    return out;
  }
}

export function logReceivedBytes(log, bytes, label) {
  if (!bytes.length) {
    log(`${label}: no bytes received.`);
    return;
  }
  log(`${label}: received ${bytes.length} byte(s): ${bytesToHex(bytes)}`);
}

function logReceived(log, channel, label) {
  if (typeof channel.takeReceived !== "function") return;
  logReceivedBytes(log, channel.takeReceived(), label);
}

export class WebSerialChannel {
  constructor(port) {
    this.port = port;
    this.buffer = [];
    this.reader = null;
    this.writer = null;
    this.closed = false;
    this.readError = null;
    this._reading = null;
    this._waiters = [];
  }

  async open() {
    await this.port.open({
      baudRate: BAUD_RATE,
      dataBits: 8,
      stopBits: 1,
      parity: "none",
      flowControl: "none",
    });
    if (typeof this.port.setSignals === "function") {
      try {
        await this.port.setSignals({
          dataTerminalReady: true,
          requestToSend: true,
        });
      } catch {
        // Some serial drivers reject modem control line requests.
      }
    }
    this.reader = this.port.readable.getReader();
    this.writer = this.port.writable.getWriter();
    this._reading = this._readLoop();
  }

  async _readLoop() {
    try {
      while (!this.closed) {
        const { value, done } = await this.reader.read();
        if (done) {
          if (!this.closed) this.readError = new FlashError("serial input ended");
          break;
        }
        if (value && value.length) {
          for (const b of value) this.buffer.push(b);
          this._notify();
        }
      }
    } catch (error) {
      if (!this.closed) this.readError = error;
    } finally {
      this._notify();
    }
  }

  _notify() {
    while (this._waiters.length && this.buffer.length) {
      const waiter = this._waiters.shift();
      waiter.finish(this.buffer.shift());
    }
    if (this.closed || this.readError) {
      while (this._waiters.length) this._waiters.shift().finish(null);
    }
  }

  async write(bytes) {
    if (this.closed) throw new FlashError("serial port is closed");
    const data = bytes instanceof Uint8Array ? bytes : Uint8Array.from(bytes);
    await this.writer.ready;
    await this.writer.write(data);
  }

  async readByte(timeoutMs) {
    if (this.buffer.length) return this.buffer.shift();
    if (this.closed || this.readError) return null;
    return await new Promise((resolve) => {
      let settled = false;
      const waiter = {
        finish: (value) => {
          if (settled) return;
          settled = true;
          clearTimeout(timer);
          resolve(value);
        },
      };
      const timer = setTimeout(() => {
        const at = this._waiters.indexOf(waiter);
        if (at >= 0) this._waiters.splice(at, 1);
        waiter.finish(null);
      }, Math.max(0, timeoutMs));
      this._waiters.push(waiter);
      if (this.buffer.length) {
        const at = this._waiters.indexOf(waiter);
        if (at >= 0) this._waiters.splice(at, 1);
        waiter.finish(this.buffer.shift());
      } else if (this.closed || this.readError) {
        const at = this._waiters.indexOf(waiter);
        if (at >= 0) this._waiters.splice(at, 1);
        waiter.finish(null);
      }
    });
  }

  async drainBytes(quietMs = 50, totalMs = 2000) {
    const start = Date.now();
    let last = start;
    const collected = [];
    while (Date.now() - start < totalMs) {
      if (this.buffer.length) {
        for (const byte of this.buffer) collected.push(byte);
        this.buffer.length = 0;
        last = Date.now();
      }
      if (Date.now() - last >= quietMs) break;
      await sleep(5);
    }
    const bytes = Uint8Array.from(collected);
    return { count: bytes.length, bytes };
  }

  async drain(quietMs = 50, totalMs = 2000) {
    return (await this.drainBytes(quietMs, totalMs)).count;
  }

  async close() {
    if (this.closed) return;
    this.closed = true;
    this._notify();
    try {
      if (this.reader) await this.reader.cancel();
    } catch {}
    try {
      if (this._reading) await this._reading;
    } catch {}
    try {
      if (this.reader) this.reader.releaseLock();
    } catch {}
    try {
      if (this.writer) this.writer.releaseLock();
    } catch {}
    try {
      await this.port.close();
    } catch {}
  }
}

export async function waitForBootloaderK(channel, timeoutMs) {
  const deadline = Date.now() + timeoutMs;
  while (true) {
    const remaining = deadline - Date.now();
    if (remaining <= 0) return false;
    const byte = await channel.readByte(remaining);
    if (byte === null) return false;
    if (byte === 0x4B) return true; // K
  }
}

export async function readVersionReply(channel, timeoutMs) {
  const deadline = Date.now() + timeoutMs;
  while (true) {
    const remaining = deadline - Date.now();
    if (remaining <= 0) throw new FlashError("no bootloader version reply to V");
    const byte = await channel.readByte(remaining);
    if (byte === null) throw new FlashError("no bootloader version reply to V");
    if (byte === 0x4B || byte === 0x0D || byte === 0x0A) continue;
    if ((byte >= 0x61 && byte <= 0x7A) || (byte >= 0x41 && byte <= 0x5A)) {
      return String.fromCharCode(byte);
    }
  }
}

export async function readBootloaderVersion(channel, timeoutMs) {
  await channel.write(new TextEncoder().encode("V"));
  return readVersionReply(channel, timeoutMs);
}

async function waitForNativeEntry(channel, version, seq, ackTimeoutMs, bootTimeoutMs) {
  const started = Date.now();
  const ackDeadline = started + ackTimeoutMs;
  const bootDeadline = started + bootTimeoutMs;
  let acked = false;
  let inFrame = false;
  let frame = [];
  let bootK = false;
  while (true) {
    const now = Date.now();
    const deadline = acked ? bootDeadline : ackDeadline;
    if (now >= deadline) break;
    const byte = await channel.readByte(deadline - now);
    if (byte === null) break;
    if (byte === 0x00) {
      if (inFrame) {
        if (frame.length) {
          try {
            const message = decodeMhiFrame(frame, version);
            if (message.type === MSG_ACK && message.ack === seq) acked = true;
          } catch {
            // Ignore malformed frames while waiting for the entry response.
          }
        }
        frame = [];
        inFrame = false;
      } else {
        inFrame = true;
        frame = [];
      }
    } else if (inFrame) {
      if (frame.length < 657) frame.push(byte);
      else {
        inFrame = false;
        frame = [];
      }
    } else if (byte === 0x4B) {
      bootK = true;
      break;
    }
  }
  return { acked, bootK };
}

export async function tryNativeBootloader(channel, options = {}) {
  const log = options.log ?? (() => {});
  const versions = options.mhiVersions ?? MHI_VERSIONS;
  const helloTimeoutMs = options.helloTimeoutMs ?? 800;
  const entryAckTimeoutMs = options.entryAckTimeoutMs ?? 800;
  const bootTimeoutMs = options.bootTimeoutMs ?? 15000;
  const versionTimeoutMs = options.versionTimeoutMs ?? 5000;
  const encoder = new TextEncoder();

  for (const version of versions) {
    log(`Probing native MHI handshake (wire version ${version}).`);
    const hello = encodeMhiFrame(MSG_HELLO, encodeMhiHello(version), { version });
    await channel.write(hello);
    const { message } = await readMhiFrame(channel, version, helloTimeoutMs);
    logReceived(log, channel, `MHI HELLO wire version ${version}`);
    if (!message) continue;
    if (message.type !== MSG_HELLO_ACK) {
      log(`Unexpected MHI reply type 0x${message.type.toString(16).padStart(2, "0")}.`);
      continue;
    }
    const ack = parseHelloAck(message.payload);
    if (!ack) {
      log("Malformed MHI HELLO_ACK.");
      continue;
    }
    log(`Native MHI session: ${ack.name} firmware ${ack.fw}, wire version ${ack.selectedVersion}.`);
    log("Entering bootloader via native MHI.");
    const enter = encodeMhiFrame(MSG_ENTER_BOOTLOADER, new Uint8Array(), { version, seq: 1 });
    await channel.write(enter);
    const entry = await waitForNativeEntry(
      channel, version, 1, entryAckTimeoutMs, bootTimeoutMs);
    logReceived(log, channel, "Native ENTER_BOOTLOADER");
    if (entry.bootK) {
      log("Bootloader ready.");
      return { recognized: true, entered: true, versionLetter: null };
    }
    log(entry.acked
      ? "ENTER_BOOTLOADER acknowledged; no bootloader K prompt seen."
      : "No ENTER_BOOTLOADER ACK or bootloader K prompt seen.");
    log("Probing bootloader with V.");
    await channel.write(encoder.encode("V"));
    try {
      const letter = await readVersionReply(channel, versionTimeoutMs);
      logReceived(log, channel, "Version probe V");
      log(`Bootloader version: ${letter} (${chipFromBootloaderVersion(letter)}).`);
      return { recognized: true, entered: true, versionLetter: letter };
    } catch (error) {
      logReceived(log, channel, "Version probe V");
      log(`Native bootloader entry failed: ${error.message}`);
      return { recognized: true, entered: false, versionLetter: null };
    }
  }
  return { recognized: false, entered: false, versionLetter: null };
}

export async function enterBootloader(channel, options = {}) {
  const log = options.log ?? (() => {});
  const drainQuietMs = options.drainQuietMs ?? 50;
  const drainTotalMs = options.drainTotalMs ?? 2000;

  log("Flushing serial input.");
  const discarded = await channel.drain(drainQuietMs, drainTotalMs);
  if (discarded) log(`Discarded ${discarded} input byte(s).`);
  logReceived(log, channel, "Initial flush");

  const native = await tryNativeBootloader(channel, options);
  if (native.entered) return native.versionLetter;
  if (native.recognized) {
    log("Native bootloader entry did not respond; trying legacy sequence.");
  } else {
    log("No native MHI response; using legacy bootloader entry.");
  }
  await channel.drain(drainQuietMs, Math.min(drainTotalMs, 500));
  logReceived(log, channel, "Flush before legacy entry");
  return await enterLegacyBootloader(channel, { ...options, skipFlush: true });
}

export async function enterLegacyBootloader(channel, options = {}) {
  const log = options.log ?? (() => {});
  const drainQuietMs = options.drainQuietMs ?? 50;
  const drainTotalMs = options.drainTotalMs ?? 2000;
  const probeTimeoutMs = options.probeTimeoutMs ?? 1500;
  const getallDelayMs = options.getallDelayMs ?? 500;
  const bootTimeoutMs = options.bootTimeoutMs ?? 15000;
  const versionTimeoutMs = options.versionTimeoutMs ?? 5000;
  const skipFlush = options.skipFlush ?? false;

  if (!skipFlush) {
    log("Flushing serial input.");
    const discarded = await channel.drain(drainQuietMs, drainTotalMs);
    if (discarded) log(`Discarded ${discarded} input byte(s).`);
    logReceived(log, channel, "Initial flush");
  }

  log("Probing for a stranded bootloader.");
  await channel.write(LEGACY_PROBE);
  const probe = await channel.readByte(probeTimeoutMs);
  logReceived(log, channel, "Probe R");
  let versionLetter = null;
  if (probe === 0x4B) {
    log("Found bootloader waiting for a flash.");
  } else {
    log("Sending GETALL flush frames.");
    for (let i = 0; i < 3; i++) {
      await channel.write(LEGACY_GETALL);
      await sleep(getallDelayMs);
      await channel.drain(Math.min(20, drainQuietMs), 1000);
    }
    await channel.drain(Math.min(20, drainQuietMs), 1000);
    logReceived(log, channel, "GETALL flush");
    log("Entering bootloader mode.");
    await channel.write(LEGACY_ENTRY);
    if (await waitForBootloaderK(channel, bootTimeoutMs)) {
      logReceived(log, channel, "Waiting for bootloader K");
      log("Bootloader ready.");
    } else {
      logReceived(log, channel, "Waiting for bootloader K");
      log("No K seen; probing with V.");
      await channel.write(new TextEncoder().encode("V"));
      try {
        versionLetter = await readVersionReply(channel, versionTimeoutMs);
        logReceived(log, channel, "Version probe V");
      } catch (error) {
        logReceived(log, channel, "Version probe V");
        throw new FlashError(`bootloader mode not detected after C0 0D 37 C0: ${error.message}`);
      }
      log("Bootloader ready (version probe).");
    }
  }
  return versionLetter;
}

export async function sendHexLines(channel, lines, options = {}) {
  const log = options.log ?? (() => {});
  const progress = options.progress ?? (() => {});
  const firstLineDelayMs = options.firstLineDelayMs ?? 100;
  const responseTimeoutMs = options.responseTimeoutMs ?? 10000;
  const total = lines.length;
  const encoder = new TextEncoder();

  for (let index = 0; index < total; index++) {
    const data = encoder.encode(lines[index] + "\n");
    if (index === 0) {
      for (const b of data) {
        await channel.write(Uint8Array.of(b));
        if (firstLineDelayMs > 0) await sleep(firstLineDelayMs);
      }
    } else {
      await channel.write(data);
    }

    const reply = await channel.readByte(responseTimeoutMs);
    if (reply === null) {
      throw new FlashError(`no response from bootloader after line ${index + 1}`);
    }
    if (reply > 0x7F) {
      throw new FlashError(`non-ASCII bootloader response after line ${index + 1}`);
    }
    const response = String.fromCharCode(reply);
    const isLast = index === total - 1;
    if (response === "K") {
      if (isLast) throw new FlashError("bootloader acknowledged EOF with K, expected Z");
    } else if (response === "Z") {
      if (!isLast) {
        throw new FlashError(`bootloader rebooted early after line ${index + 1} of ${total}`);
      }
      progress(index + 1, total);
      return index + 1;
    } else if (response === "F") {
      throw new FlashError("bootloader reported flash failure (F)");
    } else if (response === "N") {
      throw new FlashError(`bootloader reported line checksum error (N) at line ${index + 1}`);
    } else if (response === "X") {
      throw new FlashError(`bootloader reported invalid character (X) at line ${index + 1}`);
    } else {
      throw new FlashError(`unexpected bootloader response ${JSON.stringify(response)} after line ${index + 1}`);
    }
    progress(index + 1, total);
    if (index % 32 === 0) await sleep(0);
  }
  throw new FlashError("bootloader did not signal completion");
}

export async function flashParsedImage(channel, parsed, options = {}) {
  const log = options.log ?? (() => {});
  const progress = options.progress ?? (() => {});
  const { target, lines } = parseHexText(parsed.lines.join("\n"));
  if (target !== parsed.target) throw new FlashError("mismatched hex target");
  if (target === "unknown") {
    throw new FlashError("unknown hex file target (no flashtnc fingerprint)");
  }

  const recorder = new RecordingChannel(channel);
  let versionLetter = await enterBootloader(recorder, options);
  if (versionLetter === null) {
    log("Reading bootloader version.");
    try {
      versionLetter = await readBootloaderVersion(recorder, options.versionTimeoutMs ?? 5000);
      logReceived(log, recorder, "Version probe V");
    } catch (error) {
      logReceived(log, recorder, "Version probe V");
      throw error;
    }
  }
  const chip = chipFromBootloaderVersion(versionLetter);
  log(`Bootloader version: ${versionLetter} (${chip}).`);
  if (chip !== target) {
    try {
      await channel.write(new TextEncoder().encode("R"));
    } catch {}
    throw new FlashError(`chip mismatch: bootloader reports ${chip}, hex file targets ${target}`);
  }
  log(`Target matches hex file: ${chip}; starting transfer.`);
  const started = Date.now();
  const count = await sendHexLines(channel, lines, { ...options, log, progress });
  log(`Wrote ${count} hex lines in ${((Date.now() - started) / 1000).toFixed(1)} s.`);
  return count;
}
