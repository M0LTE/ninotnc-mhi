# NinoTNC N9600A4r2 "hello world" modem: build and checks.
#
# XC16 v2.10 is required to rebuild firmware/app.hex. Override XC16_BIN if the
# compiler is not on PATH, for example:
#   make XC16_BIN=/opt/microchip/xc16/v2.10/bin
#
# Host tests need only gcc and python3.

XC16_BIN ?= $(dir $(shell command -v xc16-gcc 2>/dev/null))
XC16_GCC ?= $(if $(XC16_BIN),$(XC16_BIN)/xc16-gcc,xc16-gcc)
XC16_BIN2HEX ?= $(if $(XC16_BIN),$(XC16_BIN)/xc16-bin2hex,xc16-bin2hex)
CC ?= gcc

BUILD_DIR := firmware/build
APP_ELF := $(BUILD_DIR)/app.elf
APP_HEX := $(BUILD_DIR)/app.hex

# CHIP=256 (default, dsPIC33EP256GP502, stock v3.44 bootloader) or
# CHIP=512 (dsPIC33EP512GP502, pin-compatible, stock v4.44 bootloader and
# 48 KB RAM). CHIP=512 OFDM builds enable the Z=32 single-block extension.
CHIP ?= 256
ifeq ($(CHIP),256)
CHIP_SUFFIX :=
XC16_CPU := 33EP256GP502
TARGET := 256gp
LINKER_SCRIPT := firmware/linker/p33EP256GP502_app.gld
STOCK_BOOTLOADER_PC := 0x29400
BOOT_BIN := bootloader/bootloader_256gp_v3.44.bin
TARGET_DEFS :=
else ifeq ($(CHIP),512)
CHIP_SUFFIX := -512
XC16_CPU := 33EP512GP502
TARGET := 512gp
LINKER_SCRIPT := firmware/linker/p33EP512GP502_app.gld
STOCK_BOOTLOADER_PC := 0x54400
BOOT_BIN := bootloader/bootloader_512gp_v4.44.bin
TARGET_DEFS := -DAPP_CHIP_512=1
else
$(error CHIP must be 256 or 512)
endif

# MODE=mule (default v0.4.0 1200 AFSK), mode0/mode2/mode4 (v0.4.0 GFSK),
# mode7/mode12/mode14 (v0.4.0 AFSK 1200/300), mode1/mode3 (v0.4.0 C4FSK),
# mode5/8/9/10/11 (v0.4.0 PSK) or ofdm (v0.6.1 256GP / v0.7.2 512GP adaptive
# 192-198). Switch modes or chips with a clean or let the stamp rebuild.
MODE ?= mule
FW_VERSION := 0.4.0
APP_CFLAGS_EXTRA :=
OFDM_CODEC_SRC := firmware/src/modem/m0_ofdm.c
ifeq ($(MODE),mule)
APP_MODE_DEF := 6
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-native-v$(FW_VERSION).hex
else ifeq ($(MODE),mode0)
APP_MODE_DEF := 0
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-mode0-v$(FW_VERSION).hex
else ifeq ($(MODE),mode1)
APP_MODE_DEF := 1
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-mode1-v$(FW_VERSION).hex
else ifeq ($(MODE),mode2)
APP_MODE_DEF := 2
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-mode2-v$(FW_VERSION).hex
else ifeq ($(MODE),mode3)
APP_MODE_DEF := 3
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-mode3-v$(FW_VERSION).hex
else ifeq ($(MODE),mode4)
APP_MODE_DEF := 4
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-mode4-v$(FW_VERSION).hex
else ifeq ($(MODE),mode5)
APP_MODE_DEF := 5
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-mode5-v$(FW_VERSION).hex
else ifeq ($(MODE),mode7)
APP_MODE_DEF := 7
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-mode7-v$(FW_VERSION).hex
else ifeq ($(MODE),mode8)
APP_MODE_DEF := 8
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-mode8-v$(FW_VERSION).hex
else ifeq ($(MODE),mode9)
APP_MODE_DEF := 9
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-mode9-v$(FW_VERSION).hex
else ifeq ($(MODE),mode10)
APP_MODE_DEF := 10
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-mode10-v$(FW_VERSION).hex
else ifeq ($(MODE),mode11)
APP_MODE_DEF := 11
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-mode11-v$(FW_VERSION).hex
else ifeq ($(MODE),mode12)
APP_MODE_DEF := 12
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-mode12-v$(FW_VERSION).hex
else ifeq ($(MODE),mode14)
APP_MODE_DEF := 14
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-mode14-v$(FW_VERSION).hex
else ifeq ($(MODE),ofdm)
APP_MODE_DEF := 192
ifeq ($(CHIP),512)
FW_VERSION := 0.7.2
TARGET_DEFS += -DM0_OFDM_ENABLE_Z32=1
# m0_prog.h uses explicit table reads for OFDM constants so the upper
# data window stays mapped to the work union. Keep small constants in RAM.
APP_CFLAGS_EXTRA := -mconst-in-data
OFDM_CODEC_SRC := firmware/src/modem/m0_ofdm_z32.c
else
FW_VERSION := 0.6.1
APP_CFLAGS_EXTRA :=
OFDM_CODEC_SRC := firmware/src/modem/m0_ofdm.c
endif
FW_HEX := $(BUILD_DIR)/N9600A$(CHIP_SUFFIX)-ofdm-v$(FW_VERSION).hex
else
$(error MODE must be mule, mode0..mode14 (except 6/13), or ofdm)
endif
MODE_STAMP := $(BUILD_DIR)/.mode-$(CHIP)-$(MODE)

