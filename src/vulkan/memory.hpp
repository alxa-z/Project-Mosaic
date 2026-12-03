#ifndef MOSAIC_MEMORY_HPP
#define MOSAIC_MEMORY_HPP

#include "vulkan/Handles.h"

#include <cstddef>
#include <cstdint>
#include <span>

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
	struct Mapping {
		std::byte* data{};
		vk::DeviceSize offset{};
		vk::DeviceSize size{};
	};

	OwnedHandle<vk::DeviceMemory, DeviceMemoryFree> memory;
	MemoryAllocationInfo info;
	vk::DeviceSize atomSize{};
	Mapping mapping;

	MemoryAllocation(vk::DeviceMemory memory, DeviceMemoryFree freeMemory, MemoryAllocationInfo info,
		vk::DeviceSize nonCoherentAtomSize) noexcept;

	friend MemoryAllocation allocateDeviceMemory(vk::Device device, const Dispatch& dispatch,
		const vk::PhysicalDeviceMemoryProperties& properties, const vk::MemoryRequirements& requirements,
		vk::DeviceSize nonCoherentAtomSize, vk::MemoryPropertyFlags required, vk::MemoryPropertyFlags preferred);

public:
	MemoryAllocation() noexcept = default;
	~MemoryAllocation() noexcept;
	MemoryAllocation(const MemoryAllocation&) = delete;
	MemoryAllocation& operator=(const MemoryAllocation&) = delete;
	MemoryAllocation(MemoryAllocation&& other) noexcept;
	MemoryAllocation& operator=(MemoryAllocation&& other) noexcept;

	// Offsets are relative to the allocation. The caller synchronizes host and GPU access,
	// including neighboring bytes in any non-coherent atoms touched by a write.
	void map(vk::DeviceSize offset = 0, vk::DeviceSize size = VK_WHOLE_SIZE);
	void write(vk::DeviceSize offset, std::span<const std::byte> data);
	void unmap() noexcept;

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
	vk::DeviceSize nonCoherentAtomSize, vk::MemoryPropertyFlags required, vk::MemoryPropertyFlags preferred = {});

}

#endif
