.DEFAULT_GOAL := help
MATLAB ?= /opt/Polyspace/R2020b/bin/matlab
JOBS ?= 4
.PHONY: help check-env verify-sources host test matlab matlab-bds arm reference ps-verify ps-arm-static
help:
	@echo "check-env      run host/MATLAB/Xilinx tool probes"
	@echo "verify-sources verify hashes of local reference inputs"
	@echo "test           build host library and run host tests"
	@echo "matlab         run MATLAB GPS reference tests"
	@echo "matlab-bds     run MATLAB BeiDou reference tests"
	@echo "arm            cross-compile libraries and gnss-ps for E200"
	@echo "ps-arm-static  build a static ARM diagnostic for E200"
	@echo "ps-verify      run the 30-minute historical GPS1 frame simulation"
	@echo "reference      export independent GPS reference vectors"
check-env:
	python3 tools/check_env.py --full --matlab "$(MATLAB)"
verify-sources:
	python3 tools/verify_sources.py
host: verify-sources
	cmake -S . -B build/host -DGNSS_TESTS=ON
	cmake --build build/host -j$(JOBS)
test: host
	ctest --test-dir build/host --output-on-failure
ps-verify: host
	build/host/app/ps/gnss-ps verify reference/gps-sdr-sim/brdc0010.22n
matlab: reference
	"$(MATLAB)" -batch "addpath('matlab'); run_all('gps')"
matlab-bds:
	"$(MATLAB)" -batch "addpath('matlab'); run_all('bds')"
arm: verify-sources
	cmake -S . -B build/arm -DCMAKE_TOOLCHAIN_FILE=cmake/arm-linux-gnueabihf.cmake -DGNSS_TESTS=OFF
	cmake --build build/arm -j$(JOBS)
ps-arm-static: verify-sources
	cmake -S . -B build/arm-ps-static -DCMAKE_TOOLCHAIN_FILE=cmake/arm-linux-gnueabihf.cmake -DGNSS_TESTS=OFF -DGNSS_RADIO=OFF -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXE_LINKER_FLAGS=-static
	cmake --build build/arm-ps-static --target gnss-ps -j$(JOBS)
reference:
	python3 tools/export_reference.py
