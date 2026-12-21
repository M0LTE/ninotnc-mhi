import {
  WebSerialChannel,
  FlashError,
  parseHexText,
  flashParsedImage,
} from "./flasher.js";

const IMAGES = {
  stock: {
    url: "stock/N9600A-v3-44.hex",
    name: "NinoTNC stock v3.44",
    note: "Original NinoTNC N9600A v3.44 firmware for the 256GP board.",
  },
  mode0: {
    url: "firmware/N9600A-mode0-v0.4.0.hex",
    name: "NinoTNC mode 0, MHI v0.4.0",
    note: "9600 baud GFSK, AX.25 HDLC with G3RUH scrambling.",
  },
  mode1: {
    url: "firmware/N9600A-mode1-v0.4.0.hex",
    name: "NinoTNC mode 1, MHI v0.4.0",
    note: "19200 bit/s C4FSK, 9600 baud, baseband, IL2P+CRC.",
  },
  mode2: {
    url: "firmware/N9600A-mode2-v0.4.0.hex",
    name: "NinoTNC mode 2, MHI v0.4.0",
    note: "9600 baud GFSK, IL2P+CRC.",
  },
  mode3: {
    url: "firmware/N9600A-mode3-v0.4.0.hex",
    name: "NinoTNC mode 3, MHI v0.4.0",
    note: "9600 bit/s C4FSK, 4800 baud, baseband, IL2P+CRC.",
  },
  mode9: {
    url: "firmware/N9600A-mode9-v0.4.0.hex",
    name: "NinoTNC mode 9, MHI v0.4.0",
    note: "600 bit/s QPSK, 300 baud, 1500 Hz carrier, IL2P+CRC.",
  },
  mode4: {
    url: "firmware/N9600A-mode4-v0.4.0.hex",
    name: "NinoTNC mode 4, MHI v0.4.0",
    note: "4800 baud GFSK, IL2P+CRC.",
  },
  mode5: {
    url: "firmware/N9600A-mode5-v0.4.0.hex",
    name: "NinoTNC mode 5, MHI v0.4.0",
    note: "3600 bit/s QPSK, 1800 baud, 1650 Hz carrier, IL2P+CRC.",
  },
  mode7: {
    url: "firmware/N9600A-mode7-v0.4.0.hex",
    name: "NinoTNC mode 7, MHI v0.4.0",
    note: "1200 baud Bell 202 AFSK, IL2P+CRC.",
  },
  mode8: {
    url: "firmware/N9600A-mode8-v0.4.0.hex",
    name: "NinoTNC mode 8, MHI v0.4.0",
    note: "300 bit/s BPSK, 300 baud, 1500 Hz carrier, IL2P+CRC, 500 Hz chunk.",
  },
  mode10: {
    url: "firmware/N9600A-mode10-v0.4.0.hex",
    name: "NinoTNC mode 10, MHI v0.4.0",
    note: "1200 bit/s BPSK, 1200 baud, 1500 Hz carrier, IL2P+CRC.",
  },
  mode11: {
    url: "firmware/N9600A-mode11-v0.4.0.hex",
    name: "NinoTNC mode 11, MHI v0.4.0",
    note: "2400 bit/s QPSK, 1200 baud, 1500 Hz carrier, IL2P+CRC.",
  },
  mode12: {
    url: "firmware/N9600A-mode12-v0.4.0.hex",
    name: "NinoTNC mode 12, MHI v0.4.0",
    note: "300 baud AFSK, AX.25 HDLC, 1600/1800 Hz tones.",
  },
  mode14: {
    url: "firmware/N9600A-mode14-v0.4.0.hex",
    name: "NinoTNC mode 14, MHI v0.4.0",
    note: "300 baud AFSK, IL2P+CRC, 1600/1800 Hz tones.",
  },
  mule: {
    url: "firmware/N9600A-native-v0.4.0.hex",
    name: "NinoTNC AFSK mule, MHI v0.4.0",
    note: "1200 baud Bell 202 AFSK AX.25 protocol test image.",
  },
  ofdm: {
    url: "firmware/N9600A-ofdm-v0.6.1.hex",
    name: "NinoTNC OFDM-FM format 192, MHI v0.6.1",
    note: "M0LTE.OfdmFm-compatible fixed format 192 host TX, bounded 192-198 codec with report/prelude/identification support; experimental.",
  },
  ofdm512: {
    url: "firmware/N9600A-512-ofdm-v0.7.2.hex",
    name: "NinoTNC 512GP OFDM-FM, MHI v0.7.2",
    note: "512GP board only. Single-block Z=16/Z=32/Z=48/Z=64 192-198 codec, max datagram 175; bounded sliced decode, Tune-item adaptive drive and Quality; offline-prepared, not hardware-validated.",
  },
};