CFLAGS_XC16 := -mcpu=$(XC16_CPU) -O2 -mlarge-code -Wall -Wextra \
	-DAPP_MODE=$(APP_MODE_DEF) $(TARGET_DEFS) $(APP_CFLAGS_EXTRA) -Ifirmware/src \
	$(if $(filter 1 2 3 4 5 7 8 9 10 11 14,$(APP_MODE_DEF)),-DIL2P_MAX_FRAME_BYTES=514) \
	$(if $(filter 1 3,$(APP_MODE_DEF)),-DIL2P_SYNC_WORD=0x57DF7FUL) \
	-Wl,--script=$(LINKER_SCRIPT) \
	-Wl,--defsym=_stock_bootloader=$(STOCK_BOOTLOADER_PC) \
	-Wl,-Map=$(BUILD_DIR)/app.map

FW_SOURCES := \
	firmware/src/main.c \
	firmware/src/board.c \
	firmware/src/app.c \
	firmware/src/host/wire.c \
	firmware/src/modem/ax25.c

ifeq ($(APP_MODE_DEF),6)
FW_SOURCES += firmware/src/modem/hdlc.c firmware/src/modem/afsk.c
else ifeq ($(APP_MODE_DEF),192)
FW_SOURCES += firmware/src/modem/ofdm.c $(OFDM_CODEC_SRC) \
	firmware/src/modem/m0_adapt.c
else ifeq ($(filter $(APP_MODE_DEF),1 3),)
ifeq ($(filter $(APP_MODE_DEF),0 2 4),)
ifeq ($(filter $(APP_MODE_DEF),7 12 14),)
FW_SOURCES += firmware/src/modem/hdlc.c firmware/src/modem/afsk.c \
	firmware/src/modem/il2p.c firmware/src/modem/qpsk_rx.c \
	firmware/src/modem/dsp_fir.s
ifeq ($(filter $(APP_MODE_DEF),8 10),)
FW_SOURCES += firmware/src/modem/qpsk_tx.c
else
FW_SOURCES += firmware/src/modem/bpsk_tx.c
endif
else
FW_SOURCES += firmware/src/modem/hdlc.c firmware/src/modem/il2p.c \
	firmware/src/modem/afsk_tx.c firmware/src/modem/afsk_rx.c \
	firmware/src/modem/dsp_fir.s
