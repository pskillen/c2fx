# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The c2fx Authors

# Host archive:         make
# External DSP archive: make archive EXTERNAL_DSP=1
# Host tests:           make test
# Refresh bench CRCs:   make crc   (decoder: vectors/expected_crc.txt; encoder: vectors/expected_enc_crc.txt)
# Decode vectors WAV:   make wav
# Check both WAV sets:  make test-wav
# Fixed decoder WAV:    make wavfx
# Encode test PCM:      make enc
# ASan and UBSan:       make sanitize
# Cortex-M4 soft-float: make cross-arm
# CK803S:               make cross-csky
# CK803S, -mdsp -O2:    make cross-csky CSKY_DSP=1
#
# model/ is the host float oracle. `make test` and `make wav` build it.
# The archive and the cross builds do not contain it.
#
# build/c2m_enc <in.pcm> <out.c2> encodes one file: int16 LE, 8 kHz, mono, a
# whole number of 160-sample frames. `make enc` runs it on every test voice and
# signal file and writes build/enc/<set>.c2. build/c2m_dec is the reverse.
# build/c2fx_dec is the fixed-point decoder; `make wavfx` writes build/wavfx/.
#
# ARM_PREFIX and CSKY_PREFIX are the cross tool prefixes, including the
# trailing hyphen.

ARM_PREFIX ?= arm-none-eabi-
CSKY_PREFIX ?= csky-elf-

ifeq ($(C2FX_NO_ENCODER),1)
DECODER_SUFFIX := -decoder
endif

CC ?= gcc
CXX ?= g++
AR ?= ar
NM ?= nm
ifeq ($(EXTERNAL_DSP),1)
BUILD ?= build/host-external-dsp$(DECODER_SUFFIX)
else
BUILD ?= build/host$(DECODER_SUFFIX)
endif

CFLAGS := -std=c99 -Wall -Wextra -Wpedantic -Werror -Wdouble-promotion -Wfloat-conversion
# The C++ consumer test only. The library is C.
CXXFLAGS := -Wall -Wextra -Wpedantic -Werror
EXTRA_CFLAGS ?=
CPPFLAGS := -Iinclude -Isrc/tables

ifeq ($(origin C2FX_VERSION),undefined)
C2FX_VERSION := $(shell git describe --tags --exact-match 2>/dev/null || \
	git rev-parse --short HEAD 2>/dev/null || echo local)
endif
export C2FX_VERSION
VERSION := $(patsubst v%,%,$(C2FX_VERSION))
VERSION_CASES := local 012abcd 1.2.3 1.2.3-rc.4

# Host float model. No -Wdouble-promotion or -Wfloat-conversion: the oracle uses double.
MODEL_CFLAGS := -std=c99 -Wall -Wextra -Wpedantic -Werror
MODEL_CPPFLAGS := -Imodel -Isrc/tables -Iinclude
MODEL_SRCS := model/c2m_frame.c model/c2m_quant.c model/c2m_decode.c model/c2m_lpc.c \
	model/c2m_phase.c model/c2m_synth.c model/c2m_fft.c model/c2m_analysis.c \
	model/c2m_pitch.c model/c2m_voicing.c model/c2m_encode.c
MODEL_OBJS := $(MODEL_SRCS:model/%.c=$(BUILD)/model/%.o)

# The source lists, as an integrator's build takes them.
include c2fx.mk

BUILTIN_DSP_SRCS := $(C2FX_SRCS_DSP)
ifeq ($(EXTERNAL_DSP),1)
HOST_DSP_CPPFLAGS := $(CPPFLAGS)
CPPFLAGS += -DC2FX_EXTERNAL_DSP
HOST_DSP_OBJS := $(BUILTIN_DSP_SRCS:src/dsp/%.c=$(BUILD)/host-dsp/%.o)
endif

SRCS := $(C2FX_SRCS_DECODER) $(C2FX_SRCS_DSP)
ifeq ($(C2FX_NO_ENCODER),1)
CPPFLAGS += -DC2FX_NO_ENCODER
else
SRCS += $(C2FX_SRCS_ENCODER)
ENC_TESTS := $(addprefix $(BUILD)/,test_fx_analysis test_fx_pitch test_fx_voicing test_fx_encode test_fx_encode_centers \
	test_fx_decoder_only_caller)
