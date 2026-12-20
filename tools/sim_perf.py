#!/usr/bin/env python3
"""Deterministic dsPIC cycle benchmark for the PSK and C4FSK receivers.

Builds a small ELF for each receiver mode, feeds a full 57600 Hz reference
waveform through it in 1024-sample chunks under the XC16 sim30 simulator, and
reports instruction cycles per input sample. The simulator counts chip cycles
instead of wall-clock time, so the result is independent of host load.

Each mode must decode the frame and keep every 1024-sample chunk below the
1152 cycles/sample real-time budget of the 66.36 MIPS dsPIC33EP256GP502 at
57.604 kHz.

Usage:
  python3 tools/sim_perf.py [--xc16-bin DIR] [--mode M ...] [--keep]
"""
from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LINKER = ROOT / "firmware" / "linker" / "p33EP256GP502_app.gld"
CHUNK = 1024
CYCLE_BUDGET = 1152.0  # 66.36 MHz / 57.604 kHz

MODES = [
    (0, "mode0", "gfsk"),
    (1, "mode1", "c4fsk"),
    (2, "mode2", "gfsk"),
    (3, "mode3", "c4fsk"),
    (4, "mode4", "gfsk"),
    (5, "mode5", "qpsk"),
    (7, "mode7", "afsk"),
    (8, "mode8", "qpsk"),
    (9, "mode9", "qpsk"),
    (10, "mode10", "qpsk"),
    (11, "mode11", "qpsk"),
    (12, "mode12", "afsk"),
    (14, "mode14", "afsk"),
]


def find_xc16(arg: str | None) -> Path:
    candidates = []
    if arg:
        candidates.append(Path(arg))
    env = os.environ.get("XC16_BIN")
    if env:
        candidates.append(Path(env))
    candidates.append(Path("/opt/microchip/xc16/v2.10/bin"))
    gcc = shutil.which("xc16-gcc")
    if gcc:
        candidates.append(Path(gcc).resolve().parent)
    for path in candidates:
        if (path / "xc16-gcc").is_file() and (path / "sim30").is_file():
            return path
    raise SystemExit("xc16-gcc and sim30 not found; pass --xc16-bin DIR")


def make_wavs(work: Path) -> dict[str, Path]:
    """Build the host WAV generators and render the reference hello bursts."""
    env = os.environ.copy()
    targets = [
        "firmware/build/gen_qpsk_wav",
        "firmware/build/gen_c4fsk_wav",
        "firmware/build/gen_afsk_wav",
        "firmware/build/gen_gfsk_wav",
    ]
    subprocess.run(
        ["make", "-s", "-C", str(ROOT), *targets],
        check=True,
        env=env,
        stdout=subprocess.DEVNULL,
    )
    wavs: dict[str, Path] = {}
    for mode, name, kind in MODES:
        out = work / f"{name}.wav"
        if kind == "c4fsk":
            gen_name = "gen_c4fsk_wav"
        elif kind == "afsk":
            gen_name = "gen_afsk_wav"
        elif kind == "gfsk":
            gen_name = "gen_gfsk_wav"
        else:
            gen_name = "gen_qpsk_wav"
        gen = ROOT / "firmware" / "build" / gen_name
        subprocess.run(
            [str(gen), str(mode), "hello", str(out),
             "--txdelay-ms", "50"],
            check=True,
            stdout=subprocess.DEVNULL,
        )
        wavs[name] = out
    return wavs


def read_pcm(path: Path) -> list[int]:
    with wave.open(str(path), "rb") as w:
        if w.getnchannels() != 1 or w.getsampwidth() != 2:
            raise SystemExit(f"unsupported WAV format: {path}")
        if w.getframerate() != 57600:
            raise SystemExit(f"expected 57600 Hz WAV: {path}")
        raw = w.readframes(w.getnframes())
    return list(int.from_bytes(raw[i:i + 2], "little", signed=True)
                for i in range(0, len(raw), 2))


def ihex(base_addr: int, words: list[int]) -> str:
    lines = []
    i = 0
    while i < len(words):
        n = min(24, len(words) - i)
        data = bytearray()
        for v in words[i:i + n]:
            v &= 0xFFFF
            data.append(v & 0xFF)
            data.append((v >> 8) & 0xFF)
        addr = base_addr + 2 * i
        rec = [len(data), (addr >> 8) & 0xFF, addr & 0xFF, 0] + list(data)
        rec.append((-sum(rec)) & 0xFF)
        lines.append(":" + "".join(f"{b:02x}" for b in rec))
        i += n
    lines.append(":00000001ff")
    return "\n".join(lines) + "\n"