endif
else
FW_SOURCES += firmware/src/modem/hdlc.c firmware/src/modem/il2p.c \
	firmware/src/modem/gfsk_tx.c firmware/src/modem/gfsk_rx.c \
	firmware/src/modem/dsp_fir.s
endif
else
FW_SOURCES += firmware/src/modem/il2p.c firmware/src/modem/c4fsk_tx.c \
	firmware/src/modem/c4fsk_rx.c firmware/src/modem/dsp_fir.s
endif

MODEM_SOURCES := \
	firmware/src/modem/ax25.c \
	firmware/src/modem/hdlc.c \
	firmware/src/modem/kiss.c \
	firmware/src/modem/afsk.c

.PHONY: all firmware images test host-test image-test python-test perf-test perf-ofdm wav direwolf-test qpsk-wav c4fsk-wav afsk-wav gfsk-wav qpsk-rx-oracle c4fsk-rx-decode afsk-rx-decode gfsk-rx-decode clean

all: firmware

firmware: $(FW_HEX)

images:
	@set -e; \
	rm -rf $(BUILD_DIR); \
	for mode in mule mode0 mode1 mode2 mode3 mode4 mode5 mode7 mode8 mode9 mode10 mode11 mode12 mode14 ofdm; do \
		$(MAKE) --no-print-directory CHIP=256 MODE=$$mode XC16_BIN=$(XC16_BIN) firmware; \
	done; \
	$(MAKE) --no-print-directory CHIP=512 MODE=ofdm XC16_BIN=$(XC16_BIN) firmware

$(MODE_STAMP):
	@mkdir -p $(BUILD_DIR)
	@rm -f $(BUILD_DIR)/.mode-*
	@touch $@

$(APP_ELF): firmware/src/pulse.h $(MODE_STAMP) $(FW_SOURCES) firmware/src/board.h firmware/src/app.h \
		firmware/src/host/wire.h firmware/src/modem/ax25.h \
		firmware/src/modem/hdlc.h firmware/src/modem/kiss.h \
		firmware/src/modem/afsk.h firmware/src/modem/il2p.h \
		firmware/src/modem/qpsk_tx.h firmware/src/modem/qpsk_tx_tables.inc \
		firmware/src/modem/bpsk_tx.h firmware/src/modem/bpsk_tx_tables.inc \
		firmware/src/modem/c4fsk_tx.h firmware/src/modem/c4fsk_rx.h \
		firmware/src/modem/c4fsk_tables.inc \
		firmware/src/modem/qpsk_rx.h firmware/src/modem/qpsk_rx_tables.inc \
		firmware/src/modem/il2p.c firmware/src/modem/qpsk_tx.c \
		firmware/src/modem/bpsk_tx.c firmware/src/modem/qpsk_rx.c \
		firmware/src/modem/c4fsk_tx.c firmware/src/modem/c4fsk_rx.c \
		firmware/src/modem/afsk_tx.c firmware/src/modem/afsk_tx.h \
		firmware/src/modem/afsk_rx.c firmware/src/modem/afsk_rx.h \
		firmware/src/modem/afsk_tables.inc \
		firmware/src/modem/gfsk_tx.c firmware/src/modem/gfsk_tx.h \
		firmware/src/modem/gfsk_rx.c firmware/src/modem/gfsk_rx.h \
		firmware/src/modem/gfsk_tables.inc \
		firmware/src/modem/ofdm.c firmware/src/modem/ofdm.h firmware/src/modem/ofdm_tables.inc \
		firmware/src/modem/m0_ofdm.c firmware/src/modem/m0_ofdm_z32.c \
		firmware/src/modem/m0_ofdm.h firmware/src/modem/m0_prog.h \
		firmware/src/modem/m0_adapt.c firmware/src/modem/m0_adapt.h \
		firmware/src/modem/m0_header_gen.inc firmware/src/modem/m0_header_decode.inc \
		firmware/src/modem/m0_payload_base_tables.inc firmware/src/modem/m0_format_table.inc \
		firmware/src/modem/m0_payload_base_tables_z32.inc firmware/src/modem/m0_format_table_z32.inc \
		firmware/src/modem/m0_training_prefilter.inc firmware/src/modem/il2p.c firmware/src/modem/il2p.h \
		firmware/src/modem/qpsk_tx.h firmware/src/modem/qpsk_rx.h \
		$(LINKER_SCRIPT)
	@mkdir -p $(BUILD_DIR)
	$(XC16_GCC) $(CFLAGS_XC16) $(FW_SOURCES) -o $@