endif
ifeq ($(EXTERNAL_DSP),1)
SRCS := $(filter-out $(BUILTIN_DSP_SRCS),$(SRCS))
endif
OBJS := $(SRCS:src/%.c=$(BUILD)/%.o)

ifeq ($(BUILD),build/host)
CRC_TOOL := build/c2fx_crc
else
CRC_TOOL := $(BUILD)/c2fx_crc
endif

# -ffreestanding: the library needs only stdint.h and stddef.h, which the compiler itself supplies, so a bare
# toolchain with no C library builds it. -fbuiltin puts back what -ffreestanding turns off, so the code is the same,
# byte for byte, as without the pair. The library still calls memcpy, memset and memmove
# (tools/allowed_undefined.txt).
ARM_CFLAGS := -mcpu=cortex-m4 -mthumb -mfloat-abi=soft -Os -ffreestanding -fbuiltin -ffunction-sections -fdata-sections
CSKY_CFLAGS := -mcpu=ck803s -Os -ffreestanding -fbuiltin -ffunction-sections -fdata-sections
# CSKY_DSP=1 is the speed build for a CK803S with the HI/LO multiply unit:
# -mdsp makes every 32x32->64 product one instruction (it is a call to
# __muldi3 without it), and -O2 is the level it was measured at. Only for
# code that one task runs: see docs/integration.md.
ifeq ($(CSKY_DSP),1)
CSKY_CFLAGS := -mcpu=ck803s -mdsp -O2 -ffreestanding -fbuiltin -ffunction-sections -fdata-sections
endif

.PHONY: all archive test sanitize cross-arm cross-csky clean force wav wavfx enc encfx wavenc \
	crc test-crc test-wav test-external-dsp check-external-dsp test-decoder-only \
	check-sources check-version test-headers

all: archive

archive: $(BUILD)/libc2fx.a

$(BUILD)/libc2fx.a: $(OBJS)
	mkdir -p $(dir $@)
	rm -f $@.tmp
	$(AR) rcs $@.tmp $(OBJS)
	mv $@.tmp $@

# The stamp changes when the compiler, flags, or version change, so a later
# `make cross-csky CSKY_DSP=1` rebuilds objects left by a plain cross-csky.
force: ;

$(BUILD)/cflags.stamp: force
	mkdir -p $(dir $@)
	printf '%s\n' '$(CC) $(CFLAGS) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) $(MODEL_CPPFLAGS) $(VERSION)' > $@.tmp
	if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; fi

$(BUILD)/tables/%.o: src/tables/%.c src/tables/%.h include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) -c $< -o $@

$(BUILD)/dsp/%.o: src/dsp/%.c src/dsp/c2fx_dsp.h src/dsp/c2fx_fxp.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) -Isrc/dsp -c $< -o $@

$(BUILD)/host-dsp/%.o: src/dsp/%.c src/dsp/c2fx_dsp.h src/dsp/c2fx_fxp.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(HOST_DSP_CPPFLAGS) -Isrc/dsp -c $< -o $@

$(BUILD)/c2fx_version.o: src/c2fx_version.c include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) '-DC2FX_VERSION="$(VERSION)"' -c $< -o $@

$(BUILD)/%.o: src/%.c include/c2fx.h include/c2fx_types.h src/c2fx_internal.h src/dsp/c2fx_fxp.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) -Isrc -Isrc/dsp -c $< -o $@

$(BUILD)/c2fx_analysis.o $(BUILD)/c2fx_pitch.o $(BUILD)/c2fx_voicing.o: src/tables/c2fx_window.h

