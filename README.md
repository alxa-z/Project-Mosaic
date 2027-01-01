# Project Mosaic

Project Mosaic is a low-level, real-time Vulkan renderer built from scratch in C++20 using Vulkan-Hpp and GLFW. The project explores graphics programming, explicit GPU resource management, and rendering engine architecture without relying on an existing graphics engine.

The current implementation renders an RGB triangle using a device-local vertex buffer and an explicit staging-buffer upload workflow.

## Implemented Features

- Vulkan initialization, physical and logical device selection, and queue management.
- Swapchain management, window resizing, and graphics pipeline creation.
- Frame synchronization using semaphores and fences.
- Custom RAII-based Vulkan resource ownership.
- Explicit GPU memory allocation, memory type selection, and buffer abstractions.
- Host-visible and device-local memory management, including non-coherent memory flushing.
- Staging-buffer transfers using command buffers, memory barriers, and fences.
- Automated GLSL compilation, SPIR-V validation, and shader embedding.
- CPU and optional GPU tests, with Vulkan API and synchronization validation.

## Technology Stack

C++20 · Vulkan · Vulkan-Hpp · GLFW · GLSL · SPIR-V · CMake · Ninja

## Getting Started

The project targets Linux with GNU C++. Automatic dependency installation supports CachyOS and Arch Linux. A working Vulkan-compatible GPU driver, graphical session, Git, and GNU Make are required. Other Linux distributions require equivalent system packages.

Clone the repository:

```bash
git clone https://github.com/alxa-z/Project-Mosaic.git
cd Project-Mosaic
```

Build and launch the renderer with a single command:

```bash
make run
```

This installs missing build dependencies on Arch-based systems using `pacman` (sudo access may be required), configures CMake, compiles and validates shaders, builds the application, and launches the renderer. GPU drivers must be installed separately to match the system hardware. On other Linux distributions, install the equivalent dependencies first and use `make run INSTALL_DEPS=0`.

## Development

| Command | Description |
| --- | --- |
| `make deps` | Install build and validation dependencies. |
| `make build` | Build the Debug configuration. |
| `make run` | Build and launch the renderer. |
| `make run CONFIG=release` | Build and launch the Release configuration. |
| `make test` | Build and run the standard tests. |
| `make gpu-test` | Build and run the optional GPU tests. |
| `make clean` | Remove the selected configuration's build directory. |

Debug builds enable Vulkan validation by default. Release builds disable it by default. GPU tests require a graphical session and a working Vulkan driver.

## Project Structure

```text
Project-Mosaic/
├── cmake/          # Shader embedding utilities
├── shaders/        # GLSL vertex and fragment shaders
├── src/            # Application and window management
│   └── vulkan/     # Vulkan rendering and GPU resource management
├── tests/          # CPU and GPU tests
├── CMakeLists.txt
├── CMakePresets.json
├── Makefile
└── README.md
```

## Project Status

Under active development. The current focus is the foundational rendering architecture, explicit GPU memory management, and reliable resource transfers.