$(APP_HEX): $(APP_ELF)
	cd $(BUILD_DIR) && $(XC16_BIN2HEX) app.elf >/dev/null

$(FW_HEX): $(APP_HEX) $(BOOT_BIN) tools/build_image.py
	python3 tools/build_image.py $(APP_HEX) -t $(TARGET) -b $(BOOT_BIN) -o $@

HELLO_WAV := $(BUILD_DIR)/hello-world.wav

$(HELLO_WAV): tools/gen_hello_wav.c $(MODEM_SOURCES)
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -Ifirmware/src -o $(BUILD_DIR)/gen_hello_wav \
		tools/gen_hello_wav.c $(MODEM_SOURCES)
	./$(BUILD_DIR)/gen_hello_wav $@

wav: $(HELLO_WAV)

# Optional independent check using Dire Wolf's atest, if installed.
direwolf-test: $(HELLO_WAV)
	@command -v atest >/dev/null 2>&1 || { echo "atest (direwolf) not installed"; exit 2; }
	@atest -B 1200 $(HELLO_WAV) 2>&1 | tee $(BUILD_DIR)/atest.log | tail -8
	@grep -q 'HELLO>CQ:hello world' $(BUILD_DIR)/atest.log

$(BUILD_DIR)/test_modem: tests/test_modem.c $(MODEM_SOURCES)
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -o $@ tests/test_modem.c $(MODEM_SOURCES) -lm

$(BUILD_DIR)/test_wire: tests/test_wire.c firmware/src/host/wire.c \
		firmware/src/host/wire.h firmware/src/modem/ax25.c \
		firmware/src/modem/ax25.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -Ifirmware/src -o $@ tests/test_wire.c \
		firmware/src/host/wire.c firmware/src/modem/ax25.c

OFDM_TEST_SOURCES := tests/test_ofdm.c firmware/src/modem/ofdm.c \
		firmware/src/modem/ofdm.h firmware/src/modem/ofdm_tables.inc \
		firmware/src/modem/m0_ofdm.c firmware/src/modem/m0_ofdm_z32.c \
		firmware/src/modem/m0_ofdm.h firmware/src/modem/m0_prog.h \
		firmware/src/modem/m0_adapt.c firmware/src/modem/m0_adapt.h \
		firmware/src/modem/m0_header_gen.inc firmware/src/modem/m0_header_decode.inc \
		firmware/src/modem/m0_payload_base_tables.inc firmware/src/modem/m0_format_table.inc \
		firmware/src/modem/m0_payload_base_tables_z32.inc firmware/src/modem/m0_format_table_z32.inc \
		firmware/src/modem/m0_training_prefilter.inc \
		tests/fixtures/m0_ref_hello_12k.raw \
		tests/fixtures/m0_bench_capture_12k.raw \
		tests/fixtures/m0_ref_var12_12k.raw \
		tests/fixtures/m0_ref_var12_cfo5_12k.raw \
		tests/fixtures/m0_ref_var12_cfo6_12k.raw \
		tests/fixtures/m0_ref_var12_cfo_m6_12k.raw \
		tests/fixtures/m0_ref_var12_cfo12_12k.raw \
		tests/fixtures/m0_ref_var12_cfo_m12_12k.raw \
		tests/fixtures/m0_ref_var12_cfo25_12k.raw \
		tests/fixtures/m0_ref_var12_cfo_m25_12k.raw \
		tests/fixtures/m0_ref_var12_cfo50_12k.raw \
		tests/fixtures/m0_ref_var12_cfo_m50_12k.raw \
		tests/fixtures/m0_ref_var12_cfo100_12k.raw \
		tests/fixtures/m0_ref_var12_cfo_m100_12k.raw \
		tests/fixtures/m0_ref_var12_cfo120_12k.raw \
		tests/fixtures/m0_ref_var12_cfo_m120_12k.raw \
		tests/fixtures/m0_ref_fmt198_8_cfo100_12k.raw \
		tests/fixtures/m0_ref_fmt198_8_cfo_m100_12k.raw \
		tests/fixtures/m0_ref_hello_cfo100_12k.raw \
		tests/fixtures/m0_ref_hello_cfo_m100_12k.raw \
		tests/fixtures/m0_ref_fmt193_12k.raw \
		tests/fixtures/m0_ref_fmt198_8_12k.raw \
		tests/fixtures/m0_ref_report194_12k.raw \
		tests/fixtures/m0_ref_prelude194_12k.raw \
		tests/fixtures/m0_ref_ident192_12k.raw \
		tests/fixtures/m0_ref_fmt192_68_12k.raw