test: $(BUILD)/test_version $(addprefix $(BUILD)/test-version/,$(VERSION_CASES)) \
		$(BUILD)/test_tables $(BUILD)/test_model_frame $(BUILD)/test_model_vectors \
		$(BUILD)/test_model_envelope $(BUILD)/test_model_synth $(BUILD)/test_model_vs_c2dec \
		$(BUILD)/test_dsp $(BUILD)/test_fx_frame $(BUILD)/test_fx_envelope $(BUILD)/test_fx_dft \
		$(BUILD)/test_fx_decode $(BUILD)/test_fx_background $(BUILD)/test_fx_subframe_a $(BUILD)/test_fx_robust $(ENC_TESTS) \
		$(BUILD)/test_fx_contract $(BUILD)/test_cxx_link $(BUILD)/test-version/default \
		check-sources check-version test-headers \
		$(BUILD)/test_model_quant_enc $(BUILD)/test_model_encoder $(BUILD)/test_model_rules \
		$(BUILD)/test_lsd_helper_self $(BUILD)/test_crc_tool test-external-dsp test-crc
	$(BUILD)/test_version
	@set -eu; for version in $(VERSION_CASES); do \
		actual=$$($(BUILD)/test-version/$$version); \
		test "$$actual" = "c2fx version: $$version"; \
	done
	@set -eu; actual=$$($(BUILD)/test-version/default); \
		test "$$actual" = "c2fx version: $(HEADER_VERSION)" || \
		{ echo "without -DC2FX_VERSION: $$actual, expected the header's $(HEADER_VERSION)"; exit 1; }
	@set -eu; for test in $(ENC_TESTS); do "$$test"; done
	$(BUILD)/test_tables
	$(BUILD)/test_model_frame
	$(BUILD)/test_model_vectors
	$(BUILD)/test_model_envelope
	$(BUILD)/test_model_synth
	$(BUILD)/test_model_vs_c2dec
	$(BUILD)/test_dsp
	$(BUILD)/test_fx_frame
	$(BUILD)/test_fx_envelope
	$(BUILD)/test_fx_dft
	$(BUILD)/test_fx_decode
	$(BUILD)/test_fx_background
	$(BUILD)/test_fx_subframe_a
	$(BUILD)/test_fx_robust
	$(BUILD)/test_fx_contract
	$(BUILD)/test_cxx_link
	$(BUILD)/test_model_quant_enc
	$(BUILD)/test_model_rules
	$(BUILD)/test_model_encoder
	$(BUILD)/test_lsd_helper_self
	$(BUILD)/test_crc_tool