const $ = (id) => document.getElementById(id);
const els = {
  unsupported: $("unsupported"),
  connectBtn: $("connectBtn"),
  disconnectBtn: $("disconnectBtn"),
  portStatus: $("portStatus"),
  imageSelect: $("imageSelect"),
  fileInput: $("fileInput"),
  imageInfo: $("imageInfo"),
  flashBtn: $("flashBtn"),
  progressText: $("progressText"),
  progressBar: $("progressBar"),
  progress: document.querySelector(".progress"),
  log: $("log"),
  clearLogBtn: $("clearLogBtn"),
};

let channel = null;
let busy = false;
let selectedImage = null;
let selectedImageKey = null;
let localFileText = null;
let localFileName = "";

function log(message) {
  const stamp = new Date().toLocaleTimeString([], { hour12: false });
  els.log.textContent += `[${stamp}] ${message}\n`;
  els.log.scrollTop = els.log.scrollHeight;
}

function setStatus(el, text, kind = "") {
  el.textContent = text;
  el.className = "status" + (kind ? " " + kind : "");
}

function setProgress(done, total) {
  const pct = total > 0 ? Math.min(100, Math.round((done / total) * 100)) : 0;
  els.progressBar.style.width = `${pct}%`;
  els.progress.setAttribute("aria-valuenow", String(pct));
  els.progressText.textContent = total > 0 ? `${done} / ${total} lines` : "";
}

function updateButtons() {
  const connected = channel !== null;
  els.connectBtn.disabled = busy || connected;
  els.disconnectBtn.disabled = busy || !connected;
  els.flashBtn.disabled = busy || !connected || selectedImage === null;
  els.imageSelect.disabled = busy;
  els.fileInput.disabled = busy;
}

async function sha256Hex(text) {
  try {
    const bytes = new TextEncoder().encode(text);
    const digest = await crypto.subtle.digest("SHA-256", bytes);
    return [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, "0")).join("");
  } catch {
    return null;
  }
}

async function loadImage(key) {
  selectedImage = null;
  selectedImageKey = key;
  els.imageInfo.className = "image-info";
  els.imageInfo.textContent = "Loading image...";
  updateButtons();
  try {
    let text;
    let filename;
    if (key === "file") {
      if (!localFileText) {
        els.imageInfo.textContent = "Choose a local .hex file.";
        return;
      }
      text = localFileText;
      filename = localFileName;
    } else {
      const spec = IMAGES[key];
      const response = await fetch(spec.url, { cache: "no-store" });
      if (!response.ok) throw new Error(`could not load ${spec.url} (HTTP ${response.status})`);
      text = await response.text();
      filename = spec.url.split("/").pop();
    }
    const parsed = parseHexText(text);
    if (parsed.target === "unknown") {
      throw new Error("unknown hex target: no stock flashtnc chip fingerprint found");
    }
    const hash = await sha256Hex(text);
    selectedImage = { key, filename, parsed, text };
    els.imageInfo.innerHTML =
      `<strong>${escapeHtml(filename)}</strong>\n` +
      `Target: ${parsed.target}\n` +
      `Lines: ${parsed.lines.length}\n` +
      `SHA-256: ${hash ?? "unavailable"}\n` +
      (IMAGES[key]?.note ? escapeHtml(IMAGES[key].note) : "Local Intel HEX image.");
    updateButtons();
  } catch (error) {
    selectedImage = null;
    els.imageInfo.className = "image-info error";
    els.imageInfo.textContent = error.message;
    updateButtons();
  }
}

