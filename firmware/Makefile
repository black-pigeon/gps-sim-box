SHELL := /bin/bash
.SHELLFLAGS := -eu -o pipefail -c
.DEFAULT_GOAL := help
.DELETE_ON_ERROR:

ROOT := $(abspath ..)
OUT := $(CURDIR)/build/e200-gnss
PL_OUT := $(ROOT)/build/e200-gnss
PL_V3_OUT := $(ROOT)/build/e200-gnss-v3
PL_V4_OUT := $(ROOT)/build/e200-gnss-v4
PL_V4_PACED_OUT := $(ROOT)/build/e200-gnss-v4-paced
PL_V4_IQ_OUT := $(ROOT)/build/e200-gnss-v4-iq
PL_V4_RTL := $(addprefix $(ROOT)/fpga/e200_gnss/rtl/,gnss_stream_v4.v gnss_lane_v4.v gnss_sum_v4.v gnss_iq_v3.v)
BOARD := $(CURDIR)/board/e200
VIVADO_SETTINGS ?= /opt/Xilinx/Vivado/2022.2/settings64.sh
VITIS_SETTINGS ?= /opt/Xilinx/Vitis/2022.2/settings64.sh
ARM_TOOLCHAIN ?= /opt/Xilinx/Vitis/2022.2/gnu/aarch32/lin/gcc-arm-linux-gnueabi
CROSS := $(ARM_TOOLCHAIN)/bin/arm-linux-gnueabihf-
JOBS ?= 6
SOURCE_CACHE ?=
BUILDROOT_DL ?= $(OUT)/dl
E200_PROFILE ?= generic
E200_SSH_AUTHORIZED_KEY ?=
E200_SSH_HOST_KEY ?=
export E200_PROFILE E200_SSH_AUTHORIZED_KEY E200_SSH_HOST_KEY

ifeq ($(E200_PROFILE),lab)
BR_SUFFIX := -lab
BR_EXTRA := $(BOARD)/buildroot/lab.config
DROPBEAR_POLICY := $(BOARD)/buildroot/dropbear-localoptions.h
IMAGE_DIR := $(ROOT)/images/e200-gnss-lab
else ifeq ($(E200_PROFILE),generic)
IMAGE_DIR := $(ROOT)/images
else
$(error E200_PROFILE must be generic or lab)
endif

XSA := $(PL_OUT)/e200_gnss.xsa
UBOOT_O := $(OUT)/u-boot
LINUX_O := $(OUT)/linux
BR_O := $(OUT)/buildroot$(BR_SUFFIX)
BR_SYSROOT := $(BR_O)/host/arm-buildroot-linux-gnueabihf/sysroot
PS_OUT := $(ROOT)/build/arm-ps-static/app/ps/gnss-ps
V4_BASE ?= $(ROOT)/images/e200-gnss
V4_XSA ?= $(ROOT)/build/e200-gnss-v4-final/e200_gnss.xsa
V4_PS ?= $(PS_OUT)
V4_BUILD_CHECKSUMS ?= $(ROOT)/artifacts/e200-ps-pl/v4/build-sha256.txt
V4_BUNDLE ?= $(ROOT)/images/e200-gnss-v4
V4_LAB_BASE ?= $(ROOT)/images/e200-gnss-lab/e200-gnss
V4_LAB_BUNDLE ?= $(ROOT)/images/e200-gnss-v4-lab
PL_SRC := $(shell find $(ROOT)/fpga/e200_gnss -type f 2>/dev/null)
KMAKE = $(MAKE) -C linux O="$(LINUX_O)" ARCH=arm CROSS_COMPILE="$(CROSS)"
UMAKE = $(MAKE) -C u-boot O="$(UBOOT_O)" ARCH=arm CROSS_COMPILE="$(CROSS)" EXT_DTB="$(OUT)/u-boot.dtb"
BMAKE = env -u LD_LIBRARY_PATH $(MAKE) -C buildroot O="$(BR_O)" BR2_DL_DIR="$(BUILDROOT_DL)" BR2_JLEVEL="$(JOBS)"

.PHONY: ad9361-tx-sim ad9361-dac-bridge-sim ad9361-dac-bridge-synth fpga-v4-iq help sources fpga fpga-sim fpga-v3 fpga-v3-sim fpga-v3-cosim fpga-v4 fpga-v4-cosim linux u-boot rootfs hardware sd sd-image verify-sd sd-v4 sd-v4-image
help:
	@printf '%s\n' 'sources    prepare and validate the five pinned source trees' \
	    'fpga       simulate pin ties and build the private E200 XSA' \
	    'fpga-v3    build the private E200 v3 digital candidate separately' \
	    'fpga-v3-cosim run PS software against the v3 RTL (Verilator)' \
	    'fpga-v4    build the private E200 multi-channel digital candidate' \
	    'fpga-v4-iq build a separate private v4 bitstream with time-aligned ILA probes' \
	    'fpga-v4-dma build the private diagnostic DMA bitstream' \
	    'fpga-tx-bench build an isolated fixed-vector TX bench bitstream + probes' \
	    'fpga-tx-loop build a fixed-IQ bench with full TX/RX readback over Ethernet' \
	    'tx-bench-spi build the optional spidev module and bench device-tree overlay' \
	    'iq-dma-diagnostics build the capture driver, overlay, ARM tools and host reference' \
	    'ad9361-tx-sim check the private AD9361 DAC data input contract (XSim)' \
	    'ad9361-dac-bridge-sim check paired IQ across clocks and through the private ADI TX core' \
	    'ad9361-dac-bridge-synth synthesize the private DAC input bridge for Zynq-7020' \
	    'fpga-v4-cosim check 1, 2, 4 and 8 GPS channels and saturation (Verilator)' \
	    'fpga-v4-paced-cosim check external sample pacing, pauses and phase continuity' \
	    'fpga-nav-dac-sim check GPS1 to DAC pacing/EOS (requires NAV_GPS1_TRACE)' \
	    'fpga-nav-session-sim check navigation session, watchdog, abort and restart' \
	    'fpga-nav-tx build the isolated navigation TX candidate (requires NAV_GPS1_TRACE)' \
	    'nav-tx-overlay build its optional TX control UIO overlay' \
	    'sd         build and validate the E200 GNSS SD boot bundle' \
	    'sd-v4-lab-image make the board-specific digital v4 SD image with current static IP' \
	    'sd-v4      package the verified v4 digital build with the generic v2 base' \
	    'sd-v4-dma-image package a separate E200 DMA diagnostic SD image' \
	    'sd-image   also create a verified raw MBR/FAT32 image' \
	    'verify-sd  verify the generated bundle and checksums' \
	    'E200_PROFILE=lab enables SSH with explicit client and host keys'