$(BUILD)/model/%.o: model/%.c $(wildcard model/*.h) src/tables/c2_3200_tab.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) -c $< -o $@

$(BUILD)/test_model_frame: tests/test_model_frame.c $(MODEL_OBJS) $(wildcard model/*.h) $(BUILD)/libc2fx.a $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) $< $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

$(BUILD)/test_model_vectors: tests/test_model_vectors.c $(MODEL_OBJS) $(wildcard model/*.h) $(BUILD)/libc2fx.a $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) $< $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

$(BUILD)/test_model_envelope: tests/test_model_envelope.c $(MODEL_OBJS) $(wildcard model/*.h) $(BUILD)/libc2fx.a $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) $< $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

$(BUILD)/test_model_synth: tests/test_model_synth.c $(MODEL_OBJS) $(wildcard model/*.h) $(BUILD)/libc2fx.a $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) $< $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

$(BUILD)/test_lsd_helper.o: tests/test_lsd_helper.c tests/test_lsd_helper.h $(wildcard model/*.h) $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) -Itests -c $< -o $@

$(BUILD)/test_model_vs_c2dec: tests/test_model_vs_c2dec.c tests/test_lsd_helper.h $(BUILD)/test_lsd_helper.o $(MODEL_OBJS) $(wildcard model/*.h) $(BUILD)/libc2fx.a $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) -Itests $< $(BUILD)/test_lsd_helper.o $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

$(BUILD)/test_model_quant_enc: tests/test_model_quant_enc.c $(MODEL_OBJS) $(wildcard model/*.h) $(BUILD)/libc2fx.a $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) $< $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

$(BUILD)/test_model_rules: tests/test_model_rules.c $(MODEL_OBJS) $(wildcard model/*.h) $(BUILD)/libc2fx.a $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) $< $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

$(BUILD)/test_lsd_helper_self: tests/test_lsd_helper_self.c tests/test_lsd_helper.h $(BUILD)/test_lsd_helper.o $(MODEL_OBJS) $(wildcard model/*.h) $(BUILD)/libc2fx.a $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) -Itests $< $(BUILD)/test_lsd_helper.o $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

$(BUILD)/test_model_encoder: tests/test_model_encoder.c tests/test_lsd_helper.h $(BUILD)/test_lsd_helper.o $(MODEL_OBJS) $(wildcard model/*.h) $(BUILD)/libc2fx.a $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) -Itests $< $(BUILD)/test_lsd_helper.o $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

$(BUILD)/test_version: tests/test_version.c $(BUILD)/libc2fx.a include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) $< $(BUILD)/libc2fx.a -o $@

$(BUILD)/test-version/%.o: src/c2fx_version.c include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) '-DC2FX_VERSION="$*"' -c $< -o $@

$(BUILD)/test-version/%: tests/test_version.c $(BUILD)/test-version/%.o include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) $< $(BUILD)/test-version/$*.o -o $@

# c2fx_version.c compiled the way an integrator's build compiles it, with no
# -DC2FX_VERSION: the version is the header's.
HEADER_VERSION := $(shell sed -n 's/^\#define C2FX_VERSION_STRING "\(.*\)"$$/\1/p' include/c2fx.h)

$(BUILD)/test-version/default: tests/test_version.c src/c2fx_version.c include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) $< src/c2fx_version.c -o $@

# The header's version is the one the changelog starts with.
check-version:
	@c=$$(sed -n 's/^## \([0-9][^ ]*\).*/\1/p' CHANGELOG.md | head -n 1); \
	test -n "$(HEADER_VERSION)" && test "$(HEADER_VERSION)" = "$$c" || \
		{ echo "include/c2fx.h says $(HEADER_VERSION), CHANGELOG.md starts at $$c"; exit 1; }

# Every source file is in exactly one list of c2fx.mk.
check-sources: $(BUILD)/cflags.stamp
	@ls src/*.c src/*/*.c | LC_ALL=C sort > $(BUILD)/sources-found.txt
	@printf '%s\n' $(C2FX_SRCS_DECODER) $(C2FX_SRCS_ENCODER) $(C2FX_SRCS_DSP) | LC_ALL=C sort > $(BUILD)/sources-listed.txt
	diff -u $(BUILD)/sources-found.txt $(BUILD)/sources-listed.txt

# The public header compiles alone: as C99, as C++, and decoder-only.
test-headers: $(BUILD)/cflags.stamp
	printf '%s\n' '#include "c2fx.h"' 'int c2fx_header_alone;' | $(CC) $(CFLAGS) -Iinclude -x c -c - -o $(BUILD)/header_c.o
	printf '%s\n' '#include "c2fx.h"' 'int c2fx_header_alone;' | $(CC) $(CFLAGS) -Iinclude -DC2FX_NO_ENCODER -x c -c - -o $(BUILD)/header_c_dec.o
	printf '%s\n' '#include "c2fx.h"' 'int c2fx_header_alone;' | $(CXX) $(CXXFLAGS) -Iinclude -x c++ -c - -o $(BUILD)/header_cxx.o

$(BUILD)/test_fx_contract: tests/test_fx_contract.c $(BUILD)/libc2fx.a include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) $< $(BUILD)/libc2fx.a -lm -o $@

# A caller compiled with -DC2FX_NO_ENCODER against the library built without it.
$(BUILD)/test_fx_decoder_only_caller: tests/test_fx_decoder_only_caller.c $(BUILD)/libc2fx.a include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) -DC2FX_NO_ENCODER $< $(BUILD)/libc2fx.a -o $@

$(BUILD)/test_cxx_link: tests/test_cxx_link.cpp $(BUILD)/libc2fx.a include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(EXTRA_CFLAGS) -Iinclude $< $(BUILD)/libc2fx.a -o $@

$(BUILD)/test_tables: tests/test_tables.c $(BUILD)/libc2fx.a src/tables/c2_3200_tab.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) $< $(BUILD)/libc2fx.a -o $@

$(BUILD)/test_dsp: tests/test_dsp.c $(BUILD)/libc2fx.a src/dsp/c2fx_dsp.h src/dsp/c2fx_fxp.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) -Isrc/dsp $< $(BUILD)/libc2fx.a -lm -o $@

