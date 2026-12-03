#include "vulkan/VulkanContext.h"
#include "Window.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <bit>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace std::chrono_literals;

void render(mosaic::Window& window, mosaic::VulkanContext& renderer, bool expectRecreation) {
	auto frames = 0;
	bool recreated = false;
	const auto deadline = std::chrono::steady_clock::now() + 5s;
	while (frames < 20 && std::chrono::steady_clock::now() < deadline) {
		mosaic::Window::pollEvents();
		if (window.takeFramebufferResize()) {
			renderer.invalidateSwapchain();
		}
		const auto result = renderer.drawFrame(window.framebufferSize());
		frames += result.presented ? 1 : 0;
		recreated = recreated || result.recreated;
	}
	if (frames != 20 || (expectRecreation && !recreated)) {
		throw std::runtime_error("Expected 20 successful presentations and the requested swapchain recreation");
	}
}

void checkZeroExtent(mosaic::VulkanContext& renderer) {
	renderer.invalidateSwapchain();
	const auto paused = renderer.drawFrame(vk::Extent2D{});
	if (paused.presented || paused.recreated) {
		throw std::runtime_error("Zero-sized framebuffer did not pause rendering");
	}
}

bool waitIconified(const mosaic::Window& window, bool expected) {
	const auto deadline = std::chrono::steady_clock::now() + 3s;
	while (window.iconified() != expected && std::chrono::steady_clock::now() < deadline) {
		glfwWaitEventsTimeout(0.02);
	}
	return window.iconified() == expected;
}

void checkMemory(const mosaic::VulkanContext& context) {
	using Property = vk::MemoryPropertyFlagBits;
	const auto& properties = context.getMemoryProperties();
	const auto& limits = context.getPhysicalDeviceLimits();
	if (properties.memoryHeapCount == 0 || properties.memoryHeapCount > VK_MAX_MEMORY_HEAPS ||
		properties.memoryTypeCount == 0 || properties.memoryTypeCount > VK_MAX_MEMORY_TYPES ||
		!std::has_single_bit(limits.nonCoherentAtomSize) || limits.maxMemoryAllocationCount == 0) {
		throw std::runtime_error("Vulkan returned invalid memory properties or limits");
	}
	for (std::uint32_t index = 0; index < properties.memoryHeapCount; ++index) {
		if (properties.memoryHeaps[index].size == 0) {
			throw std::runtime_error("Vulkan returned an empty memory heap");
		}
	}
	for (std::uint32_t index = 0; index < properties.memoryTypeCount; ++index) {
		const auto& type = properties.memoryTypes[index];
		if (type.heapIndex >= properties.memoryHeapCount || ((type.propertyFlags & Property::eDeviceLocal) &&
			!(properties.memoryHeaps[type.heapIndex].flags & vk::MemoryHeapFlagBits::eDeviceLocal))) {
			throw std::runtime_error("Vulkan memory type does not match its heap");
		}
	}

	const auto device = context.getDevice();
	const auto& dispatch = context.getDispatch();
	const vk::BufferCreateInfo bufferInfo({}, 4096, vk::BufferUsageFlagBits::eTransferSrc);
	const auto buffer = mosaic::ownChild(device, device.createBuffer(bufferInfo, nullptr, dispatch), dispatch);
	const auto requirements = device.getBufferMemoryRequirements(buffer.get(), dispatch);
	if (requirements.size < bufferInfo.size || !std::has_single_bit(requirements.alignment)) {
		throw std::runtime_error("Vulkan returned invalid buffer size or alignment requirements");
	}

	constexpr auto required = Property::eHostVisible | Property::eHostCoherent;
	constexpr auto preferred = Property::eHostCached;
	const auto isCompatible = [&](std::uint32_t index) {
		return index < properties.memoryTypeCount && (requirements.memoryTypeBits & (std::uint32_t{1} << index)) &&
			(properties.memoryTypes[index].propertyFlags & required) == required;
	};
	const auto selected = mosaic::findMemoryType(properties, requirements.memoryTypeBits, required, preferred);
	if (!isCompatible(selected)) {
		throw std::runtime_error("Memory type selection did not honor Vulkan buffer requirements");
	}

	constexpr int iterations = 32;
	for (int iteration = 0; iteration < iterations; ++iteration) {
		const auto allocation = context.allocateMemory(requirements, required, preferred);
		const auto info = allocation.getInfo();
		if (!allocation || info.size != requirements.size || !isCompatible(info.memoryTypeIndex) ||
			info.propertyFlags != properties.memoryTypes[info.memoryTypeIndex].propertyFlags) {
			throw std::runtime_error("Vulkan memory allocation did not match its requirements or metadata");
		}
		if (iteration == 0) {
			std::cout << "Buffer requirements: " << requirements.size << " bytes, alignment " << requirements.alignment
				<< ", memoryTypeBits=0x" << std::hex << requirements.memoryTypeBits << std::dec
				<< " | selected type " << info.memoryTypeIndex << ' ' << vk::to_string(info.propertyFlags) << '\n';
		}
	}
	std::cout << "Completed " << iterations << " device memory allocations and releases\n";
}

}

