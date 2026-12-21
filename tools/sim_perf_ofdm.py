#!/usr/bin/env python3
"""Deterministic dsPIC cycle benchmark for the 512GP OFDM decoder.

Runs XC16 sim30 harnesses on the dsPIC33EP512GP502 memory layout:

- the committed M0LTE.OfdmFm reference format-192 68-symbol (80-byte)
  burst through the streaming receiver in 1024-sample 12 kHz chunks,
  reporting total cycles, average cycles per 12 kHz sample and whether
  the frame decoded;
- the payload LDPC decoder on deliberately unsatisfiable Z=32 and Z=64
  blocks for its bounded M0_LDPC_PAYLOAD_ITERATIONS (8) iterations, to
  measure the worst-case decode work of the extended single-block formats;
- one eight-row `m0_rx_service()` slice on the first eight check rows
  of each lifting, to measure the main-loop blocking slice;
- one format-192 maximum payload symbol render at drive offset 0 and 3,
  to check TX table reads, the bounded clip-filter peak and the 44 ms
  symbol budget.

At the 57.604 kHz Timer3 tick the 66.36 MIPS part has 5530 cycles per
12 kHz sample; the 1024-entry 12 kHz ADC ring covers about 85 ms, or
5.64 M cycles. Firmware runs the payload decode one check row at a time
from the main loop (eight rows per service call) and drains the ADC ring
while it is pending, so no single slice blocks the ring; the clean burst
and capped LDPC totals show the time-sliced CPU cost.

Usage:
  python3 tools/sim_perf_ofdm.py [--xc16-bin DIR] [--skip-ldpc] [--keep]
"""
from __future__ import annotations

import argparse
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
FIXTURE = ROOT / "tests" / "fixtures" / "m0_ref_fmt192_68_12k.raw"
LINKER = ROOT / "firmware" / "linker" / "p33EP512GP502_app.gld"
CHUNK = 1024
TAIL_SAMPLES = 2048
FCY = 66360000.0
SAMPLE_RATE_12K = 12000.0
RING_MS = 1024.0 * 1000.0 / SAMPLE_RATE_12K

HARNESS = r'''#include <xc.h>
#include <stdint.h>
#include "modem/m0_ofdm.h"
static m0_rx_t rx __attribute__((eds));
volatile uint32_t frames;
volatile uint32_t fails;
volatile uint32_t header_fails;
volatile int16_t bench_buf[1024];
static void rx_cb(void *user, uint32_t from_key, uint32_t for_key,
                  uint8_t has_for, uint8_t protocol, uint8_t addressing,
                  uint8_t destination, const uint8_t *datagram, uint16_t len)
{
    (void)user; (void)from_key; (void)for_key; (void)has_for;
    (void)protocol; (void)addressing; (void)destination;
    if (datagram != 0 && len == 80u) frames++;
}
static void fail_cb(void *user, uint8_t sender, uint8_t destination,
                    uint8_t format, uint8_t payload_symbols)
{
    (void)user; (void)sender; (void)destination; (void)format;
    (void)payload_symbols; fails++;
}
static void hf_cb(void *user) { (void)user; header_fails++; }
__attribute__((noinline)) static void bench_ready_mark(void) {
    __asm__ volatile ("" ::: "memory");
}
__attribute__((noinline)) static void bench_chunk_done(void) {
    __asm__ volatile ("" ::: "memory");
}
int main(void)
{
    uint32_t i;
    DSRPAG = 1;
    DSWPAG = 1;
    m0_rx_init(&rx, rx_cb, 0);
    m0_rx_set_fail_callback(&rx, fail_cb);
    m0_rx_set_header_fail_callback(&rx, hf_cb);
    bench_ready_mark();
    for (;;) {
        for (i = 0; i < 1024u; i++) {
            m0_rx_push_sample(&rx, bench_buf[i]);
        }
        bench_chunk_done();
    }
}
'''