$(BUILD_DIR)/test_ofdm: $(OFDM_TEST_SOURCES)
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -Ifirmware/src -o $@ tests/test_ofdm.c \
		firmware/src/modem/ofdm.c firmware/src/modem/m0_ofdm.c \
		firmware/src/modem/m0_adapt.c

$(BUILD_DIR)/test_ofdm_z32: $(OFDM_TEST_SOURCES)
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -DM0_OFDM_ENABLE_Z32=1 -Ifirmware/src -o $@ \
		tests/test_ofdm.c firmware/src/modem/ofdm.c \
		firmware/src/modem/m0_ofdm_z32.c firmware/src/modem/m0_adapt.c

$(BUILD_DIR)/test_adapt: tests/test_adapt.c firmware/src/modem/m0_adapt.c \
		firmware/src/modem/m0_adapt.h firmware/src/modem/m0_prog.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -DM0_OFDM_ENABLE_Z32=1 -Ifirmware/src -o $@ tests/test_adapt.c \
		firmware/src/modem/m0_adapt.c

$(BUILD_DIR)/test_qpsk_tx: tests/test_qpsk_tx.c firmware/src/modem/qpsk_tx.c \
		firmware/src/modem/qpsk_tx.h firmware/src/modem/qpsk_tx_tables.inc \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src -o $@ \
		tests/test_qpsk_tx.c firmware/src/modem/qpsk_tx.c \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c

$(BUILD_DIR)/test_bpsk_tx: tests/test_bpsk_tx.c firmware/src/modem/bpsk_tx.c \
		firmware/src/modem/bpsk_tx.h firmware/src/modem/bpsk_tx_tables.inc \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src -o $@ \
		tests/test_bpsk_tx.c firmware/src/modem/bpsk_tx.c \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c

$(BUILD_DIR)/test_c4fsk: tests/test_c4fsk.c firmware/src/modem/c4fsk_tx.c \
		firmware/src/modem/c4fsk_tx.h firmware/src/modem/c4fsk_rx.c \
		firmware/src/modem/c4fsk_rx.h firmware/src/modem/c4fsk_tables.inc \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c \
		tests/fixtures/c4fsk_mode3_pdn_57k6.raw \
		tests/fixtures/c4fsk_mode1_pdn_57k6.raw
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src \
		-DIL2P_SYNC_WORD=0x57DF7FUL -o $@ \
		tests/test_c4fsk.c firmware/src/modem/c4fsk_tx.c \
		firmware/src/modem/c4fsk_rx.c firmware/src/modem/il2p.c \
		firmware/src/modem/ax25.c

$(BUILD_DIR)/test_il2p: tests/test_il2p.c firmware/src/modem/il2p.c \
		firmware/src/modem/il2p.h firmware/src/modem/ax25.c \
		firmware/src/modem/ax25.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src -o $@ tests/test_il2p.c \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c