def build_harness(xc16: Path, work: Path, mode: int, kind: str) -> dict:
    extra_srcs = []
    if kind == "c4fsk":
        hdr = "modem/c4fsk_rx.h"
        typ = "c4fsk_rx_t"
        init = f"c4fsk_rx_init(&rx, {mode}u, cb, 0);"
        push = "c4fsk_rx_push_sample(&rx, bench_buf[i]);"
        srcs = [
            ROOT / "firmware" / "src" / "modem" / "c4fsk_rx.c",
            ROOT / "firmware" / "src" / "modem" / "dsp_fir.s",
        ]
        defs = ["-DIL2P_MAX_FRAME_BYTES=514",
                "-DIL2P_SYNC_WORD=0x57DF7FUL"]
    elif kind == "afsk":
        hdr = "modem/afsk_rx.h"
        typ = "afsk_rx_t"
        init = f"afsk_rx_init(&rx, {mode}u, cb, 0);"
        push = "afsk_rx_push_sample(&rx, bench_buf[i]);"
        srcs = [
            ROOT / "firmware" / "src" / "modem" / "afsk_rx.c",
            ROOT / "firmware" / "src" / "modem" / "dsp_fir.s",
        ]
        extra_srcs = [ROOT / "firmware" / "src" / "modem" / "hdlc.c"]
        defs = ["-DIL2P_MAX_FRAME_BYTES=514"]
    elif kind == "gfsk":
        hdr = "modem/gfsk_rx.h"
        typ = "gfsk_rx_t"
        init = f"gfsk_rx_init(&rx, {mode}u, cb, 0);"
        push = "gfsk_rx_push_sample(&rx, bench_buf[i]);"
        srcs = [
            ROOT / "firmware" / "src" / "modem" / "gfsk_rx.c",
            ROOT / "firmware" / "src" / "modem" / "dsp_fir.s",
        ]
        extra_srcs = [ROOT / "firmware" / "src" / "modem" / "hdlc.c"]
        defs = ["-DIL2P_MAX_FRAME_BYTES=514"]
    else:
        hdr = "modem/qpsk_rx.h"
        typ = "qpsk_rx_t"
        init = f"qpsk_rx_init(&rx, {mode}u, cb, 0);"
        push = "qpsk_rx_push_sample(&rx, bench_buf[i]);"
        srcs = [
            ROOT / "firmware" / "src" / "modem" / "qpsk_rx.c",
            ROOT / "firmware" / "src" / "modem" / "dsp_fir.s",
        ]
        defs = ["-DIL2P_MAX_FRAME_BYTES=514"]
    source = f"""#include <stdint.h>
#include "{hdr}"
static {typ} rx;
volatile uint32_t frames;
volatile int16_t bench_buf[{CHUNK}];
static void cb(void *user, const uint8_t *frame, uint16_t len) {{
    (void)user; (void)frame; (void)len; frames++;
}}
__attribute__((noinline)) static void bench_ready_mark(void) {{
    __asm__ volatile ("" ::: "memory");
}}
__attribute__((noinline)) static void bench_chunk_done(void) {{
    __asm__ volatile ("" ::: "memory");
}}
int main(void) {{
    uint32_t i;
    {init}
    bench_ready_mark();
    for (;;) {{
        for (i = 0; i < {CHUNK}; i++) {{
            {push}
        }}
        bench_chunk_done();
    }}
}}
"""
    cpath = work / "harness.c"
    cpath.write_text(source)
    elf = work / "harness.elf"
    cmd = [
        str(xc16 / "xc16-gcc"), "-mcpu=33EP256GP502", "-O2",
        "-mlarge-code", "-Wall", "-Wextra",
        f"-I{ROOT / 'firmware' / 'src'}", f"-I{work}",
        f"-Wl,--script={LINKER}",
        "-Wl,--defsym=_stock_bootloader=0x29400",
        *defs, str(cpath), *map(str, srcs),
        *map(str, extra_srcs),
        str(ROOT / "firmware" / "src" / "modem" / "il2p.c"),
        str(ROOT / "firmware" / "src" / "modem" / "ax25.c"),
        "-o", str(elf),
    ]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(r.stdout)
        sys.stderr.write(r.stderr)
        raise SystemExit(f"compile failed for mode {mode}")
    nm = subprocess.check_output([str(xc16 / "xc16-nm"), str(elf)],
                                 text=True)

    def addr(symbol: str) -> int:
        m = re.search(r"^([0-9a-f]+)\s+\S\s+" + symbol + r"$", nm, re.M)
        if not m:
            raise SystemExit(f"missing symbol {symbol}")
        return int(m.group(1), 16)

    return {
        "ready": addr("_bench_ready_mark"),
        "done": addr("_bench_chunk_done"),
        "frames": addr("_frames"),
        "buf": addr("_bench_buf"),
    }


