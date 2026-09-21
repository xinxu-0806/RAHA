SHELL := /usr/bin/env bash

PLATFORM ?= xilinx_u280_gen3x16_xdma_1_202211_1
JOBS ?= 4
CLOCK_PERIOD ?= 6.25
DEVICE ?= auto
MATRIX ?= data/sample.mtx
RESULT ?= build/results.csv
REPS ?= 3
HOST_EXE ?= $(CURDIR)/build/host/hybrid_spgemm
XO ?= $(CURDIR)/build/fpga/hybrid_spgemm.xo
XCLBIN ?= $(CURDIR)/build/fpga/hybrid_spgemm.xclbin

export PLATFORM JOBS CLOCK_PERIOD DEVICE MATRIX RESULT REPS HOST_EXE XO XCLBIN

.PHONY: help host csim xo xclbin dry-run run clean

help:
	@echo "Hybrid SpGEMM build targets"
	@echo "  make host      Build the XRT host application"
	@echo "  make csim      Run the TAPA C++ simulation"
	@echo "  make xo        Synthesize the FPGA kernel"
	@echo "  make xclbin    Link the U280 bitstream"
	@echo "  make dry-run   Analyze and pack MATRIX without an FPGA"
	@echo "  make run       Run MATRIX on the U280"
	@echo ""
	@echo "Common overrides: PLATFORM, TAPA_ROOT, XILINX_XRT, JOBS,"
	@echo "                  MATRIX, DEVICE, RESULT, and REPS"

host:
	@./scripts/build_host.sh

csim:
	@./scripts/run_csim.sh

xo:
	@./scripts/run_hls_synth.sh

xclbin:
	@./scripts/generate_bitstream.sh

dry-run: host
	@mkdir -p "$(dir $(RESULT))"
	@"$(HOST_EXE)" "$(XCLBIN)" \
		dry-run "$(MATRIX)" "$(RESULT)" "$(REPS)"

run: host
	@./scripts/run_fpga.sh "$(MATRIX)"

clean:
	@rm -rf build