$(BUILD)/test_fx_frame: tests/test_fx_frame.c $(BUILD)/libc2fx.a $(MODEL_OBJS) src/c2fx_internal.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) -Isrc $< $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

$(BUILD)/test_fx_analysis $(BUILD)/test_fx_pitch $(BUILD)/test_fx_voicing $(BUILD)/test_fx_encode: $(BUILD)/%: tests/%.c $(BUILD)/libc2fx.a $(MODEL_OBJS) $(wildcard model/*.h) src/c2fx_internal.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) -Isrc $< $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

$(BUILD)/test_fx_encode_centers: tests/test_fx_encode_centers.c src/c2fx_encode.c $(BUILD)/libc2fx.a $(BUILD)/cflags.stamp
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) -Isrc $< $(BUILD)/libc2fx.a -o $@

$(BUILD)/test_fx_envelope: tests/test_fx_envelope.c $(BUILD)/libc2fx.a $(MODEL_OBJS) src/c2fx_internal.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) -Isrc -Isrc/dsp $< $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

# Includes src/c2fx_envelope.c, for its static DFT.
$(BUILD)/test_fx_dft: tests/test_fx_dft.c src/c2fx_envelope.c src/c2fx_internal.h src/dsp/c2fx_fxp.h $(BUILD)/libc2fx.a include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) -Isrc -Isrc/dsp $< $(BUILD)/libc2fx.a -lm -o $@

$(BUILD)/test_fx_decode: tests/test_fx_decode.c $(BUILD)/libc2fx.a $(MODEL_OBJS) $(HOST_DSP_OBJS) include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) -Isrc $< $(MODEL_OBJS) $(BUILD)/libc2fx.a $(HOST_DSP_OBJS) -lm -o $@

test-decoder-only:
	$(MAKE) archive test-crc C2FX_NO_ENCODER=1 BUILD=build/host-decoder
	$(NM) --defined-only build/host-decoder/libc2fx.a > build/host-decoder/defined-symbols.txt
	@awk '$$NF ~ /^c2fx_(enc|encode|pitch|voicing|analysis|lpc_analyze)/ { print "decoder archive defines " $$NF; bad = 1 } END { exit bad }' build/host-decoder/defined-symbols.txt
	@printf '%s\n' 'decoder-only: CRC matches and encoder symbols absent'

test-external-dsp: $(BUILD)/test_fx_decode
	$(MAKE) check-external-dsp EXTERNAL_DSP=1 BUILD=$(BUILD)-external-dsp REFERENCE_BUILD=$(BUILD)

# The "external" kernels here are the library's own three files, compiled apart from the archive: this proves the
# link seam and the build plumbing, not a second implementation. That a kernel with different rounding is caught is
# shown by the last step: the same build with tests/dsp_wrong_cos.c, whose cosine is one count off on one of its
# 1024 table intervals, must give CRCs that differ from the committed ones.
check-external-dsp: $(BUILD)/libc2fx.a
	$(NM) --defined-only $< > $(BUILD)/defined-symbols.txt
	@awk '$$NF ~ /^c2fx_(rfft512|irfft512|cos|log2_q11|exp2_q11)$$/ { \
		print "external DSP archive defines " $$NF; bad = 1 } END { exit bad }' $(BUILD)/defined-symbols.txt
	$(MAKE) $(BUILD)/test_fx_decode $(BUILD)/expected_crc.txt
	$(REFERENCE_BUILD)/test_fx_decode --pcm > $(BUILD)/reference.pcm
	$(BUILD)/test_fx_decode --pcm > $(BUILD)/external.pcm
	cmp $(BUILD)/reference.pcm $(BUILD)/external.pcm
	diff -u vectors/expected_crc.txt $(BUILD)/expected_crc.txt
	$(MAKE) $(BUILD)/c2fx_crc_wrong_cos
	$(BUILD)/c2fx_crc_wrong_cos vectors/*.c2 > $(BUILD)/wrong_cos_crc.txt
	@if grep -v '^#' vectors/expected_crc.txt | cmp -s - $(BUILD)/wrong_cos_crc.txt; then \
		echo 'a cosine kernel one count off gives the committed CRCs: the port check cannot catch it'; exit 1; fi
	@printf '%s\n' 'external DSP: D3 PCM and vector CRCs match; a kernel one count off changes the CRCs'

# The external-DSP archive with the built-in kernels, except that c2fx_cos is replaced by a wrong one.
$(BUILD)/wrong-dsp/%.o: src/dsp/%.c src/dsp/c2fx_dsp.h src/dsp/c2fx_fxp.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(HOST_DSP_CPPFLAGS) -Isrc/dsp -Dc2fx_cos=c2fx_cos_right -c $< -o $@

$(BUILD)/c2fx_crc_wrong_cos: host/c2fx_crc.c tests/dsp_wrong_cos.c host/c2_header.h $(BUILD)/libc2fx.a \
		$(BUILTIN_DSP_SRCS:src/dsp/%.c=$(BUILD)/wrong-dsp/%.o) include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) host/c2fx_crc.c tests/dsp_wrong_cos.c $(BUILD)/libc2fx.a \
		$(BUILTIN_DSP_SRCS:src/dsp/%.c=$(BUILD)/wrong-dsp/%.o) -o $@

$(BUILD)/test_fx_background $(BUILD)/test_fx_subframe_a $(BUILD)/test_fx_robust: $(BUILD)/%: tests/%.c $(BUILD)/libc2fx.a $(MODEL_OBJS) include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) -Isrc $< $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

# 500,000 random calls through each of two decoders (one on a garbage-filled scratch): a million decodes.
sanitize:
	$(MAKE) test BUILD=build/sanitize EXTRA_CFLAGS='-fsanitize=address,undefined -fno-sanitize-recover=all -DC2FX_ROBUST_FRAMES=500000'

cross-arm:
	$(MAKE) archive BUILD=build/arm$(DECODER_SUFFIX) CC='$(ARM_PREFIX)gcc' AR='$(ARM_PREFIX)ar' EXTRA_CFLAGS='$(ARM_CFLAGS)'

ifeq ($(CSKY_DSP),1)
CSKY_BUILD := build/csky-dsp
else
CSKY_BUILD := build/csky
endif

cross-csky:
	$(MAKE) archive BUILD=$(CSKY_BUILD)$(DECODER_SUFFIX) CC='$(CSKY_PREFIX)gcc' AR='$(CSKY_PREFIX)ar' EXTRA_CFLAGS='$(CSKY_CFLAGS)'

build/c2m_dec: model/c2m_dec.c $(MODEL_OBJS) $(BUILD)/libc2fx.a $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) $< $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

build/c2m_enc: model/c2m_enc.c $(MODEL_OBJS) $(BUILD)/libc2fx.a $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(MODEL_CFLAGS) $(EXTRA_CFLAGS) $(MODEL_CPPFLAGS) $< $(MODEL_OBJS) $(BUILD)/libc2fx.a -lm -o $@

PCM_INPUTS := $(wildcard tests/data/*/*.pcm)