def run_mode(xc16: Path, work: Path, mode: int, name: str, kind: str,
             wav: Path) -> tuple[int, float, float, int]:
    info = build_harness(xc16, work, mode, kind)
    samples = read_pcm(wav)
    nchunks = (len(samples) + CHUNK - 1) // CHUNK
    chunk_files = []
    for k in range(nchunks):
        seg = samples[k * CHUNK:(k + 1) * CHUNK]
        seg = seg + [0] * (CHUNK - len(seg))
        path = work / f"chunk{k}.hex"
        path.write_text(ihex(info["buf"], seg))
        chunk_files.append(path.name)
    cmds = [
        "LD dspic33epsuper", "AF 66360000", "LC harness.elf",
        f"BS 0x{info['ready']:x}", f"BS 0x{info['done']:x}",
        "PS 0", "E", "DP",
    ]
    for cname in chunk_files:
        cmds.extend([f"LF {cname}", "E", "DP"])
    cmds.extend([f"DF 0x{info['frames']:x} 0x{info['frames']:x}", "Q"])
    cmd_path = work / "run.cmd"
    cmd_path.write_text("\n".join(cmds) + "\n")
    out = subprocess.run(
        [str(xc16 / "sim30")],
        cwd=str(work), stdin=open(cmd_path),
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        timeout=600,
    ).stdout.decode("latin1", errors="replace")
    cycles = [int(v) for v in
              re.findall(r"Execution cycles:\s*(\d+)", out)]
    if len(cycles) != nchunks + 1:
        sys.stderr.write(out[-2000:])
        raise SystemExit(f"simulator cycle count mismatch for {name}")
    m = re.search(r"RAM Locations Memory dump.*?\nLoc <[^>]+>\s+"
                  r"([0-9a-f]{4})", out)
    frames = int(m.group(1), 16) if m else 0
    per_chunk = [cycles[i] - cycles[i - 1]
                 for i in range(1, len(cycles))]
    total = cycles[-1] - cycles[0]
    avg = total / len(samples)
    worst = max(per_chunk) / CHUNK if per_chunk else 0.0
    return total, avg, worst, frames


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--xc16-bin", default=None)
    ap.add_argument("--mode", type=int, action="append",
                    help="mode number to run (default: all)")
    ap.add_argument("--keep", action="store_true",
                    help="keep the temporary working directory")
    args = ap.parse_args()
    xc16 = find_xc16(args.xc16_bin)
    selected = args.mode or [m for m, _, _ in MODES]
    tmp = Path(tempfile.mkdtemp(prefix="ninotnc-sim-"))
    try:
        wavs = make_wavs(tmp)
        failed = False
        print("mode name       samples chunks frames     total "
              "avg_c/s max_c/s budget")
        for mode, name, kind in MODES:
            if mode not in selected:
                continue
            work = tmp / f"work_{name}"
            work.mkdir()
            wav = wavs[name]
            nsamples = len(read_pcm(wav))
            nchunks = (nsamples + CHUNK - 1) // CHUNK
            total, avg, worst, frames = run_mode(
                xc16, work, mode, name, kind, wav)
            budget_pct = 100.0 * worst / CYCLE_BUDGET
            print(f"{mode:4d} {name:<10s} {nsamples:7d} {nchunks:6d} "
                  f"{frames:6d} {total:9d} {avg:7.1f} {worst:7.1f} "
                  f"{budget_pct:5.1f}%")
            if frames != 1 or worst >= CYCLE_BUDGET:
                failed = True
        if args.keep:
            print(f"work directory: {tmp}")
        return 1 if failed else 0
    finally:
        if not args.keep:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