LDPC_HARNESS = r'''#include <xc.h>
#include <stdint.h>
#include "modem/m0_ofdm.h"
#include "modem/m0_ofdm_z32.c"
static int8_t llr[M0_OFDM_CW_BITS];
static int8_t chk[506 * 32];
static int16_t tmp[27 * M0_OFDM_PAYLOAD_MAX_Z];
volatile int result;
__attribute__((noinline)) static void bench_done(void) {
    __asm__ volatile ("" ::: "memory");
}
int main(void)
{
    m0_ldpc_desc_t d;
    uint16_t ib = 0u;
    uint8_t rows = 0u;
    uint8_t z = BENCH_Z;
    uint16_t cw_bits;
    uint16_t i;
    uint32_t r = 0x12345678ul;
    DSRPAG = 1;
    DSWPAG = 1;
    (void)m0_format_entry(BENCH_FORMAT, BENCH_SYMBOLS, &ib, NULL, NULL, NULL);
    m0_format_entry(BENCH_FORMAT, BENCH_SYMBOLS, NULL, NULL, &rows, NULL);
    cw_bits = (uint16_t)((24u + rows) * z);
    for (i = 0u; i < cw_bits; i++) {
        r ^= r << 13; r ^= r >> 17; r ^= r << 5;
        llr[i] = (int8_t)((int32_t)(r & 0xFFu) - 128);
    }
    d.rows = rows;
    d.cols = (uint8_t)(24u + rows);
    d.z = z;
    d.kb = 24u;
    d.cw_bits = cw_bits;
    d.edges = M0_PRD_U16(m0_payload_row_start, rows);
    d.header = 0u;
    d.known_start = 0u;
    d.known_end = 0u;
    d.short_per = 0;
    result = m0_ldpc_decode(&d, llr, chk, tmp, M0_LDPC_PAYLOAD_ITERATIONS);
    bench_done();
    for (;;) {}
}
'''

SLICE_HARNESS = r'''#include <xc.h>
#include <stdint.h>
#include <string.h>
#include "modem/m0_ofdm.h"
void ofdm_fft512(int16_t *re, int16_t *im, int inverse)
{
    (void)re; (void)im; (void)inverse;
}
void ofdm_tx_complex_symbol(const int16_t grid_re[OFDM_CARRIERS],
                            const int16_t grid_im[OFDM_CARRIERS],
                            int16_t out[OFDM_SYMBOL_SAMPLES],
                            int16_t fft_re[OFDM_FFT_SIZE],
                            int16_t fft_im[OFDM_FFT_SIZE])
{
    (void)grid_re; (void)grid_im; (void)out; (void)fft_re; (void)fft_im;
}
void ofdm_fft512_drive_filter(int16_t *re, int16_t *im, uint8_t inverse)
{
    (void)re; (void)im; (void)inverse;
}
#include "modem/m0_ofdm_z32.c"
static m0_rx_t rx __attribute__((eds));
__attribute__((noinline)) static void bench_done(void) {
    __asm__ volatile ("" ::: "memory");
}
int main(void)
{
    uint16_t i;
    uint32_t r = 0x12345678ul;
    DSRPAG = 1;
    DSWPAG = 1;
    memset(&rx, 0, sizeof(rx));
    for (i = 0u; i < M0_OFDM_CW_BITS; i++) {
        r ^= r << 13; r ^= r >> 17; r ^= r << 5;
        rx.l.llr[i] = (int8_t)((int32_t)(r & 0xFFu) - 128);
    }
    rx.format = BENCH_FORMAT;
    rx.payload_symbols = BENCH_SYMBOLS;
    rx.state = M0_RX_DECODE;
    rx.decode_iter = 1u;
    rx.decode_row = 0u;
    m0_rx_service(&rx, 8u);
    bench_done();
    for (;;) {}
}
'''

RENDER_HARNESS = r'''#include <xc.h>
#include <stdint.h>
#include <string.h>
#include "modem/m0_ofdm.h"
static m0_tx_t tx __attribute__((eds));
static int16_t out[M0_OFDM_SYMBOL_SAMPLES];
static uint8_t msg[186];
volatile uint32_t peak;
__attribute__((noinline)) static void bench_ready_mark(void) {
    __asm__ volatile ("" ::: "memory");
}
__attribute__((noinline)) static void bench_done(void) {
    __asm__ volatile ("" ::: "memory");
}
int main(void)
{
    uint16_t i;
    DSRPAG = 1;
    DSWPAG = 1;
    for (i = 0u; i < 186u; i++) {
        msg[i] = (uint8_t)(i * 7u + 3u);
    }
    if (m0_tx_prepare_ex(&tx, 192u, 1u, 0u, 7u, 0x3ccb0a96ul, 0ul,
                         0x55u, NULL, msg, 175u, 0u) != 0) {
        return 1;
    }
    m0_tx_set_drive_offset(&tx, RENDER_OFFSET);
    bench_ready_mark();
    m0_tx_render_symbol(&tx, 30u, out);
    peak = 0u;
    for (i = 0u; i < M0_OFDM_SYMBOL_SAMPLES; i++) {
        int32_t v = out[i];
        uint32_t a = (uint32_t)(v < 0 ? -v : v);
        if (a > peak) peak = a;
    }
    bench_done();
    for (;;) {}
}
'''