$(BUILD_DIR)/test_qpsk_rx: tests/test_qpsk_rx.c firmware/src/modem/qpsk_rx.c \
		firmware/src/modem/qpsk_rx.h firmware/src/modem/qpsk_rx_tables.inc \
		firmware/src/modem/qpsk_tx.c firmware/src/modem/qpsk_tx.h \
		firmware/src/modem/qpsk_tx_tables.inc \
		firmware/src/modem/bpsk_tx.c firmware/src/modem/bpsk_tx.h \
		firmware/src/modem/bpsk_tx_tables.inc firmware/src/modem/il2p.c \
		firmware/src/modem/ax25.c
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src -o $@ \
		tests/test_qpsk_rx.c firmware/src/modem/qpsk_rx.c \
		firmware/src/modem/qpsk_tx.c firmware/src/modem/bpsk_tx.c \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c

$(BUILD_DIR)/test_afsk_modes: tests/test_afsk_modes.c \
		firmware/src/modem/afsk_tx.c firmware/src/modem/afsk_tx.h \
		firmware/src/modem/afsk_rx.c firmware/src/modem/afsk_rx.h \
		firmware/src/modem/afsk_tables.inc firmware/src/modem/il2p.c \
		firmware/src/modem/hdlc.c firmware/src/modem/ax25.c \
		tests/fixtures/afsk_mode7_stock_57k6.raw \
		tests/fixtures/afsk_mode12_stock_57k6.raw \
		tests/fixtures/afsk_mode14_stock_57k6.raw
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src \
		-DIL2P_MAX_FRAME_BYTES=514 -o $@ tests/test_afsk_modes.c \
		firmware/src/modem/afsk_tx.c firmware/src/modem/afsk_rx.c \
		firmware/src/modem/il2p.c firmware/src/modem/hdlc.c \
		firmware/src/modem/ax25.c

$(BUILD_DIR)/test_gfsk_modes: tests/test_gfsk_modes.c \
		firmware/src/modem/gfsk_tx.c firmware/src/modem/gfsk_tx.h \
		firmware/src/modem/gfsk_rx.c firmware/src/modem/gfsk_rx.h \
		firmware/src/modem/gfsk_tables.inc firmware/src/modem/il2p.c \
		firmware/src/modem/hdlc.c firmware/src/modem/ax25.c \
		tests/fixtures/gfsk_mode0_pdn_57k6.raw \
		tests/fixtures/gfsk_mode2_pdn_57k6.raw \
		tests/fixtures/gfsk_mode4_pdn_57k6.raw
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src \
		-DIL2P_MAX_FRAME_BYTES=514 -o $@ tests/test_gfsk_modes.c \
		firmware/src/modem/gfsk_tx.c firmware/src/modem/gfsk_rx.c \
		firmware/src/modem/il2p.c firmware/src/modem/hdlc.c \
		firmware/src/modem/ax25.c

$(BUILD_DIR)/test_app: tests/test_app.c firmware/src/pulse.h firmware/src/app.c \
		firmware/src/board.h tests/board_stub/xc.h tests/board_stub/libpic30.h \
		$(MODEM_SOURCES) firmware/src/host/wire.c firmware/src/host/wire.h
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -Itests/board_stub -Ifirmware/src -o $@ \
		tests/test_app.c $(MODEM_SOURCES) firmware/src/host/wire.c

