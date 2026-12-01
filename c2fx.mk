# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The c2fx Authors

# The source files of c2fx, by configuration, for a build that compiles them
# itself. Paths are relative to the directory this file is in. In your
# makefile:
#
#   include third_party/c2fx/c2fx.mk
#   C2FX_SRCS := $(C2FX_SRCS_DECODER) $(C2FX_SRCS_ENCODER) $(C2FX_SRCS_DSP)
#   SRCS += $(addprefix third_party/c2fx/,$(C2FX_SRCS))
#   CPPFLAGS += -Ithird_party/c2fx/include                    # for your code
#   ... and for c2fx's own files: $(addprefix -Ithird_party/c2fx/,$(C2FX_INCLUDE_DIRS))
#
# The variable names are stable across 1.x (include/c2fx.h, the promise). The
# lists may change in a minor release, so take them from here and do not copy
# them. This repository's Makefile builds from these lists.

# Always.
C2FX_SRCS_DECODER := \
	src/c2fx_version.c \
	src/tables/c2_3200_tab.c \
	src/dsp/c2fx_exp2_tab.c \
	src/c2fx_frame.c \
	src/c2fx_quant.c \
	src/c2fx_lpc.c \
	src/c2fx_envelope.c \
	src/c2fx_phase.c \
	src/c2fx_synth.c \
	src/c2fx_lost.c \
	src/c2fx_decode.c

# Unless every file is compiled with -DC2FX_NO_ENCODER.
C2FX_SRCS_ENCODER := \
	src/tables/c2fx_window.c \
	src/c2fx_analysis.c \
	src/c2fx_pitch.c \
	src/c2fx_voicing.c \
	src/c2fx_encode.c

# The library's own DSP kernels. Leave them out when c2fx's files are
# compiled with -DC2FX_EXTERNAL_DSP and you link your own c2fx_cos,
# c2fx_exp2_q11, c2fx_log2_q11, c2fx_rfft512 and c2fx_irfft512
# (src/dsp/c2fx_dsp.h). src/dsp/c2fx_exp2_tab.c is not one of them: the
# envelope reads that table itself, so it is in the decoder list.
C2FX_SRCS_DSP := \
	src/dsp/c2fx_fft.c \
	src/dsp/c2fx_math.c \
	src/dsp/c2fx_tables.c

# Include directories c2fx's own files need. Callers need include/ only.
C2FX_INCLUDE_DIRS := include src src/tables src/dsp
