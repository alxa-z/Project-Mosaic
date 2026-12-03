#include "vulkan/memory.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace mosaic {
namespace {

struct MemoryRange {
	vk::DeviceSize offset;
	vk::DeviceSize size;
};

// The input range has already been checked against the allocation.
MemoryRange alignRange(vk::DeviceSize offset, vk::DeviceSize size, vk::DeviceSize allocationSize,
	vk::DeviceSize atomSize) {
	const auto start = offset - offset % atomSize;
	const auto end = offset + size;
	const auto padding = (atomSize - end % atomSize) % atomSize;
	const auto alignedEnd = end + std::min(padding, allocationSize - end);

	return {start, alignedEnd - start};
}

}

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
	MemoryAllocationInfo info, vk::DeviceSize nonCoherentAtomSize) noexcept
	: memory(memory, freeMemory), info(info), atomSize(nonCoherentAtomSize) {}

MemoryAllocation::~MemoryAllocation() noexcept {
	unmap();
}

MemoryAllocation::MemoryAllocation(MemoryAllocation&& other) noexcept
	: memory(std::move(other.memory)), info(other.info), atomSize(other.atomSize),
	mapping(std::exchange(other.mapping, {})) {}

MemoryAllocation& MemoryAllocation::operator=(MemoryAllocation&& other) noexcept {
	if (this != &other) {
		unmap();
		memory = std::move(other.memory);
		info = other.info;
		atomSize = other.atomSize;
		mapping = std::exchange(other.mapping, {});
	}

	return *this;
}

void MemoryAllocation::map(vk::DeviceSize offset, vk::DeviceSize size) {
	using Property = vk::MemoryPropertyFlagBits;
	if (!memory || !(info.propertyFlags & Property::eHostVisible)) {
		throw std::logic_error("Mapping requires a host-visible Vulkan memory allocation");
	}
	if (mapping.data) {
		throw std::logic_error("Vulkan memory is already mapped");
	}
	if (offset >= info.size || size == 0 || (size != VK_WHOLE_SIZE && size > info.size - offset)) {
		throw std::out_of_range("Vulkan memory mapping range is outside the allocation");
	}
	if (size == VK_WHOLE_SIZE) {
		size = info.size - offset;
	}

	MemoryRange range{offset, size};
	if (!(info.propertyFlags & Property::eHostCoherent)) {
		if (!std::has_single_bit(atomSize)) {
			throw std::logic_error("Invalid Vulkan nonCoherentAtomSize");
		}
		// Include any bytes a later flush may touch, even for a partial mapping.
		range = alignRange(offset, size, info.size, atomSize);
	}

	const auto& [device, dispatch] = memory.getDeleter();
	auto* data = static_cast<std::byte*>(device.mapMemory(memory.get(), range.offset, range.size, {}, *dispatch));
	mapping = {data + (offset - range.offset), offset, size};
}

void MemoryAllocation::write(vk::DeviceSize offset, std::span<const std::byte> data) {
	if (!mapping.data) {
		throw std::logic_error("Writing requires a mapped Vulkan memory allocation");
	}
	const auto end = mapping.offset + mapping.size;
	if (offset < mapping.offset || offset > end || data.size() > end - offset) {
		throw std::out_of_range("Vulkan memory write is outside the mapped range");
	}
	if (data.empty()) return;

	std::memcpy(mapping.data + (offset - mapping.offset), data.data(), data.size());
	if (!(info.propertyFlags & vk::MemoryPropertyFlagBits::eHostCoherent)) {
		const auto range = alignRange(offset, data.size(), info.size, atomSize);
		const vk::MappedMemoryRange flush(memory.get(), range.offset, range.size);
		const auto& [device, dispatch] = memory.getDeleter();
		device.flushMappedMemoryRanges(flush, *dispatch);
	}
}

void MemoryAllocation::unmap() noexcept {
	if (mapping.data) {
		const auto& [device, dispatch] = memory.getDeleter();
		device.unmapMemory(memory.get(), *dispatch);
		mapping = {};
	}
}

MemoryAllocation allocateDeviceMemory(vk::Device device, const Dispatch& dispatch,
	const vk::PhysicalDeviceMemoryProperties& properties, const vk::MemoryRequirements& requirements,
	vk::DeviceSize nonCoherentAtomSize, vk::MemoryPropertyFlags required, vk::MemoryPropertyFlags preferred) {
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
		{requirements.size, index, properties.memoryTypes[index].propertyFlags}, nonCoherentAtomSize);
}

}
