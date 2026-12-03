#ifndef MOSAIC_VULKANCONTEXT_H
#define MOSAIC_VULKANCONTEXT_H

#include "vulkan/buffer.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <span>

namespace mosaic {

struct ValidationLog {
	std::atomic_uint warnings{};
	std::atomic_uint errors{};
};

class VulkanContext {
private:
	struct FrameSync {
		DeviceHandle<vk::Semaphore> imageAvailable;
		DeviceHandle<vk::Fence> acquisition;
		DeviceHandle<vk::Fence> submission;
		bool acquisitionPending{};
	};

	struct Swapchain;

	void createDevice();
	bool recreateSwapchain(vk::Extent2D framebufferSize);
	void drain();
	void waitForFence(vk::Fence fence) const;

	// Dispatch and parents must outlive all handles referencing them.
	Dispatch dispatch;
	RootHandle<vk::Instance> instance;
	ChildHandle<vk::Instance, vk::DebugUtilsMessengerEXT> messenger;
	ChildHandle<vk::Instance, vk::SurfaceKHR> surface;
	bool khrSurfaceMaintenance{};
	bool extSurfaceMaintenance{};
	vk::PhysicalDevice physicalDevice;
	vk::PhysicalDeviceMemoryProperties memoryProperties;
	vk::PhysicalDeviceLimits physicalDeviceLimits;
	std::uint32_t graphicsFamily{};
	std::uint32_t presentFamily{};
	RootHandle<vk::Device> device;
	bool presentFences{};
	vk::Queue graphicsQueue;
	vk::Queue presentQueue;
	DeviceHandle<vk::PipelineLayout> pipelineLayout;
	Buffer vertexBuffer;
	std::array<FrameSync, 2> frames;
	std::unique_ptr<Swapchain> swapchain;
	std::size_t currentFrame{};
	bool rebuild{true};

public:
	using CreateSurface = std::function<vk::SurfaceKHR(vk::Instance)>;

	struct FrameResult {
		bool presented{};
		bool recreated{};
	};

	VulkanContext(std::span<const char* const> windowExtensions, const CreateSurface& createSurface,
		bool validation, ValidationLog& validationLog);
	~VulkanContext() noexcept;

	VulkanContext(const VulkanContext&) = delete;
	VulkanContext& operator=(const VulkanContext&) = delete;
	VulkanContext(VulkanContext&&) = delete;
	VulkanContext& operator=(VulkanContext&&) = delete;

	[[nodiscard]] const vk::PhysicalDeviceMemoryProperties& getMemoryProperties() const noexcept {
		return memoryProperties;
	}

	[[nodiscard]] const vk::PhysicalDeviceLimits& getPhysicalDeviceLimits() const noexcept {
		return physicalDeviceLimits;
	}

	// Borrowed for device resource operations. Both are tied to this context's lifetime.
	[[nodiscard]] vk::Device getDevice() const noexcept {
		return device.get();
	}

	[[nodiscard]] const Dispatch& getDispatch() const noexcept {
		return dispatch;
	}

	[[nodiscard]] MemoryAllocation allocateMemory(const vk::MemoryRequirements& requirements,
		vk::MemoryPropertyFlags required, vk::MemoryPropertyFlags preferred = {}) const;

	void invalidateSwapchain() noexcept {
		rebuild = true;
	}

	FrameResult drawFrame(vk::Extent2D framebufferSize);
};

}

#endif