sources: | $(OUT)
	flock "$(OUT)/sources.lock" python3 scripts/prepare_sources.py $(if $(SOURCE_CACHE),--cache "$(SOURCE_CACHE)")

$(OUT) $(PL_OUT) $(PL_V3_OUT) $(PL_V4_OUT) $(LINUX_O) $(UBOOT_O):
	mkdir -p "$@"

$(BR_O):
	install -d -m 700 "$@"

$(XSA): $(PL_SRC) | $(PL_OUT)
	test -f "$(ROOT)/fpga/e200_gnss/build.tcl" || { echo 'Missing private E200 GNSS project' >&2; exit 1; }
	$(MAKE) fpga-sim
	source "$(VIVADO_SETTINGS)"; cd "$(PL_OUT)"; \
	    vivado -mode batch -source "$(ROOT)/fpga/e200_gnss/build.tcl" -tclargs "$(PL_OUT)" "$(JOBS)" > batch.log 2>&1 \
	    || { tail -80 batch.log >&2; exit 1; }

fpga-sim: | $(PL_OUT)
	iverilog -g2012 -s test_idle -o "$(PL_OUT)/test_idle" \
	    "$(ROOT)/fpga/e200_gnss/rtl/e200_gnss.v" "$(ROOT)/fpga/e200_gnss/rtl/gnss_mailbox.v" \
	    "$(ROOT)/fpga/e200_gnss/sim/system_stub.v" "$(ROOT)/fpga/e200_gnss/sim/test_idle.v"
	vvp "$(PL_OUT)/test_idle"
	python3 -c 'from pathlib import Path; print("\n".join(Path("$(ROOT)/tests/reference/gps1_init.hex").read_text().split()))' > "$(PL_OUT)/gps1_init.mem"
	iverilog -g2012 -s test_mailbox -o "$(PL_OUT)/test_mailbox" \
	    "$(ROOT)/fpga/e200_gnss/rtl/gnss_mailbox.v" "$(ROOT)/fpga/e200_gnss/sim/test_mailbox.v"
	vvp "$(PL_OUT)/test_mailbox" +fixture="$(PL_OUT)/gps1_init.mem"

fpga: $(XSA)

fpga-v3-sim: | $(PL_V3_OUT)
	python3 "$(ROOT)/fpga/e200_gnss/sim/v3_vectors.py" "$(PL_V3_OUT)"
	iverilog -g2012 -Wall -Wno-timescale -s test_stream_v3 -o "$(PL_V3_OUT)/test_stream_v3" \
	    "$(ROOT)/fpga/e200_gnss/rtl/gnss_stream_v3.v" "$(ROOT)/fpga/e200_gnss/rtl/gnss_iq_v3.v" \
	    "$(ROOT)/fpga/e200_gnss/sim/test_stream_v3.sv"
	cd "$(PL_V3_OUT)"; vvp test_stream_v3 +vectors=gps_iq_v3.txt

fpga-v3-cosim: fpga-v3-sim
	cmake -S "$(ROOT)" -B "$(PL_V3_OUT)/host" -DCMAKE_BUILD_TYPE=Release -DGNSS_TESTS=OFF -DGNSS_RADIO=OFF
	cmake --build "$(PL_V3_OUT)/host" --target gnss-e200-v3-protocol -j$(JOBS)
	verilator --cc --exe --top-module gnss_stream_v3 --Mdir "$(PL_V3_OUT)/cosim" \
	    -CFLAGS '-I$(ROOT)/app/ps -I$(ROOT)/app/gnss/include -UNDEBUG' \
	    -LDFLAGS '$(PL_V3_OUT)/host/app/ps/libgnss-e200-v3-protocol.a $(PL_V3_OUT)/host/app/gnss/libgnss-navigation.a -lm' \
	    "$(ROOT)/fpga/e200_gnss/rtl/gnss_stream_v3.v" "$(ROOT)/fpga/e200_gnss/rtl/gnss_iq_v3.v" \
	    "$(ROOT)/fpga/e200_gnss/sim/v3_cosim.cpp"
	$(MAKE) -C "$(PL_V3_OUT)/cosim" -f Vgnss_stream_v3.mk -j$(JOBS)
	cd "$(PL_V3_OUT)"; cosim/Vgnss_stream_v3 "$(ROOT)/reference/gps-sdr-sim/brdc0010.22n"

$(PL_V3_OUT)/e200_gnss.xsa: $(PL_SRC) Makefile | $(PL_V3_OUT)
	$(MAKE) fpga-v3-sim
	source "$(VIVADO_SETTINGS)"; cd "$(PL_V3_OUT)"; \
	    vivado -mode batch -source "$(ROOT)/fpga/e200_gnss/build.tcl" -tclargs "$(PL_V3_OUT)" "$(JOBS)" v3 > batch.log 2>&1 \
	    || { tail -80 batch.log >&2; exit 1; }

fpga-v3: $(PL_V3_OUT)/e200_gnss.xsa

fpga-v4-cosim: | $(PL_V4_OUT)
	python3 "$(ROOT)/fpga/e200_gnss/sim/v3_vectors.py" "$(PL_V4_OUT)"
	cmake -S "$(ROOT)" -B "$(PL_V4_OUT)/host" -DCMAKE_BUILD_TYPE=Release -DGNSS_TESTS=OFF -DGNSS_RADIO=OFF
	cmake --build "$(PL_V4_OUT)/host" --target gnss-e200-v3-protocol -j$(JOBS)
	verilator --cc --exe --top-module gnss_stream_v4 --Mdir "$(PL_V4_OUT)/cosim" \
	    -CFLAGS '-std=c++17 -I$(ROOT)/app/ps -I$(ROOT)/app/gnss/include -UNDEBUG' \
	    -LDFLAGS '$(PL_V4_OUT)/host/app/ps/libgnss-e200-v3-protocol.a $(PL_V4_OUT)/host/app/gnss/libgnss-navigation.a -lm' \
	    $(PL_V4_RTL) "$(ROOT)/fpga/e200_gnss/sim/v4_cosim.cpp"
	$(MAKE) -C "$(PL_V4_OUT)/cosim" -f Vgnss_stream_v4.mk -j$(JOBS)
	cd "$(PL_V4_OUT)"; cosim/Vgnss_stream_v4 --mailbox
	cd "$(PL_V4_OUT)"; for count in 2 1 4 8; do \
	    cosim/Vgnss_stream_v4 "$(ROOT)/reference/gps-sdr-sim/brdc0010.22n" $$count 95; done
	cd "$(PL_V4_OUT)"; cosim/Vgnss_stream_v4 "$(ROOT)/reference/gps-sdr-sim/brdc0010.22n" 2 35 - clip
	cd "$(PL_V4_OUT)"; cosim/Vgnss_stream_v4 "$(ROOT)/reference/gps-sdr-sim/brdc0010.22n" 8 805 - runtime

