#ifndef MOSAIC_BUFFERTRANSFER_H
#define MOSAIC_BUFFERTRANSFER_H

#include "vulkan/buffer.hpp"

namespace mosaic {

// Use a graphics queue from device and its family. The caller serializes queue access,
// orders earlier accesses to these ranges, and supplies the scope of the next consumer.
// The buffers must be usable on that queue family. Returns after the transfer completes.
void copyBuffer(vk::Device device, const Dispatch& dispatch, vk::Queue queue, std::uint32_t queueFamily,
	const Buffer& source, const Buffer& destination, const vk::BufferCopy& region,
	vk::PipelineStageFlags destinationStage, vk::AccessFlags destinationAccess);

// Uses the same queue and synchronization contract as copyBuffer. The next consumer
// is vertex input on that queue.
[[nodiscard]] Buffer uploadVertexBuffer(vk::Device device, const Dispatch& dispatch, vk::Queue queue,
	std::uint32_t queueFamily, const vk::PhysicalDeviceMemoryProperties& properties,
	vk::DeviceSize nonCoherentAtomSize, std::span<const std::byte> data);

}

#endif