def find_xc16(arg: str | None) -> pathlib.Path:
    candidates = []
    if arg:
        candidates.append(pathlib.Path(arg))
    import os
    env = os.environ.get("XC16_BIN")
    if env:
        candidates.append(pathlib.Path(env))
    candidates.append(pathlib.Path("/opt/microchip/xc16/v2.10/bin"))
    gcc = shutil.which("xc16-gcc")
    if gcc:
        candidates.append(pathlib.Path(gcc).resolve().parent)
    for path in candidates:
        if (path / "xc16-gcc").is_file() and (path / "sim30").is_file():
            return path
    raise SystemExit("xc16-gcc and sim30 not found; pass --xc16-bin DIR")


def compile_harness(xc16: pathlib.Path, work: pathlib.Path, name: str,
                    source: str, extra_sources: list[pathlib.Path],
                    flags: list[str], map_name: str) -> pathlib.Path:
    cpath = work / f"{name}.c"
    cpath.write_text(source)
    elf = work / f"{name}.elf"
    cmd = [
        str(xc16 / "xc16-gcc"), "-mcpu=33EP512GP502", "-O2",
        "-mlarge-code", "-Wall", "-Wextra",
        f"-I{ROOT / 'firmware' / 'src'}",
        f"-Wl,--script={LINKER}",
        "-Wl,--defsym=_stock_bootloader=0x54400",
        f"-Wl,-Map={work / map_name}",
        *flags, str(cpath), *[str(s) for s in extra_sources],
        "-o", str(elf),
    ]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(r.stdout)
        sys.stderr.write(r.stderr)
        raise SystemExit(f"compile failed for {name}")
    return elf


def symbol_addr(xc16: pathlib.Path, elf: pathlib.Path, symbol: str) -> int:
    nm = subprocess.check_output([str(xc16 / "xc16-nm"), str(elf)], text=True)
    m = re.search(r"^([0-9a-f]+)\s+\S\s+" + re.escape(symbol) + r"$", nm, re.M)
    if not m:
        raise SystemExit(f"missing symbol {symbol}")
    return int(m.group(1), 16)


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


def cycles_from_sim(out: str) -> list[int]:
    return [int(v) for v in re.findall(r"Execution cycles:\s*(\d+)", out)]


