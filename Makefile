.DEFAULT_GOAL := help
JOBS ?= 4
.PHONY: help verify-sources host test arm ps-verify ps-arm-static
help:
	@echo "verify-sources verify hashes of local reference inputs"
	@echo "test           build host library and run host tests"
	@echo "arm            cross-compile libraries and gnss-ps for E200"
	@echo "ps-arm-static  build a static ARM diagnostic for E200"
	@echo "ps-verify      run the 30-minute historical GPS1 frame simulation"
verify-sources:
	python3 tools/verify_sources.py
host: verify-sources
	cmake -S . -B build/host -DGNSS_TESTS=ON
	cmake --build build/host -j$(JOBS)
test: host
	ctest --test-dir build/host --output-on-failure
ps-verify: host
	build/host/app/ps/gnss-ps verify reference/gps-sdr-sim/brdc0010.22n
arm: verify-sources
	cmake -S . -B build/arm -DCMAKE_TOOLCHAIN_FILE=cmake/arm-linux-gnueabihf.cmake -DGNSS_TESTS=OFF
	cmake --build build/arm -j$(JOBS)
ps-arm-static: verify-sources
	cmake -S . -B build/arm-ps-static -DCMAKE_TOOLCHAIN_FILE=cmake/arm-linux-gnueabihf.cmake -DGNSS_TESTS=OFF -DGNSS_RADIO=OFF -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXE_LINKER_FLAGS=-static
	cmake --build build/arm-ps-static --target gnss-ps -j$(JOBS)