.PHONY: fpga-v4-paced-cosim
fpga-v4-paced-cosim:
	mkdir -p "$(PL_V4_PACED_OUT)"
	python3 "$(ROOT)/fpga/e200_gnss/sim/v3_vectors.py" "$(PL_V4_PACED_OUT)"
	cmake -S "$(ROOT)" -B "$(PL_V4_PACED_OUT)/host" -DCMAKE_BUILD_TYPE=Release -DGNSS_TESTS=OFF -DGNSS_RADIO=OFF
	cmake --build "$(PL_V4_PACED_OUT)/host" --target gnss-e200-v3-protocol -j$(JOBS)
	verilator --cc --exe --top-module gnss_stream_v4 -GEXTERNAL_PACING=1 --Mdir "$(PL_V4_PACED_OUT)/cosim" \
	    -CFLAGS '-std=c++17 -DV4_EXTERNAL_PACING -I$(ROOT)/app/ps -I$(ROOT)/app/gnss/include -UNDEBUG' \
	    -LDFLAGS '$(PL_V4_PACED_OUT)/host/app/ps/libgnss-e200-v3-protocol.a $(PL_V4_PACED_OUT)/host/app/gnss/libgnss-navigation.a -lm' \
	    $(PL_V4_RTL) "$(ROOT)/fpga/e200_gnss/sim/v4_cosim.cpp"
	$(MAKE) -C "$(PL_V4_PACED_OUT)/cosim" -f Vgnss_stream_v4.mk -j$(JOBS)
	cd "$(PL_V4_PACED_OUT)"; cosim/Vgnss_stream_v4 --mailbox
	cd "$(PL_V4_PACED_OUT)"; for count in 1 2 4 8; do \
	    cosim/Vgnss_stream_v4 "$(ROOT)/reference/gps-sdr-sim/brdc0010.22n" $$count 95; done
	cd "$(PL_V4_PACED_OUT)"; cosim/Vgnss_stream_v4 "$(ROOT)/reference/gps-sdr-sim/brdc0010.22n" 2 35 - clip

$(PL_V4_OUT)/e200_gnss.xsa: $(PL_SRC) Makefile | $(PL_V4_OUT)
	$(MAKE) fpga-v4-cosim
	source "$(VIVADO_SETTINGS)"; cd "$(PL_V4_OUT)"; \
	    vivado -mode batch -source "$(ROOT)/fpga/e200_gnss/build.tcl" -tclargs "$(PL_V4_OUT)" "$(JOBS)" v4 > batch.log 2>&1 \
	    || { tail -80 batch.log >&2; exit 1; }

fpga-v4: $(PL_V4_OUT)/e200_gnss.xsa

fpga-v4-iq:
	mkdir -p "$(PL_V4_IQ_OUT)"
	python3 "$(ROOT)/fpga/e200_gnss/sim/v3_vectors.py" "$(PL_V4_IQ_OUT)"
	source "$(VIVADO_SETTINGS)"; cd "$(PL_V4_IQ_OUT)"; \
	    vivado -mode batch -source "$(ROOT)/fpga/e200_gnss/build.tcl" -tclargs "$(PL_V4_IQ_OUT)" "$(JOBS)" v4-iq > batch.log 2>&1 \
	    || { tail -80 batch.log >&2; exit 1; }

ad9361-tx-sim:
	mkdir -p "$(ROOT)/build/e200-ad9361-tx-sim"
	source "$(VIVADO_SETTINGS)"; cd "$(ROOT)/build/e200-ad9361-tx-sim"; \
	    ip="$(ROOT)/fpga/e200_gnss/ip"; \
	    xvlog "$$ip/axi_ad9361/axi_ad9361_tx.v" "$$ip/axi_ad9361/axi_ad9361_tx_channel.v" \
	        "$$ip/common/"*.v "$$ip/xilinx/common/ad_mul.v" "$$XILINX_VIVADO/data/verilog/src/glbl.v" > compile.log 2>&1; \
	    xvlog -sv "$(ROOT)/fpga/e200_gnss/sim/test_ad9361_tx_input.sv" >> compile.log 2>&1; \
	    xelab -L unisims_ver -L unimacro_ver -L secureip test_ad9361_tx_input glbl -s ad9361_tx_tb >> compile.log 2>&1; \
	    xsim ad9361_tx_tb -runall > simulation.log 2>&1; \
	    grep -Fx 'PASS: E200 AD9361 TX SC16/MSB12, I/Q order, DAC strobes, ZERO select and underrun status boundary' simulation.log

ad9361-dac-bridge-sim:
	mkdir -p "$(ROOT)/build/e200-ad9361-dac-bridge"
	source "$(VIVADO_SETTINGS)"; cd "$(ROOT)/build/e200-ad9361-dac-bridge"; \
	    ip="$(ROOT)/fpga/e200_gnss/ip"; \
	    xvlog "$$ip/axi_ad9361/axi_ad9361_tx.v" "$$ip/axi_ad9361/axi_ad9361_tx_channel.v" \
	        "$$ip/common/"*.v "$$ip/xilinx/common/ad_mul.v" "$$XILINX_VIVADO/data/verilog/src/glbl.v" > compile.log 2>&1; \
	    xvlog "$(ROOT)/fpga/e200_gnss/rtl/gnss_dac_bridge.v" >> compile.log 2>&1; \
	    xvlog -sv "$(ROOT)/fpga/e200_gnss/sim/test_ad9361_dac_bridge.sv" >> compile.log 2>&1; \
	    xelab -L xpm -L unisims_ver -L unimacro_ver -L secureip test_ad9361_dac_bridge glbl -s ad9361_dac_bridge_tb >> compile.log 2>&1 \
	        || { tail -30 compile.log >&2; exit 1; }; \
	    xsim ad9361_dac_bridge_tb -runall > simulation.log 2>&1; \
	    if grep -Eq '^(Error|Fatal|Failure):' simulation.log; then tail -45 simulation.log >&2; exit 1; fi; \
	    grep -Fx 'PASS: E200 DAC bridge CDC, IQ order, ADI MSB12, prefill, backpressure, stop, underrun, mismatch and reset' simulation.log \
	        || { tail -45 simulation.log >&2; exit 1; }