def run_burst(xc16: pathlib.Path, work: pathlib.Path) -> tuple[int, float, float, int]:
    elf = compile_harness(
        xc16, work, "rx_bench", HARNESS,
        [ROOT / "firmware/src/modem/ofdm.c",
         ROOT / "firmware/src/modem/m0_ofdm_z32.c"],
        ["-DM0_OFDM_ENABLE_Z32=1", "-DAPP_CHIP_512=1", "-mconst-in-data"],
        "rx_bench.map")
    buf = symbol_addr(xc16, elf, "_bench_buf")
    ready = symbol_addr(xc16, elf, "_bench_ready_mark")
    done = symbol_addr(xc16, elf, "_bench_chunk_done")
    frames = symbol_addr(xc16, elf, "_frames")
    reset = symbol_addr(xc16, elf, "__reset")
    raw = FIXTURE.read_bytes()
    samples = list(struct.unpack("<%dh" % (len(raw) // 2), raw))
    samples += [0] * TAIL_SAMPLES
    nchunks = (len(samples) + CHUNK - 1) // CHUNK
    cmds = [
        "LD dspic33epsuper", "AF 66360000", f"LC {elf}",
        f"BS 0x{ready:x}", f"BS 0x{done:x}",
        f"PS 0x{reset:x}", "E", "DP",
    ]
    for k in range(nchunks):
        seg = samples[k * CHUNK:(k + 1) * CHUNK]
        seg += [0] * (CHUNK - len(seg))
        (work / f"chunk{k}.hex").write_text(ihex(buf, seg))
        cmds += [f"LF chunk{k}.hex", "E", "DP"]
    cmds += [f"DF 0x{frames:x} 0x{frames:x}", "Q"]
    (work / "run.cmd").write_text("\n".join(cmds) + "\n")
    out = subprocess.run(
        [str(xc16 / "sim30")], cwd=str(work),
        stdin=open(work / "run.cmd"),
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=1800,
    ).stdout.decode("latin1", errors="replace")
    (work / "rx_sim.out").write_text(out)
    cycles = cycles_from_sim(out)
    if len(cycles) != nchunks + 1:
        sys.stderr.write(out[-2000:])
        raise SystemExit("simulator cycle count mismatch (RX)")
    per = [cycles[i] - cycles[i - 1] for i in range(1, len(cycles))]
    total = cycles[-1] - cycles[0]
    m = re.search(r"RAM Locations Memory dump.*?\nLoc <[^>]+>\s+([0-9a-f]{4})",
                  out, re.S)
    frame_count = int(m.group(1), 16) if m else 0
    return total, total / len(samples), float(max(per)), frame_count


def run_ldpc(xc16: pathlib.Path, work: pathlib.Path, z: int,
             symbols: int) -> tuple[int, int]:
    name = f"ldpc_z{z}"
    src = LDPC_HARNESS.replace("BENCH_Z", f"{z}u")
    src = src.replace("BENCH_FORMAT", "192u")
    src = src.replace("BENCH_SYMBOLS", f"{symbols}u")
    elf = compile_harness(
        xc16, work, name, src,
        [ROOT / "firmware/src/modem/ofdm.c"],
        ["-DM0_OFDM_ENABLE_Z32=1", "-DAPP_CHIP_512=1", "-mconst-in-data"],
        f"{name}.map")
    done = symbol_addr(xc16, elf, "_bench_done")
    result = symbol_addr(xc16, elf, "_result")
    reset = symbol_addr(xc16, elf, "__reset")
    cmds = [
        "LD dspic33epsuper", "AF 66360000", f"LC {elf}",
        f"PS 0x{reset:x}", f"BS 0x{done:x}", "E", "DP",
        f"DF 0x{result:x} 0x{result:x}", "Q",
    ]
    (work / f"{name}.cmd").write_text("\n".join(cmds) + "\n")
    out = subprocess.run(
        [str(xc16 / "sim30")], cwd=str(work),
        stdin=open(work / f"{name}.cmd"),
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=1800,
    ).stdout.decode("latin1", errors="replace")
    (work / f"{name}_sim.out").write_text(out)
    cycles = cycles_from_sim(out)
    m = re.search(r"RAM Locations Memory dump.*?\nLoc <[^>]+>\s+([0-9a-f]{4})",
                  out, re.S)
    if len(cycles) != 1 or not m:
        sys.stderr.write(out[-2000:])
        raise SystemExit(f"simulator LDPC result missing for Z={z}")
    return cycles[0], int(m.group(1), 16)


def run_slice(xc16: pathlib.Path, work: pathlib.Path, z: int,
              symbols: int) -> int:
    name = f"slice_z{z}"
    src = SLICE_HARNESS.replace("BENCH_FORMAT", "192u")
    src = src.replace("BENCH_SYMBOLS", f"{symbols}u")
    elf = compile_harness(
        xc16, work, name, src,
        [],
        ["-DM0_OFDM_ENABLE_Z32=1", "-DAPP_CHIP_512=1", "-mconst-in-data"],
        f"{name}.map")
    done = symbol_addr(xc16, elf, "_bench_done")
    reset = symbol_addr(xc16, elf, "__reset")
    cmds = [
        "LD dspic33epsuper", "AF 66360000", f"LC {elf}",
        f"PS 0x{reset:x}", f"BS 0x{done:x}", "E", "DP", "Q",
    ]
    (work / f"{name}.cmd").write_text("\n".join(cmds) + "\n")
    out = subprocess.run(
        [str(xc16 / "sim30")], cwd=str(work),
        stdin=open(work / f"{name}.cmd"),
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=1800,
    ).stdout.decode("latin1", errors="replace")
    (work / f"{name}_sim.out").write_text(out)
    cycles = cycles_from_sim(out)
    if len(cycles) != 1:
        sys.stderr.write(out[-2000:])
        raise SystemExit(f"simulator slice cycle count missing for Z={z}")
    return cycles[0]

def run_render(xc16: pathlib.Path, work: pathlib.Path,
               offset: int) -> tuple[int, int]:
    name = f"render_{offset}"
    src = RENDER_HARNESS.replace("RENDER_OFFSET", f"{offset}u")
    elf = compile_harness(
        xc16, work, name, src,
        [ROOT / "firmware/src/modem/ofdm.c",
         ROOT / "firmware/src/modem/m0_ofdm_z32.c"],
        ["-DM0_OFDM_ENABLE_Z32=1", "-DAPP_CHIP_512=1", "-mconst-in-data"],
        f"{name}.map")
    ready = symbol_addr(xc16, elf, "_bench_ready_mark")
    done = symbol_addr(xc16, elf, "_bench_done")
    peak = symbol_addr(xc16, elf, "_peak")
    reset = symbol_addr(xc16, elf, "__reset")
    cmds = [
        "LD dspic33epsuper", "AF 66360000", f"LC {elf}",
        f"BS 0x{ready:x}", f"BS 0x{done:x}",
        f"PS 0x{reset:x}", "E", "DP", "E", "DP",
        f"DF 0x{peak:x} 0x{peak:x}", "Q",
    ]
    (work / f"{name}.cmd").write_text("\n".join(cmds) + "\n")
    out = subprocess.run(
        [str(xc16 / "sim30")], cwd=str(work),
        stdin=open(work / f"{name}.cmd"),
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600,
    ).stdout.decode("latin1", errors="replace")
    (work / f"{name}_sim.out").write_text(out)
    cycles = cycles_from_sim(out)
    m = re.search(r"RAM Locations Memory dump.*?\nLoc <[^>]+>\s+([0-9a-f]{4})",
                  out, re.S)
    if len(cycles) != 2 or not m:
        sys.stderr.write(out[-2000:])
        raise SystemExit(f"simulator render result missing for offset {offset}")
    return cycles[1] - cycles[0], int(m.group(1), 16)

def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--xc16-bin", default=None)
    ap.add_argument("--skip-ldpc", action="store_true")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args(argv)
    xc16 = find_xc16(args.xc16_bin)
    tmp = pathlib.Path(tempfile.mkdtemp(prefix="ninotnc-ofdm-perf-"))
    try:
        total, avg, worst, frames = run_burst(xc16, tmp)
        budget = FCY / SAMPLE_RATE_12K
        print(f"OFDM Z32 max burst: frames={frames} total_cycles={total} "
              f"avg_c/sample={avg:.1f} "
              f"avg_budget_pct={avg / budget * 100.0:.1f}")
        ok = frames == 1
        symbol_budget = 528.0 * budget
        for offset in (0, 3):
            rcyc, peak = run_render(xc16, tmp, offset)
            print(f"TX format-192 symbol offset {offset}: "
                  f"cycles={rcyc} ms={rcyc * 1000.0 / FCY:.2f} "
                  f"symbol_budget_pct={rcyc / symbol_budget * 100.0:.1f} "
                  f"peak={peak}")
            if offset == 3 and (rcyc > int(symbol_budget) or peak > 1410):
                ok = False
        if not args.skip_ldpc:
            for z, symbols in ((32, 68), (64, 136)):
                cyc, res = run_ldpc(xc16, tmp, z, symbols)
                print(f"LDPC Z{z} 8-iteration bad block: result=0x{res:04x} "
                      f"cycles={cyc} ms={cyc * 1000.0 / FCY:.1f}")
                slice_cyc = run_slice(xc16, tmp, z, symbols)
                print(f"Z{z} 8-row decode service slice (rows 0..7): "
                      f"cycles={slice_cyc} ms={slice_cyc * 1000.0 / FCY:.2f}")
                if slice_cyc > 1024.0 * budget:
                    ok = False
                if res != 0xFFFF:
                    ok = False
        _ = worst
        if args.keep:
            print(f"work directory: {tmp}")
        return 0 if ok else 1
    finally:
        if not args.keep:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