int main(int argc, char** argv) {
	const std::string_view mode = argc == 2 ? argv[1] : "";
	try {
		mosaic::ValidationLog log;
		bool skipped = false;
		{
			mosaic::Window window;
			const bool wayland = glfwGetPlatform() == GLFW_PLATFORM_WAYLAND;
			std::cout << "GLFW backend: " << (wayland ? "Wayland" : "X11") << '\n';
			if (mode.empty()) {
				struct SurfaceCreationFailed {};

				try {
					const mosaic::VulkanContext incomplete(
						window.vulkanExtensions(),
						[](vk::Instance) -> vk::SurfaceKHR {
							throw SurfaceCreationFailed{};
						},
						true, log);
					throw std::runtime_error("Expected the injected surface initializer to fail");
				}
				catch (const SurfaceCreationFailed&) {
					// Instance and debug messenger must both unwind before creating the next context.
				}
			}

			mosaic::VulkanContext renderer(
				window.vulkanExtensions(),
				[&window](vk::Instance instance) {
					return window.createSurface(instance);
				},
				true, log);
			if (mode == "memory") {
				checkMemory(renderer);
			}
			else {
				render(window, renderer, true);
			}

			if (mode.empty()) {
				checkZeroExtent(renderer);
				render(window, renderer, true);
			}
			else if (mode == "resize") {
				for (const auto width : {640, 1000, 1280}) {
					int windowWidth{}, windowHeight{};
					glfwGetWindowSize(window.nativeHandle(), &windowWidth, &windowHeight);
					if (windowWidth == width && windowHeight == width * 9 / 16) {
						continue;
					}
					const auto before = window.framebufferSize();
					glfwSetWindowSize(window.nativeHandle(), width, width * 9 / 16);
					const auto deadline = std::chrono::steady_clock::now() + 3s;
					while (window.framebufferSize() == before && std::chrono::steady_clock::now() < deadline) {
						glfwWaitEventsTimeout(0.02);
					}
					if (window.framebufferSize() == before) {
						if (wayland) {
							std::cerr << "Wayland compositor did not grant the requested resize\n";
							skipped = true;
							break;
						}
						throw std::runtime_error("Framebuffer did not resize");
					}
					render(window, renderer, true);
				}
			}
			else if (mode == "minimize") {
				if (wayland) {
					std::cerr << "Wayland does not provide programmatic minimize and restore through GLFW\n";
					skipped = true;
				}
				else {
					glfwIconifyWindow(window.nativeHandle());
					if (!waitIconified(window, true)) {
						std::cerr << "Window manager did not iconify the window\n";
						skipped = true;
					}
					else {
						checkZeroExtent(renderer);
						glfwRestoreWindow(window.nativeHandle());
						if (!waitIconified(window, false)) {
							throw std::runtime_error("Window did not restore");
						}
						render(window, renderer, true);
					}
				}
			}
			glfwSetWindowShouldClose(window.nativeHandle(), GLFW_TRUE);
			if (!window.shouldClose()) {
				throw std::runtime_error("Window did not request shutdown");
			}
		}
		const auto errors = log.errors.load();
		const auto warnings = log.warnings.load();
		std::cout << "Vulkan validation: " << errors << " errors, " << warnings << " warnings\n";
		if (errors != 0 || warnings != 0) {
			return 1;
		}
		return skipped ? 77 : 0;
	}
	catch (const std::exception& error) {
		std::cerr << error.what() << '\n';
		return 1;
	}
}
