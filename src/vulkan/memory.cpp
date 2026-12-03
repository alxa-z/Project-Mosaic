#include "vulkan/memory.hpp"

#include <bit>
#include <sstream>
#include <stdexcept>

namespace mosaic {

std::uint32_t findMemoryType(const vk::PhysicalDeviceMemoryProperties& properties,
	std::uint32_t memoryTypeBits, vk::MemoryPropertyFlags required, vk::MemoryPropertyFlags preferred) {
	auto bestIndex = properties.memoryTypeCount;
	int bestScore = -1;
	for (std::uint32_t index = 0; index < properties.memoryTypeCount; ++index) {
		if (!(memoryTypeBits & (std::uint32_t{1} << index))) continue;

		const auto flags = properties.memoryTypes[index].propertyFlags;
		if ((flags & required) != required) continue;

		const auto score = std::popcount(static_cast<vk::MemoryPropertyFlags::MaskType>(flags & preferred));
		if (score > bestScore) {
			bestIndex = index;
			bestScore = score;
		}
	}
	if (bestIndex == properties.memoryTypeCount) {
		std::ostringstream message;
		message << "No compatible Vulkan memory type (memoryTypeBits=0x" << std::hex << memoryTypeBits
			<< ", required=" << vk::to_string(required) << ", preferred=" << vk::to_string(preferred) << ')';
		throw std::runtime_error(message.str());
	}
	return bestIndex;
}

MemoryAllocation::MemoryAllocation(vk::DeviceMemory memory, DeviceMemoryFree freeMemory,
	MemoryAllocationInfo info) noexcept : memory(memory, freeMemory), info(info) {}

MemoryAllocation allocateDeviceMemory(vk::Device device, const Dispatch& dispatch,
	const vk::PhysicalDeviceMemoryProperties& properties, const vk::MemoryRequirements& requirements,
	vk::MemoryPropertyFlags required, vk::MemoryPropertyFlags preferred) {
	// These types require opt-in device features outside the ordinary allocation path.
	using Property = vk::MemoryPropertyFlagBits;
	constexpr auto featureFlags = Property::eProtected | Property::eDeviceCoherentAMD;
	auto memoryTypeBits = requirements.memoryTypeBits;
	for (std::uint32_t index = 0; index < properties.memoryTypeCount; ++index) {
		const auto& type = properties.memoryTypes[index];
		const auto heapFlags = properties.memoryHeaps[type.heapIndex].flags;
		if ((type.propertyFlags & featureFlags) || (heapFlags & vk::MemoryHeapFlagBits::eTileMemoryQCOM)) {
			memoryTypeBits &= ~(std::uint32_t{1} << index);
		}
	}

	const auto index = findMemoryType(properties, memoryTypeBits, required, preferred);
	const vk::MemoryAllocateInfo allocateInfo(requirements.size, index);
	const auto memory = device.allocateMemory(allocateInfo, nullptr, dispatch);
	return MemoryAllocation(memory, {device, &dispatch},
		{requirements.size, index, properties.memoryTypes[index].propertyFlags});
}

}
