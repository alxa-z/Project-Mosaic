#include "vulkan/buffer.hpp"

#include <stdexcept>
#include <utility>

namespace mosaic {

Buffer::Buffer(vk::Device device, const Dispatch& dispatch, const vk::PhysicalDeviceMemoryProperties& properties,
	vk::DeviceSize nonCoherentAtomSize, vk::DeviceSize size, vk::BufferUsageFlags usage,
	vk::MemoryPropertyFlags required, vk::MemoryPropertyFlags preferred) : size(size), device(device), usage(usage) {
	if (size == 0 || !usage) {
		throw std::invalid_argument("A Vulkan buffer requires a nonzero size and usage");
	}

	const vk::BufferCreateInfo info({}, size, usage, vk::SharingMode::eExclusive);
	buffer = ownChild(device, device.createBuffer(info, nullptr, dispatch), dispatch);
	requirements = device.getBufferMemoryRequirements(buffer.get(), dispatch);
	allocation = allocateDeviceMemory(device, dispatch, properties, requirements, nonCoherentAtomSize,
		required, preferred);
	device.bindBufferMemory(buffer.get(), allocation.get(), 0, dispatch);
}

Buffer& Buffer::operator=(Buffer&& other) noexcept {
	if (this != &other) {
		buffer.reset();
		allocation = std::move(other.allocation);
		buffer = std::move(other.buffer);
		requirements = other.requirements;
		size = other.size;
		device = other.device;
		usage = other.usage;
	}

	return *this;
}

}