NAV_GPS1_TRACE ?=
PL_NAV_DAC_OUT := $(ROOT)/build/e200-nav-dac-paced
.PHONY: fpga-nav-dac-sim
fpga-nav-dac-sim:
	test -n "$(NAV_GPS1_TRACE)" && test -s "$(NAV_GPS1_TRACE)"
	mkdir -p "$(PL_NAV_DAC_OUT)"
	cmake -S "$(ROOT)" -B "$(PL_NAV_DAC_OUT)/host" -DCMAKE_BUILD_TYPE=Release -DGNSS_TESTS=OFF -DGNSS_RADIO=OFF
	cmake --build "$(PL_NAV_DAC_OUT)/host" --target gnss-iq-reference -j$(JOBS)
	python3 "$(ROOT)/fpga/e200_gnss/sim/nav_dac_vectors.py" "$(NAV_GPS1_TRACE)" \
	    "$(PL_NAV_DAC_OUT)" "$(PL_NAV_DAC_OUT)/host/gnss-iq-reference"
	source "$(VIVADO_SETTINGS)"; cd "$(PL_NAV_DAC_OUT)"; \
	    rtl="$(ROOT)/fpga/e200_gnss/rtl"; \
	    xvlog $(PL_V4_RTL) "$$rtl/gnss_dac_bridge.v" "$$rtl/gnss_sample_pacer.v" \
	        "$$XILINX_VIVADO/data/verilog/src/glbl.v" > compile.log 2>&1; \
	    xvlog -sv "$(ROOT)/fpga/e200_gnss/sim/test_nav_dac_pacing.sv" >> compile.log 2>&1; \
	    xelab --timescale 1ns/1ps -L xpm test_nav_dac_pacing glbl -s nav_paced >> compile.log 2>&1 \
	        || { tail -30 compile.log >&2; exit 1; }; \
	    read -r words < words.txt; \
	    xsim nav_paced -runall --testplusarg frame=frame.mem --testplusarg golden=golden.mem \
	        --testplusarg words=$$words --testplusarg samples=32768 > simulation.log 2>&1; \
	    if grep -Eq '^(Error|Fatal|Failure):' simulation.log; then tail -40 simulation.log >&2; exit 1; fi; \
	    grep -Fx 'PASS: paced GPS1 -> XPM FIFO -> DAC; three independent clock ratios, PS IQ match, stop and restart' simulation.log; \
	    xelab --timescale 1ns/1ps -L xpm test_nav_dac_pacing glbl -generic_top PACED=0 -s nav_free_running > negative-compile.log 2>&1; \
	    xsim nav_free_running -runall --testplusarg frame=frame.mem --testplusarg golden=golden.mem \
	        --testplusarg words=$$words --testplusarg samples=32768 > negative.log 2>&1; \
	    grep -E '^Fatal:.*FIFO/paired-request fault before explicit stop' negative.log

ad9361-dac-bridge-synth:
	mkdir -p "$(ROOT)/build/e200-ad9361-dac-bridge/synthesis"
	source "$(VIVADO_SETTINGS)"; cd "$(ROOT)/build/e200-ad9361-dac-bridge/synthesis"; \
	    vivado -mode batch -source "$(ROOT)/fpga/e200_gnss/sim/synth_ad9361_dac_bridge.tcl" > synth.log 2>&1 \
	        || { tail -60 synth.log >&2; exit 1; }; \
	    grep -Fx 'PASS: E200 DAC bridge out-of-context synthesis (xc7z020clg400-2)' synth.log

PL_TX_BENCH_OUT := $(ROOT)/build/e200-tx-bench-fixed
PL_TX_BENCH_SIM := $(ROOT)/build/e200-tx-bench-sim
.PHONY: fpga-tx-bench fpga-tx-bench-sim
fpga-tx-bench-sim:
	mkdir -p "$(PL_TX_BENCH_SIM)"
	source "$(VIVADO_SETTINGS)"; cd "$(PL_TX_BENCH_SIM)"; \
	    rtl="$(ROOT)/fpga/e200_gnss/rtl"; \
	    xvlog "$$rtl/gnss_dac_bridge.v" "$$rtl/e200_tx_bench.v" "$$XILINX_VIVADO/data/verilog/src/glbl.v" > compile.log 2>&1; \
	    xvlog -sv "$(ROOT)/fpga/e200_gnss/sim/test_e200_tx_bench.sv" >> compile.log 2>&1; \
	    xelab -L xpm test_e200_tx_bench glbl -s tx_bench_tb >> compile.log 2>&1 \
	        || { tail -30 compile.log >&2; exit 1; }; \
	    xsim tx_bench_tb -runall > simulation.log 2>&1; \
	    if grep -Eq '^(Error|Fatal|Failure):' simulation.log; then tail -40 simulation.log >&2; exit 1; fi; \
	    grep -Fx 'PASS: E200 TX bench burst order, length, disarm, link fault and stopped-clock watchdog' simulation.log

fpga-tx-bench: $(PL_TX_BENCH_OUT)/e200_gnss.xsa

$(PL_TX_BENCH_OUT)/e200_gnss.xsa: $(PL_SRC) Makefile
	$(MAKE) fpga-tx-bench-sim
	mkdir -p "$(PL_TX_BENCH_OUT)"
	python3 "$(ROOT)/fpga/e200_gnss/sim/v3_vectors.py" "$(PL_TX_BENCH_OUT)"
	source "$(VIVADO_SETTINGS)"; cd "$(PL_TX_BENCH_OUT)"; \
	    vivado -mode batch -source "$(ROOT)/fpga/e200_gnss/build.tcl" -tclargs "$(PL_TX_BENCH_OUT)" "$(JOBS)" v4-tx-bench > batch.log 2>&1 \
	    || { tail -80 batch.log >&2; exit 1; }

# Reuse the exact built kernel ABI. Do not rebuild Linux, modify the base
# device tree, or install these diagnostic components in an image.
TX_BENCH_SPI_OUT := $(CURDIR)/build/e200-tx-bench-spi

PL_TX_LOOP_OUT := $(ROOT)/build/e200-tx-loop
PL_TX_LOOP_SIM := $(ROOT)/build/e200-tx-loop-sim
.PHONY: fpga-tx-loop fpga-tx-loop-sim
fpga-tx-loop-sim:
	mkdir -p "$(PL_TX_LOOP_SIM)"
	source "$(VIVADO_SETTINGS)"; cd "$(PL_TX_LOOP_SIM)"; \
	    xvlog "$(ROOT)/fpga/e200_gnss/rtl/e200_tx_trace.v" "$$XILINX_VIVADO/data/verilog/src/glbl.v" > compile.log 2>&1; \
	    xvlog -sv "$(ROOT)/fpga/e200_gnss/sim/test_e200_tx_trace.sv" >> compile.log 2>&1; \
	    xelab -L xpm test_e200_tx_trace glbl -s trace >> compile.log 2>&1 \
	        || { tail -30 compile.log >&2; exit 1; }; \
	    xsim trace -runall > simulation.log 2>&1; \
	    if grep -Eq '^(Error|Fatal|Failure):' simulation.log; then tail -40 simulation.log >&2; exit 1; fi; \
	    grep -Fx 'PASS: TX trace trigger, timestamps, tail, readback, re-arm and overflow' simulation.log

fpga-tx-loop: $(PL_TX_LOOP_OUT)/SHA256SUMS

