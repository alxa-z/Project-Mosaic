#ifndef MOSAIC_MEMORY_HPP
#define MOSAIC_MEMORY_HPP

#include "vulkan/Handles.h"

#include <cstdint>

namespace mosaic {

[[nodiscard]] std::uint32_t findMemoryType(const vk::PhysicalDeviceMemoryProperties& properties,
	std::uint32_t memoryTypeBits, vk::MemoryPropertyFlags required, vk::MemoryPropertyFlags preferred = {});

struct MemoryAllocationInfo {
	vk::DeviceSize size{};
	std::uint32_t memoryTypeIndex{};
	vk::MemoryPropertyFlags propertyFlags{};
};

// The device and dispatch must outlive the allocation. Before releasing it, retire all
// GPU accesses and destroy any live resources bound to it.
class MemoryAllocation {
private:
	OwnedHandle<vk::DeviceMemory, DeviceMemoryFree> memory;
	MemoryAllocationInfo info;

	MemoryAllocation(vk::DeviceMemory memory, DeviceMemoryFree freeMemory, MemoryAllocationInfo info) noexcept;

	friend MemoryAllocation allocateDeviceMemory(vk::Device device, const Dispatch& dispatch,
		const vk::PhysicalDeviceMemoryProperties& properties, const vk::MemoryRequirements& requirements,
		vk::MemoryPropertyFlags required, vk::MemoryPropertyFlags preferred);

public:
	MemoryAllocation() noexcept = default;
	MemoryAllocation(const MemoryAllocation&) = delete;
	MemoryAllocation& operator=(const MemoryAllocation&) = delete;
	MemoryAllocation(MemoryAllocation&&) noexcept = default;
	MemoryAllocation& operator=(MemoryAllocation&&) noexcept = default;

	[[nodiscard]] vk::DeviceMemory get() const noexcept {
		return memory.get();
	}

	explicit operator bool() const noexcept {
		return static_cast<bool>(memory);
	}

	[[nodiscard]] MemoryAllocationInfo getInfo() const noexcept {
		return memory ? info : MemoryAllocationInfo{};
	}
};

// Allocates ordinary memory using requirements from this logical device and its physical device properties.
[[nodiscard]] MemoryAllocation allocateDeviceMemory(vk::Device device, const Dispatch& dispatch,
	const vk::PhysicalDeviceMemoryProperties& properties, const vk::MemoryRequirements& requirements,
	vk::MemoryPropertyFlags required, vk::MemoryPropertyFlags preferred = {});

}

#endif