host-test: $(BUILD_DIR)/test_app $(BUILD_DIR)/test_modem $(BUILD_DIR)/test_wire $(BUILD_DIR)/test_c4fsk $(BUILD_DIR)/test_il2p $(BUILD_DIR)/test_ofdm $(BUILD_DIR)/test_ofdm_z32 $(BUILD_DIR)/test_adapt $(BUILD_DIR)/test_qpsk_tx $(BUILD_DIR)/test_bpsk_tx $(BUILD_DIR)/test_qpsk_rx $(BUILD_DIR)/test_afsk_modes $(BUILD_DIR)/test_gfsk_modes
	./$(BUILD_DIR)/test_app
	./$(BUILD_DIR)/test_modem
	./$(BUILD_DIR)/test_wire
	./$(BUILD_DIR)/test_c4fsk
	./$(BUILD_DIR)/test_il2p
	./$(BUILD_DIR)/test_ofdm
	./$(BUILD_DIR)/test_ofdm_z32
	./$(BUILD_DIR)/test_adapt
	./$(BUILD_DIR)/test_qpsk_tx
	./$(BUILD_DIR)/test_bpsk_tx
	./$(BUILD_DIR)/test_qpsk_rx
	./$(BUILD_DIR)/test_afsk_modes
	./$(BUILD_DIR)/test_gfsk_modes

$(BUILD_DIR)/gen_qpsk_wav: tools/gen_qpsk_wav.c firmware/src/modem/qpsk_tx.c \
		firmware/src/modem/qpsk_tx.h firmware/src/modem/qpsk_tx_tables.inc \
		firmware/src/modem/bpsk_tx.c firmware/src/modem/bpsk_tx.h \
		firmware/src/modem/bpsk_tx_tables.inc \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src -o $@ \
		tools/gen_qpsk_wav.c firmware/src/modem/qpsk_tx.c \
		firmware/src/modem/bpsk_tx.c \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c

qpsk-wav: $(BUILD_DIR)/gen_qpsk_wav
	./$(BUILD_DIR)/gen_qpsk_wav 9 hello $(BUILD_DIR)/mode9-hello.wav
	./$(BUILD_DIR)/gen_qpsk_wav 5 q0aaa $(BUILD_DIR)/mode5-q0aaa.wav
	./$(BUILD_DIR)/gen_qpsk_wav 8 hello $(BUILD_DIR)/mode8-hello.wav
	./$(BUILD_DIR)/gen_qpsk_wav 10 hello $(BUILD_DIR)/mode10-hello.wav
	./$(BUILD_DIR)/gen_qpsk_wav 11 hello $(BUILD_DIR)/mode11-hello.wav

$(BUILD_DIR)/gen_c4fsk_wav: tools/gen_c4fsk_wav.c firmware/src/modem/c4fsk_tx.c \
		firmware/src/modem/c4fsk_tx.h firmware/src/modem/c4fsk_tables.inc \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src -o $@ \
		tools/gen_c4fsk_wav.c firmware/src/modem/c4fsk_tx.c \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c

c4fsk-wav: $(BUILD_DIR)/gen_c4fsk_wav
	./$(BUILD_DIR)/gen_c4fsk_wav 3 hello $(BUILD_DIR)/mode3-hello.wav
	./$(BUILD_DIR)/gen_c4fsk_wav 1 hello $(BUILD_DIR)/mode1-hello.wav

$(BUILD_DIR)/c4fsk_rx_decode: tools/c4fsk_rx_decode.c firmware/src/modem/c4fsk_rx.c \
		firmware/src/modem/c4fsk_rx.h firmware/src/modem/c4fsk_tables.inc \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src \
		-DIL2P_SYNC_WORD=0x57DF7FUL -o $@ \
		tools/c4fsk_rx_decode.c firmware/src/modem/c4fsk_rx.c \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c

c4fsk-rx-decode: $(BUILD_DIR)/c4fsk_rx_decode

$(BUILD_DIR)/qpsk_rx_decode: tools/qpsk_rx_decode.c firmware/src/modem/qpsk_rx.c \
		firmware/src/modem/qpsk_rx.h firmware/src/modem/qpsk_rx_tables.inc \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src -o $@ \
		tools/qpsk_rx_decode.c firmware/src/modem/qpsk_rx.c \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c -lm

PDN_SAMPLES ?= ../pdn-soundmodem/samples
qpsk-rx-oracle: $(BUILD_DIR)/qpsk_rx_decode
	python3 tools/qpsk_rx_fixtures.py --decoder $(BUILD_DIR)/qpsk_rx_decode --samples "$(PDN_SAMPLES)"