$(PL_TX_LOOP_OUT)/SHA256SUMS: $(PL_SRC) Makefile scripts/package_sd.py
	$(MAKE) fpga-tx-loop-sim fpga-tx-bench-sim
	mkdir -p "$(PL_TX_LOOP_OUT)"
	python3 "$(ROOT)/fpga/e200_gnss/sim/v3_vectors.py" "$(PL_TX_LOOP_OUT)"
	source "$(VIVADO_SETTINGS)"; cd "$(PL_TX_LOOP_OUT)"; \
	    vivado -mode batch -source "$(ROOT)/fpga/e200_gnss/build.tcl" -tclargs "$(PL_TX_LOOP_OUT)" "$(JOBS)" v4-tx-loop > batch.log 2>&1 \
	        || { tail -80 batch.log >&2; exit 1; }; \
	    vivado -mode batch -source "$(ROOT)/fpga/e200_gnss/sim/audit-tx-pads.tcl" -tclargs "$(PL_TX_LOOP_OUT)" > audit-pads.log 2>&1; \
	    grep -Fq 'All user specified timing constraints are met.' timing.rpt; \
	    python3 "$(CURDIR)/scripts/package_sd.py" extract-bit e200_gnss.xsa e200_gnss.bit; \
	    sha256sum e200_gnss.xsa e200_gnss.bit timing.rpt audit-pads.log > SHA256SUMS

.PHONY: tx-bench-spi
tx-bench-spi:
	test -s "$(LINUX_O)/arch/arm/boot/zImage"
	test -s "$(LINUX_O)/include/generated/utsrelease.h"
	grep -Fx 'CONFIG_SPI_CADENCE=y' "$(LINUX_O)/.config"
	grep -Fx 'CONFIG_OF_CONFIGFS=y' "$(LINUX_O)/.config"
	grep -Fx '# CONFIG_SPI_SPIDEV is not set' "$(LINUX_O)/.config"
	mkdir -p "$(TX_BENCH_SPI_OUT)/module"
	cp linux/drivers/spi/spidev.c "$(TX_BENCH_SPI_OUT)/module/"
	printf '%s\n' 'obj-m := spidev.o' > "$(TX_BENCH_SPI_OUT)/module/Makefile"
	if test -s "$(LINUX_O)/Module.symvers"; then \
	    $(KMAKE) M="$(TX_BENCH_SPI_OUT)/module" modules; \
	else \
	    test -s "$(LINUX_O)/vmlinux.symvers"; \
	    $(KMAKE) M="$(TX_BENCH_SPI_OUT)/module" KBUILD_EXTRA_SYMBOLS="$(LINUX_O)/vmlinux.symvers" modules; \
	fi
	dtc -I dts -O dtb -o "$(TX_BENCH_SPI_OUT)/ad9361-tx-bench.dtbo" "$(BOARD)/linux/ad9361-tx-bench-overlay.dts"

$(OUT)/e200_gnss.bit: $(XSA) scripts/package_sd.py
	python3 scripts/package_sd.py extract-bit "$<" "$@"

hardware: $(OUT)/e200_gnss.bit

$(LINUX_O)/.config: $(BOARD)/linux/fragment.config Makefile sources.lock.json | sources $(LINUX_O)
	$(KMAKE) xilinx_zynq_defconfig
	cd "$(LINUX_O)"; "$(CURDIR)/linux/scripts/kconfig/merge_config.sh" -m .config "$<"
	$(KMAKE) olddefconfig
	while IFS= read -r config; do grep -Fx -- "$$config" "$@"; done < "$<"

linux: $(LINUX_O)/.config
	$(KMAKE) -j$(JOBS) zImage

$(OUT)/u-boot.dtb: $(BOARD)/u-boot/zynq-e200.dts sources.lock.json | sources
	cpp -nostdinc -undef -D__DTS__ -x assembler-with-cpp -P \
	    -I u-boot/arch/arm/dts -I u-boot/include "$<" | dtc -I dts -O dtb -o "$@"

$(UBOOT_O)/.config: $(BOARD)/u-boot/fragment.config Makefile sources.lock.json | sources $(UBOOT_O)
	$(UMAKE) xilinx_zynq_virt_defconfig
	cd "$(UBOOT_O)"; "$(CURDIR)/u-boot/scripts/kconfig/merge_config.sh" -m .config "$<"
	$(UMAKE) olddefconfig
	grep -Fx 'CONFIG_CMD_FPGA_LOADBP=y' "$@"
	grep -F 'uenvcmd' "$@"

u-boot: $(UBOOT_O)/.config $(OUT)/u-boot.dtb
	$(UMAKE) -j$(JOBS) u-boot.elf

$(OUT)/devicetree.dtb: $(XSA) $(BOARD)/linux/system-user.dtsi scripts/gen_dt.tcl sources.lock.json | sources $(OUT)
	source "$(VITIS_SETTINGS)"; xsct scripts/gen_dt.tcl "$<" "$(CURDIR)/device-tree-xlnx" "$(OUT)/dt" "$(BOARD)/linux/system-user.dtsi"
	cpp -nostdinc -undef -D__DTS__ -x assembler-with-cpp -P -I "$(OUT)/dt" -I linux/include -I linux/arch/arm/boot/dts "$(OUT)/dt/system-top.dts" > "$(OUT)/dt/system-top.pp.dts"
	dtc -@ -I dts -O dtb -o "$@" "$(OUT)/dt/system-top.pp.dts"

$(OUT)/fsbl.elf: $(XSA) scripts/build_fsbl.tcl sources.lock.json | sources $(OUT)
	# The generated app lacks dependencies from its objects to BSP headers.
	rm -rf "$(OUT)/fsbl"
	source "$(VITIS_SETTINGS)"; xsct scripts/build_fsbl.tcl "$<" "$(CURDIR)/embeddedsw" "$(OUT)/fsbl"; \
	    $(MAKE) -j1 -C "$(OUT)/fsbl" all
	cp "$(OUT)/fsbl/executable.elf" "$@"

$(OUT)/BOOT.BIN: $(OUT)/fsbl.elf u-boot Makefile
	printf 'the_ROM_image:\n{\n  [bootloader] %s\n  %s\n}\n' "$<" "$(UBOOT_O)/u-boot.elf" > "$(OUT)/boot.bif"
	source "$(VITIS_SETTINGS)"; bootgen -arch zynq -image "$(OUT)/boot.bif" -o "$@" -w on

$(BR_O)/.config: $(BOARD)/buildroot/defconfig $(BR_EXTRA) Makefile sources.lock.json | sources $(BR_O)
	sed -e 's|@ARM_TOOLCHAIN@|$(ARM_TOOLCHAIN)|g' -e 's|@BOARD@|$(BOARD)|g' "$<" $(BR_EXTRA) > "$(BR_O)/e200.defconfig"
	$(BMAKE) defconfig BR2_DEFCONFIG="$(BR_O)/e200.defconfig"