function escapeHtml(text) {
  return text.replace(/[&<>"']/g, (ch) => ({
    "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;",
  }[ch]));
}

async function connect() {
  if (!navigator.serial) return;
  try {
    const port = await navigator.serial.requestPort();
    const ch = new WebSerialChannel(port);
    await ch.open();
    channel = ch;
    const info = port.getInfo?.() ?? {};
    const ids = info.usbVendorId
      ? ` (USB ${info.usbVendorId.toString(16).padStart(4, "0")}:${(info.usbProductId ?? 0).toString(16).padStart(4, "0")})`
      : "";
    setStatus(els.portStatus, `Connected at 57600 baud${ids}`, "good");
    log(`Connected serial port at 57600 baud${ids}.`);
  } catch (error) {
    log(`Connect failed: ${error.message}`);
    setStatus(els.portStatus, "Not connected", "bad");
  }
  updateButtons();
}

async function disconnect() {
  if (!channel) return;
  await channel.close();
  channel = null;
  setStatus(els.portStatus, "Not connected");
  log("Disconnected.");
  updateButtons();
}

async function flash() {
  if (!channel || !selectedImage || busy) return;
  busy = true;
  updateButtons();
  setProgress(0, selectedImage.parsed.lines.length);
  els.flashBtn.textContent = "Flashing...";
  log(`Flashing ${selectedImage.filename} (${selectedImage.parsed.lines.length} lines, target ${selectedImage.parsed.target}).`);
  try {
    await flashParsedImage(channel, selectedImage.parsed, {
      log,
      progress: (done, total) => {
        setProgress(done, total);
        if (done === total || done % 500 === 0) {
          log(`Lines written: ${done}/${total}`);
        }
      },
    });
    setProgress(selectedImage.parsed.lines.length, selectedImage.parsed.lines.length);
    setStatus(els.progressText, "Flash complete. The board is rebooting.", "good");
    log("Flash successful. The board reboots into the new image.");
    await new Promise((resolve) => setTimeout(resolve, 800));
    await disconnect();
  } catch (error) {
    setStatus(els.progressText, error.message, "bad");
    log(`Flash failed: ${error.message}`);
    log("The board may be waiting in the bootloader. Keep it connected and flash again, or reconnect and retry.");
  } finally {
    busy = false;
    els.flashBtn.textContent = "Flash board";
    updateButtons();
  }
}

els.connectBtn.addEventListener("click", connect);
els.disconnectBtn.addEventListener("click", disconnect);
els.flashBtn.addEventListener("click", flash);
els.clearLogBtn.addEventListener("click", () => { els.log.textContent = ""; });

els.imageSelect.addEventListener("change", () => {
  if (els.imageSelect.value === "file") {
    els.fileInput.hidden = false;
    if (!localFileText) {
      els.imageInfo.textContent = "Choose a local .hex file.";
      selectedImage = null;
      updateButtons();
    } else {
      loadImage("file");
    }
  } else {
    els.fileInput.hidden = true;
    loadImage(els.imageSelect.value);
  }
});

els.fileInput.addEventListener("change", () => {
  const file = els.fileInput.files?.[0];
  if (!file) return;
  localFileName = file.name;
  const reader = new FileReader();
  reader.onload = () => {
    localFileText = String(reader.result ?? "");
    loadImage("file");
  };
  reader.onerror = () => {
    els.imageInfo.className = "image-info error";
    els.imageInfo.textContent = "Could not read the selected file.";
  };
  reader.readAsText(file);
});

if (!navigator.serial) {
  els.unsupported.hidden = false;
  els.connectBtn.disabled = true;
  els.flashBtn.disabled = true;
} else {
  log("Ready. Connect a NinoTNC board to begin.");
}

loadImage(els.imageSelect.value);
updateButtons();
