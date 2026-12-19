#ifndef MOSAIC_BUFFER_HPP
#define MOSAIC_BUFFER_HPP

#include "vulkan/memory.hpp"

namespace mosaic {

// The device and dispatch must outlive the buffer. The caller retires pending GPU
// accesses before writing or releasing it.
class Buffer {
private:
	// Reverse destruction order releases the buffer before its bound memory.
	MemoryAllocation allocation;
	DeviceHandle<vk::Buffer> buffer;
	vk::MemoryRequirements requirements;
	vk::DeviceSize size{};
	vk::Device device;
	vk::BufferUsageFlags usage;

public:
	Buffer() noexcept = default;
	Buffer(vk::Device device, const Dispatch& dispatch, const vk::PhysicalDeviceMemoryProperties& properties,
		vk::DeviceSize nonCoherentAtomSize, vk::DeviceSize size, vk::BufferUsageFlags usage,
		vk::MemoryPropertyFlags required, vk::MemoryPropertyFlags preferred = {});

	Buffer(const Buffer&) = delete;
	Buffer& operator=(const Buffer&) = delete;
	Buffer(Buffer&&) noexcept = default;
	Buffer& operator=(Buffer&& other) noexcept;

	// Map the buffer's usable bytes. Write offsets are relative to the start of the buffer.
	void map() {
		allocation.map(0, size);
	}

	void write(vk::DeviceSize offset, std::span<const std::byte> data) {
		allocation.write(offset, data);
	}

	void unmap() noexcept {
		allocation.unmap();
	}

	[[nodiscard]] vk::Buffer get() const noexcept {
		return buffer.get();
	}

	explicit operator bool() const noexcept {
		return static_cast<bool>(buffer);
	}

	[[nodiscard]] vk::Device getDevice() const noexcept {
		return buffer ? device : vk::Device{};
	}

	[[nodiscard]] vk::DeviceSize getSize() const noexcept {
		return buffer ? size : 0;
	}

	[[nodiscard]] vk::BufferUsageFlags getUsage() const noexcept {
		return buffer ? usage : vk::BufferUsageFlags{};
	}

	[[nodiscard]] vk::MemoryRequirements getRequirements() const noexcept {
		return buffer ? requirements : vk::MemoryRequirements{};
	}

	[[nodiscard]] MemoryAllocationInfo getAllocationInfo() const noexcept {
		return allocation.getInfo();
	}
};

}

#endif