$(OUT)/gnss-board-id: $(BOARD)/linux/gnss-board-id.c | $(OUT)
	"$(CROSS)gcc" -O2 -static -Wall -Wextra -Werror -o "$@" "$<"

$(OUT)/gps1-fixture.h: $(ROOT)/tests/reference/gps1_init.hex | $(OUT)
	python3 -c 'from pathlib import Path; b=bytes.fromhex(Path("$<").read_text()); print("static const unsigned char gps1_fixture[] = {" + ",".join(map(str,b)) + "};")' > "$@"

$(OUT)/gnss-mailbox-test: $(BOARD)/linux/gnss-mailbox-test.c $(OUT)/gps1-fixture.h
	"$(CROSS)gcc" -mcpu=cortex-a9 -mfpu=neon -std=gnu11 -O2 -static -Wall -Wextra -Werror -I"$(OUT)" -o "$@" "$<"

# Buildroot 2022.02's external-toolchain hook assumes lib exists before
# it creates lib32/lib64 aliases; this SDK uses the plain lib directory.
$(BR_O)/.vitis-toolchain: $(BR_O)/.config scripts/fix_vitis_binutils.sh
	mkdir -p "$(BR_SYSROOT)/lib" "$(BR_SYSROOT)/usr/lib"
	$(BMAKE) toolchain
	bash scripts/fix_vitis_binutils.sh "$(ARM_TOOLCHAIN)" "$(BR_O)/host/bin"
	touch "$@"

ifneq ($(DROPBEAR_POLICY),)
# Buildroot reads localoptions.h on package extraction, not each rebuild.
$(BR_O)/.dropbear-policy: $(DROPBEAR_POLICY) $(BR_O)/.vitis-toolchain
	$(BMAKE) dropbear-dirclean
	touch "$@"
endif

rootfs: $(BR_O)/.vitis-toolchain $(OUT)/gnss-board-id $(OUT)/gnss-mailbox-test $(if $(DROPBEAR_POLICY),$(BR_O)/.dropbear-policy)
	$(if $(BR_EXTRA),chmod 700 "$(BR_O)")
	$(MAKE) -C "$(ROOT)" ps-arm-static JOBS=$(JOBS)
	# Vitis ships an ld.so.conf; standard loader paths suffice for this rootfs.
	rm -f "$(BR_O)/target/etc/ld.so.conf"
	GNSS_BOARD_ID="$(OUT)/gnss-board-id" GNSS_PS="$(PS_OUT)" GNSS_MAILBOX_TEST="$(OUT)/gnss-mailbox-test" $(BMAKE)

sd: $(OUT)/BOOT.BIN hardware $(OUT)/devicetree.dtb linux rootfs
	$(if $(BR_EXTRA),install -d -m 700 "$(IMAGE_DIR)")
	python3 scripts/package_sd.py package --xsa "$(XSA)" --inputs "$(OUT)" --rootfs "$(BR_O)/images/rootfs.cpio.gz" \
	    --uenv "$(BOARD)/boot/uEnv.txt" --output "$(IMAGE_DIR)/e200-gnss"
	$(if $(BR_EXTRA),awk '{print "192.168.3.122 " $$0}' "$(BR_O)/target/etc/e200-ssh/host_key.pub" > "$(IMAGE_DIR)/known_hosts")

sd-image: sd
	python3 scripts/package_sd.py image "$(IMAGE_DIR)/e200-gnss" "$(IMAGE_DIR)/e200-gnss-sd.img"

verify-sd:
	python3 scripts/package_sd.py verify "$(IMAGE_DIR)/e200-gnss"

# The generic v4 build pairs one acceptance-tested PL/PS build, and never
# includes the board-specific SSH material from the lab initramfs.
sd-v4:
	python3 scripts/package_sd.py package-v4 --base "$(V4_BASE)" --xsa "$(V4_XSA)" \
	    --ps "$(V4_PS)" --build-checksums "$(V4_BUILD_CHECKSUMS)" --output "$(V4_BUNDLE)"

sd-v4-image: sd-v4
	python3 scripts/package_sd.py image "$(V4_BUNDLE)" "$(V4_BUNDLE)-sd.img"

# Separate diagnostic stream and handoff. Never overwrite the known-good v4.
PL_V4_DMA_OUT := $(ROOT)/build/e200-gnss-v4-dma
IQ_OUT := $(CURDIR)/build/e200-gnss-v4-dma
IQ_SRC := $(BOARD)/linux/gnss_iq
IQ_MODULE := $(IQ_OUT)/module/gnss_iq.ko
IQ_CLI := $(IQ_OUT)/gnss-iq-capture
IQ_DTBO := $(IQ_OUT)/gnss-iq.dtbo
IQ_RUNTIME_DTBO := $(IQ_OUT)/gnss-iq-runtime.dtbo

.PHONY: fpga-v4-dma fpga-v4-dma-sim iq-dma-tools sd-v4-dma sd-v4-dma-image
fpga-v4-dma-sim:
	mkdir -p "$(PL_V4_DMA_OUT)"
	iverilog -g2012 -s test_iq_capture -o "$(PL_V4_DMA_OUT)/test.vvp" \
	    "$(ROOT)/fpga/e200_gnss/rtl/gnss_iq_capture.v" "$(ROOT)/fpga/e200_gnss/sim/test_iq_capture.sv"
	vvp "$(PL_V4_DMA_OUT)/test.vvp"
	verilator --lint-only -Wall "$(ROOT)/fpga/e200_gnss/rtl/gnss_iq_capture.v"
	python3 "$(ROOT)/tests/test_e200_iq_dma.py"

$(PL_V4_DMA_OUT)/e200_gnss.xsa: $(PL_SRC)
	mkdir -p "$(PL_V4_DMA_OUT)"
	python3 "$(ROOT)/fpga/e200_gnss/sim/v3_vectors.py" "$(PL_V4_DMA_OUT)"
	source "$(VIVADO_SETTINGS)"; cd "$(PL_V4_DMA_OUT)"; \
	    vivado -mode batch -source "$(ROOT)/fpga/e200_gnss/build.tcl" -tclargs "$(PL_V4_DMA_OUT)" "$(JOBS)" v4-dma > batch.log 2>&1 \
	    || { tail -80 batch.log >&2; exit 1; }

fpga-v4-dma: $(PL_V4_DMA_OUT)/e200_gnss.xsa

