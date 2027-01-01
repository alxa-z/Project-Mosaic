.DEFAULT_GOAL := run

CONFIG ?= debug
INSTALL_DEPS ?= 1
GPU_TESTS ?= OFF
PRESET := linux-gcc-$(CONFIG)
BUILD_DIR := build/$(PRESET)
PACKAGES := gcc binutils cmake ninja glfw vulkan-headers vulkan-icd-loader shaderc spirv-tools vulkan-validation-layers

ifeq ($(filter $(CONFIG),debug release),)
$(error CONFIG must be debug or release)
endif

.PHONY: deps configure build run test gpu-test clean

deps:
	@if [ "$(INSTALL_DEPS)" = "1" ]; then \
		if ! command -v pacman >/dev/null 2>&1; then \
			echo 'Install equivalent system dependencies and use INSTALL_DEPS=0.'; exit 1; \
		fi; \
		if ! pacman -Q $(PACKAGES) >/dev/null 2>&1; then \
			sudo pacman -S --needed $(PACKAGES); \
		fi; \
	fi

configure: deps
	cmake --preset $(PRESET) -DMOSAIC_BUILD_APP=ON -DBUILD_TESTING=ON -DMOSAIC_ENABLE_GPU_TESTS=$(GPU_TESTS)

build: configure
	cmake --build --preset $(PRESET)

run: build
	./$(BUILD_DIR)/Project-Mosaic

test: build
	ctest --preset $(PRESET)

gpu-test:
	$(MAKE) build CONFIG=$(CONFIG) GPU_TESTS=ON INSTALL_DEPS=$(INSTALL_DEPS)
	ctest --preset $(PRESET) -L gpu

clean:
	$(RM) -r $(BUILD_DIR)