$(BUILD_DIR)/gen_afsk_wav: tools/gen_afsk_wav.c firmware/src/modem/afsk_tx.c \
		firmware/src/modem/afsk_tx.h firmware/src/modem/afsk_tables.inc \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src -o $@ \
		tools/gen_afsk_wav.c firmware/src/modem/afsk_tx.c \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c

afsk-wav: $(BUILD_DIR)/gen_afsk_wav
	./$(BUILD_DIR)/gen_afsk_wav 7 hello $(BUILD_DIR)/mode7-hello.wav
	./$(BUILD_DIR)/gen_afsk_wav 12 hello $(BUILD_DIR)/mode12-hello.wav
	./$(BUILD_DIR)/gen_afsk_wav 14 hello $(BUILD_DIR)/mode14-hello.wav

$(BUILD_DIR)/gen_gfsk_wav: tools/gen_gfsk_wav.c firmware/src/modem/gfsk_tx.c \
		firmware/src/modem/gfsk_tx.h firmware/src/modem/gfsk_tables.inc \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src -o $@ \
		tools/gen_gfsk_wav.c firmware/src/modem/gfsk_tx.c \
		firmware/src/modem/il2p.c firmware/src/modem/ax25.c

gfsk-wav: $(BUILD_DIR)/gen_gfsk_wav
	./$(BUILD_DIR)/gen_gfsk_wav 0 hello $(BUILD_DIR)/mode0-hello.wav
	./$(BUILD_DIR)/gen_gfsk_wav 2 hello $(BUILD_DIR)/mode2-hello.wav
	./$(BUILD_DIR)/gen_gfsk_wav 4 hello $(BUILD_DIR)/mode4-hello.wav

$(BUILD_DIR)/afsk_rx_decode: tools/afsk_rx_decode.c firmware/src/modem/afsk_rx.c \
		firmware/src/modem/afsk_rx.h firmware/src/modem/afsk_tables.inc \
		firmware/src/modem/il2p.c firmware/src/modem/hdlc.c \
		firmware/src/modem/ax25.c
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src \
		-DIL2P_MAX_FRAME_BYTES=514 -o $@ tools/afsk_rx_decode.c \
		firmware/src/modem/afsk_rx.c firmware/src/modem/il2p.c \
		firmware/src/modem/hdlc.c firmware/src/modem/ax25.c

afsk-rx-decode: $(BUILD_DIR)/afsk_rx_decode

$(BUILD_DIR)/gfsk_rx_decode: tools/gfsk_rx_decode.c firmware/src/modem/gfsk_rx.c \
		firmware/src/modem/gfsk_rx.h firmware/src/modem/gfsk_tables.inc \
		firmware/src/modem/il2p.c firmware/src/modem/hdlc.c \
		firmware/src/modem/ax25.c
	@mkdir -p $(BUILD_DIR)
	$(CC) -O2 -Wall -Wextra -std=c99 -Ifirmware/src \
		-DIL2P_MAX_FRAME_BYTES=514 -o $@ tools/gfsk_rx_decode.c \
		firmware/src/modem/gfsk_rx.c firmware/src/modem/il2p.c \
		firmware/src/modem/hdlc.c firmware/src/modem/ax25.c

gfsk-rx-decode: $(BUILD_DIR)/gfsk_rx_decode

image-test: $(FW_HEX)
	python3 tools/verify_image.py $(FW_HEX) -t $(TARGET)
	python3 tests/test_image.py $(FW_HEX)
	python3 tests/test_tools.py

python-test:
	python3 tests/test_ninotnc_host.py

perf-test:
	python3 tools/sim_perf.py $(if $(XC16_BIN),--xc16-bin $(XC16_BIN),)

perf-ofdm:
	python3 tools/sim_perf_ofdm.py $(if $(XC16_BIN),--xc16-bin $(XC16_BIN),)

test: host-test image-test python-test

clean:
	rm -rf $(BUILD_DIR)