$(IQ_MODULE): $(addprefix $(IQ_SRC)/,Makefile gnss_iq.c gnss-iq-uapi.h) $(LINUX_O)/arch/arm/boot/zImage
	mkdir -p "$(IQ_OUT)/module"
	cp $(wordlist 1,3,$^) "$(IQ_OUT)/module/"
	$(KMAKE) modules_prepare
	if test -s "$(LINUX_O)/Module.symvers"; then \
	    $(KMAKE) M="$(IQ_OUT)/module" modules; \
	else \
	    test -s "$(LINUX_O)/vmlinux.symvers"; \
	    $(KMAKE) M="$(IQ_OUT)/module" KBUILD_EXTRA_SYMBOLS="$(LINUX_O)/vmlinux.symvers" modules; \
	fi

$(IQ_CLI): $(ROOT)/tools/e200/gnss-iq-capture.c $(IQ_SRC)/gnss-iq-uapi.h
	mkdir -p "$(IQ_OUT)"
	"$(CROSS)gcc" -mcpu=cortex-a9 -std=gnu11 -O2 -static -Wall -Wextra -Werror -I"$(IQ_SRC)" -o "$@" "$<"

$(IQ_DTBO): $(BOARD)/linux/gnss-iq-overlay.dts
	mkdir -p "$(IQ_OUT)"
	dtc -@ -I dts -O dtb -o "$@" "$<"

# The temporary overlay does not export global __symbols__ to the live tree.
$(IQ_RUNTIME_DTBO): $(BOARD)/linux/gnss-iq-overlay.dts
	mkdir -p "$(IQ_OUT)"
	dtc -I dts -O dtb -o "$@" "$<"

iq-dma-tools: $(IQ_MODULE) $(IQ_CLI) $(IQ_DTBO) $(IQ_RUNTIME_DTBO)

V4_DMA_BUNDLE ?= $(ROOT)/images/e200-gnss-v4-dma
sd-v4-dma: fpga-v4-dma iq-dma-tools iq-dma-arm
	grep -Fq 'All user specified timing constraints are met.' "$(PL_V4_DMA_OUT)/timing.rpt"
	python3 scripts/package_sd.py package-v4-dma --base "$(V4_BUNDLE)" --xsa "$(PL_V4_DMA_OUT)/e200_gnss.xsa" \
	    --dtbo "$(IQ_DTBO)" --module "$(IQ_MODULE)" --cli "$(IQ_CLI)" \
	    --trace "$(IQ_OUT)/arm/app/ps/gnss-ps" --init "$(BOARD)/buildroot/S46gnss-iq" \
	    --kernel "$(LINUX_O)/arch/arm/boot/zImage" --output "$(V4_DMA_BUNDLE)"

sd-v4-dma-image: sd-v4-dma
	python3 scripts/package_sd.py image "$(V4_DMA_BUNDLE)" "$(V4_DMA_BUNDLE)-sd.img"

.PHONY: iq-dma-diagnostics iq-dma-arm
iq-dma-diagnostics: iq-dma-tools iq-dma-arm
	cmake -S "$(ROOT)" -B "$(IQ_OUT)/host" -DGNSS_RADIO=OFF -DGNSS_TESTS=ON -DCMAKE_BUILD_TYPE=Release
	cmake --build "$(IQ_OUT)/host" -j$(JOBS)

iq-dma-arm:
	cmake -S "$(ROOT)" -B "$(IQ_OUT)/arm" -DCMAKE_TOOLCHAIN_FILE="$(ROOT)/cmake/arm-linux-gnueabihf.cmake" \
	    -DGNSS_RADIO=OFF -DGNSS_TESTS=OFF -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXE_LINKER_FLAGS=-static
	cmake --build "$(IQ_OUT)/arm" --target gnss-ps -j$(JOBS)

.PHONY: fpga-nav-session-sim
fpga-nav-session-sim:
	test -s "$(PL_NAV_DAC_OUT)/frame.mem" && test -s "$(PL_NAV_DAC_OUT)/golden.mem"
	source "$(VIVADO_SETTINGS)"; cd "$(PL_NAV_DAC_OUT)"; \
	    rtl="$(ROOT)/fpga/e200_gnss/rtl"; \
	    xvlog $(PL_V4_RTL) "$$rtl/gnss_dac_bridge.v" "$$rtl/gnss_sample_pacer.v" \
	        "$$rtl/e200_nav_tx.v" "$$XILINX_VIVADO/data/verilog/src/glbl.v" > session-compile.log 2>&1; \
	    xvlog -sv "$(ROOT)/fpga/e200_gnss/sim/test_nav_tx_session.sv" >> session-compile.log 2>&1; \
	    xelab --timescale 1ns/1ps -L xpm test_nav_tx_session glbl -s nav_session >> session-compile.log 2>&1 \
	        || { tail -30 session-compile.log >&2; exit 1; }; \
	    read -r words < words.txt; \
	    xsim nav_session -runall --testplusarg frame=frame.mem --testplusarg golden=golden.mem \
	        --testplusarg words=$$words --testplusarg samples=32768 > session-simulation.log 2>&1; \
	    if grep -Eq '^(Error|Fatal|Failure):' session-simulation.log; then tail -40 session-simulation.log >&2; exit 1; fi; \
	    grep -Fx 'PASS: navigation TX session; PS IQ/EOS, long run, abort, stale DONE, stopped DAC, pair fault and restart' session-simulation.log

PL_NAV_TX_OUT := $(ROOT)/build/e200-nav-tx-loop
.PHONY: fpga-nav-tx
fpga-nav-tx:
	$(MAKE) fpga-nav-dac-sim NAV_GPS1_TRACE="$(NAV_GPS1_TRACE)"
	$(MAKE) fpga-nav-session-sim fpga-tx-loop-sim fpga-tx-bench-sim ad9361-dac-bridge-sim
	mkdir -p "$(PL_NAV_TX_OUT)"
	python3 "$(ROOT)/fpga/e200_gnss/sim/v3_vectors.py" "$(PL_NAV_TX_OUT)"
	source "$(VIVADO_SETTINGS)"; cd "$(PL_NAV_TX_OUT)"; \
	    vivado -mode batch -source "$(ROOT)/fpga/e200_gnss/build.tcl" -tclargs "$(PL_NAV_TX_OUT)" "$(JOBS)" v4-nav-loop > batch.log 2>&1 \
	        || { tail -80 batch.log >&2; exit 1; }; \
	    vivado -mode batch -source "$(ROOT)/fpga/e200_gnss/sim/audit-tx-pads.tcl" -tclargs "$(PL_NAV_TX_OUT)" > audit-pads.log 2>&1; \
	    grep -Fq 'All user specified timing constraints are met.' timing.rpt; \
	    python3 "$(CURDIR)/scripts/package_sd.py" extract-bit e200_gnss.xsa e200_gnss.bit; \
	    sha256sum e200_gnss.xsa e200_gnss.bit timing.rpt audit-pads.log > SHA256SUMS