enc: build/c2m_enc
	mkdir -p build/enc
	@set -eu; \
	for f in $(PCM_INPUTS); do \
		base=$$(basename "$$f" .pcm); \
		build/c2m_enc "$$f" "build/enc/$$base.c2"; \
	done

build/c2fx_enc: host/c2fx_enc.c $(BUILD)/libc2fx.a include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) $< $(BUILD)/libc2fx.a -o $@

encfx: build/c2fx_enc
	mkdir -p build/encfx
	@set -eu; \
	for f in $(PCM_INPUTS); do \
		base=$$(basename "$$f" .pcm); \
		build/c2fx_enc "$$f" "build/encfx/$$base.c2"; \
	done

build/c2fx_dec: host/c2fx_dec.c host/c2_header.h $(BUILD)/libc2fx.a include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) $< $(BUILD)/libc2fx.a -o $@

$(CRC_TOOL): host/c2fx_crc.c host/c2_header.h $(BUILD)/libc2fx.a $(HOST_DSP_OBJS) include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) $< $(BUILD)/libc2fx.a $(HOST_DSP_OBJS) -o $@

$(BUILD)/expected_crc.txt: $(CRC_TOOL) $(wildcard vectors/*.c2) Makefile force
	@set -eu; export LC_ALL=C; \
	{ printf '%s\n' '# SPDX-License-Identifier: MIT' '# Copyright (c) 2026 The c2fx Authors' \
		'# Decoder CRC-32 of little-endian PCM. Regenerate with make crc.'; \
		$(CRC_TOOL) vectors/*.c2; } > $@.tmp
	mv $@.tmp $@

# The encoder's port check: a CRC-32 of the frames c2fx_encode gives for each test PCM file.
$(BUILD)/expected_enc_crc.txt: $(CRC_TOOL) $(PCM_INPUTS) Makefile force
	@set -eu; export LC_ALL=C; \
	{ printf '%s\n' '# SPDX-License-Identifier: MIT' '# Copyright (c) 2026 The c2fx Authors' \
		'# Encoder CRC-32 of the frames for each PCM file under tests/data: the first frame c2fx_encode returns is' \
		'# left out and one block of zeros follows the last, so N blocks give N frames. Regenerate with make crc.'; \
		$(CRC_TOOL) --encode tests/data/signals/*.pcm tests/data/voice/*.pcm; } > $@.tmp
	mv $@.tmp $@

ifeq ($(C2FX_NO_ENCODER),1)
crc: $(BUILD)/expected_crc.txt
	cp $< vectors/expected_crc.txt
else
crc: $(BUILD)/expected_crc.txt $(BUILD)/expected_enc_crc.txt
	cp $(BUILD)/expected_crc.txt vectors/expected_crc.txt
	cp $(BUILD)/expected_enc_crc.txt vectors/expected_enc_crc.txt
endif

# host/c2fx_crc.c compiled into the test, with its reads served from memory.
$(BUILD)/test_crc_tool: tests/test_crc_tool.c host/c2fx_crc.c host/c2_header.h $(BUILD)/libc2fx.a $(HOST_DSP_OBJS) include/c2fx.h include/c2fx_types.h $(BUILD)/cflags.stamp
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(EXTRA_CFLAGS) $(CPPFLAGS) $< $(BUILD)/libc2fx.a $(HOST_DSP_OBJS) -o $@

ifeq ($(C2FX_NO_ENCODER),1)
test-crc: $(BUILD)/expected_crc.txt
	$(CRC_TOOL) --self-test
	diff -u vectors/expected_crc.txt $<
else
test-crc: $(BUILD)/expected_crc.txt $(BUILD)/expected_enc_crc.txt
	$(CRC_TOOL) --self-test
	diff -u vectors/expected_crc.txt $(BUILD)/expected_crc.txt
	diff -u vectors/expected_enc_crc.txt $(BUILD)/expected_enc_crc.txt
endif

wavfx: build/c2fx_dec
	mkdir -p build/wavfx
	@set -eu; \
	for f in vectors/*.c2; do \
		base=$$(basename "$$f" .c2); \
		build/c2fx_dec "$$f" "build/wavfx/$$base.pcm"; \
		python3 tools/pcm_to_wav.py "build/wavfx/$$base.pcm" "build/wavfx/$$base.wav"; \
		rm -f "build/wavfx/$$base.pcm"; \
	done

wavenc: encfx build/c2fx_dec
	mkdir -p build/wavenc
	@set -eu; \
	for f in $(PCM_INPUTS); do \
		base=$$(basename "$$f" .pcm); \
		build/c2fx_dec "build/encfx/$$base.c2" "build/wavenc/$$base.pcm"; \
		python3 tools/pcm_to_wav.py "build/wavenc/$$base.pcm" "build/wavenc/$$base.wav"; \
		rm -f "build/wavenc/$$base.pcm"; \
	done

wav: build/c2m_dec
	mkdir -p build/wav
	@set -eu; \
	for f in vectors/*.c2; do \
		base=$$(basename "$$f" .c2); \
		build/c2m_dec "$$f" "build/wav/$$base.pcm"; \
		python3 tools/pcm_to_wav.py "build/wav/$$base.pcm" "build/wav/$$base.wav"; \
		rm -f "build/wav/$$base.pcm"; \
	done

# Both WAV sets: format, length, and the model's level against the fixed decoder's.
test-wav: wav wavfx
	python3 tools/check_wav.py vectors build/wav build/wavfx

clean:
	rm -rf build