.PHONY: nav-tx-overlay
nav-tx-overlay:
	mkdir -p "$(PL_NAV_TX_OUT)"
	dtc -I dts -O dtb -o "$(PL_NAV_TX_OUT)/gnss-nav-tx.dtbo" "$(BOARD)/linux/gnss-nav-tx-overlay.dts"

PL_NAV_TRACE_SIM := $(ROOT)/build/e200-nav-trace-sim
.PHONY: fpga-nav-trace-sim
fpga-nav-trace-sim:
	test -n "$(NAV_GPS1_TRACE)" && test -s "$(NAV_GPS1_TRACE)"
	mkdir -p "$(PL_NAV_TRACE_SIM)"
	cmake -S "$(ROOT)" -B "$(PL_NAV_TRACE_SIM)/host" -DCMAKE_BUILD_TYPE=Release -DGNSS_TESTS=OFF -DGNSS_RADIO=OFF
	cmake --build "$(PL_NAV_TRACE_SIM)/host" --target gnss-iq-reference -j$(JOBS)
	python3 "$(ROOT)/fpga/e200_gnss/sim/nav_dac_vectors.py" "$(NAV_GPS1_TRACE)" \
	    "$(PL_NAV_TRACE_SIM)" "$(PL_NAV_TRACE_SIM)/host/gnss-iq-reference" --samples 7680
	source "$(VIVADO_SETTINGS)"; cd "$(PL_NAV_TRACE_SIM)"; \
	    rtl="$(ROOT)/fpga/e200_gnss/rtl"; \
	    xvlog $(PL_V4_RTL) "$$rtl/gnss_dac_bridge.v" "$$rtl/gnss_sample_pacer.v" \
	        "$$rtl/e200_nav_tx.v" "$$rtl/e200_tx_trace.v" "$$XILINX_VIVADO/data/verilog/src/glbl.v" > compile.log 2>&1; \
	    xvlog -sv "$(ROOT)/fpga/e200_gnss/sim/test_nav_tx_trace.sv" >> compile.log 2>&1; \
	    xelab --timescale 1ns/1ps -L xpm test_nav_tx_trace glbl -s nav_trace >> compile.log 2>&1 \
	        || { tail -30 compile.log >&2; exit 1; }; \
	    read -r words < words.txt; \
	    xsim nav_trace -runall --testplusarg frame=frame.mem --testplusarg golden=golden.mem \
	        --testplusarg words=$$words --testplusarg samples=7680 > simulation.log 2>&1; \
	    if grep -Eq '^(Error|Fatal|Failure):' simulation.log; then tail -40 simulation.log >&2; exit 1; fi; \
	    grep -E '^PASS: navigation trace captured [0-9]+ rows, 7680 TX/RX pairs, modeled delay 46 clocks' simulation.log
	python3 "$(ROOT)/tools/e200/check-nav-loop.py" "$(PL_NAV_TRACE_SIM)/navigation.trace" \
	    "$(PL_NAV_TRACE_SIM)/frame.gps1" --renderer "$(PL_NAV_TRACE_SIM)/host/gnss-iq-reference" \
	    --ca-rom "$(PL_NAV_TRACE_SIM)/gps_ca_v3.mem" | tee "$(PL_NAV_TRACE_SIM)/comparison.json"


.PHONY: sd-v4-lab sd-v4-lab-image
sd-v4-lab:
	python3 scripts/package_sd.py package-v4-lab --base "$(V4_BUNDLE)" \
	    --lab-base "$(V4_LAB_BASE)" --output "$(V4_LAB_BUNDLE)"

sd-v4-lab-image: sd-v4-lab
	python3 scripts/package_sd.py image "$(V4_LAB_BUNDLE)" "$(V4_LAB_BUNDLE)-sd.img"
	chmod 600 "$(V4_LAB_BUNDLE)-sd.img" "$(V4_LAB_BUNDLE)-sd.img.sha256"

CLOCK_PROFILE ?= v4-clock-ref
CLOCK_OUT ?= $(ROOT)/build/e200-$(patsubst v4-%,%,$(CLOCK_PROFILE))
CLOCK_SIM := $(ROOT)/build/e200-clock-sim
.PHONY: fpga-clock-sim fpga-clock clock-bootfiles
fpga-clock-sim:
	mkdir -p "$(CLOCK_SIM)"
	cd "$(CLOCK_SIM)"; set -e; \
	    python3 "$(ROOT)/tools/e200/gen-offset-fir.py" gnss_offset_fir.mem; \
	    for module in e200_ref_measure e200_clock_dac gnss_offset_iq; do \
	        iverilog -g2012 -Wall -s "tb_$$module" -o "$$module" \
	            "$(ROOT)/fpga/e200_gnss/rtl/$$module.v" "$(ROOT)/fpga/e200_gnss/sim/tb_$$module.sv"; \
	        vvp "$$module"; \
	    done

fpga-clock: fpga-clock-sim
	test "$(CLOCK_PROFILE)" = v4-clock-ref || test "$(CLOCK_PROFILE)" = v4-offset-iq
	mkdir -p "$(CLOCK_OUT)"
	python3 "$(ROOT)/fpga/e200_gnss/sim/v3_vectors.py" "$(CLOCK_OUT)"
	python3 "$(ROOT)/tools/e200/gen-offset-fir.py" "$(CLOCK_OUT)/gnss_offset_fir.mem"
	set -e; source "$(VIVADO_SETTINGS)"; cd "$(CLOCK_OUT)"; \
	    vivado -mode batch -source "$(ROOT)/fpga/e200_gnss/build.tcl" -tclargs "$(CLOCK_OUT)" "$(JOBS)" "$(CLOCK_PROFILE)" > batch.log 2>&1 \
	        || { tail -80 batch.log >&2; exit 1; }; \
	    grep -Fq 'All user specified timing constraints are met.' timing.rpt; \
	    vivado -mode batch -source "$(ROOT)/fpga/e200_gnss/sim/audit-tx-pads.tcl" -tclargs "$(CLOCK_OUT)" nav-pa > audit-pads.log 2>&1; \
	    dtc -I dts -O dtb -o gnss-nav-tx.dtbo "$(BOARD)/linux/gnss-nav-tx-overlay.dts"; \
	    python3 "$(CURDIR)/scripts/package_sd.py" extract-bit e200_gnss.xsa e200_gnss.bit; \
	    chmod 600 e200_gnss.bit; \
	    sha256sum e200_gnss.xsa e200_gnss.bit gnss-nav-tx.dtbo timing.rpt cdc.rpt drc.rpt audit-pads.log > SHA256SUMS

clock-bootfiles: fpga-clock
	python3 scripts/clock_bootfiles.py "$(V4_LAB_BUNDLE)" "$(CLOCK_OUT)" "$(ROOT)/images/e200-$(patsubst v4-%,%,$(CLOCK_PROFILE))-lab"
