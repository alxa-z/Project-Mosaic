#include "vulkan/BufferTransfer.h"

#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>

namespace mosaic {
namespace {

void validateCopy(vk::Device device, const Buffer& source, const Buffer& destination,
	const vk::BufferCopy& region) {
	using Usage = vk::BufferUsageFlagBits;
	if (!source || !destination) {
		throw std::invalid_argument("Buffer copy requires two valid buffer handles");
	}
	if (!device || source.getDevice() != device || destination.getDevice() != device) {
		throw std::invalid_argument("Both buffers must belong to the transfer device");
	}
	if (!(source.getUsage() & Usage::eTransferSrc) || !(destination.getUsage() & Usage::eTransferDst)) {
		throw std::invalid_argument("Buffer copy requires transfer source and destination usage");
	}
	if (region.size == 0) {
		throw std::invalid_argument("Buffer copy requires a nonzero size");
	}
	// Compare against the remaining sizes before forming any end offsets.
	if (region.srcOffset > source.getSize() || region.size > source.getSize() - region.srcOffset ||
		region.dstOffset > destination.getSize() || region.size > destination.getSize() - region.dstOffset) {
		throw std::out_of_range("Buffer copy region exceeds a buffer's size");
	}
	// Each Buffer owns a distinct allocation, so only identical handles can alias.
	if (source.get() == destination.get() &&
		region.srcOffset < region.dstOffset + region.size && region.dstOffset < region.srcOffset + region.size) {
		throw std::invalid_argument("Overlapping buffer copy regions are unsupported");
	}
}

void recoverTransfer(vk::Queue queue, const Dispatch& dispatch, const char* operation, vk::Result failure) {
	// Inspect the raw result before any exception can unwind the submission owners.
	const auto idle = static_cast<vk::Result>(dispatch.vkQueueWaitIdle(static_cast<VkQueue>(queue)));
	if (idle == vk::Result::eSuccess) return;
	if (idle == vk::Result::eErrorDeviceLost) {
		throw vk::DeviceLostError(std::string(operation) + " failed: " + vk::to_string(failure) +
			". Device lost during queue idle recovery");
	}

	// Completion is still uncertain. Exit without running any Vulkan destructors.
	std::fprintf(stderr, "Fatal Vulkan transfer error: %s returned %d, queue idle recovery returned %d\n",
		operation, static_cast<int>(failure), static_cast<int>(idle));
	std::fflush(stderr);
	std::_Exit(EXIT_FAILURE);
}

void waitForTransfer(vk::Device device, const Dispatch& dispatch, vk::Queue queue, vk::Fence fence) {
	constexpr auto timeout = std::numeric_limits<std::uint64_t>::max();
	const auto firstResult = device.waitForFences(1, &fence, VK_TRUE, timeout, dispatch);
	if (firstResult == vk::Result::eSuccess) return;

	auto result = firstResult;
	// Allow one bounded retry for resource exhaustion or timeout before draining the queue.
	if (result == vk::Result::eTimeout || result == vk::Result::eErrorOutOfHostMemory ||
		result == vk::Result::eErrorOutOfDeviceMemory) {
		constexpr std::uint64_t retryTimeoutNs = 100'000'000;
		result = device.waitForFences(1, &fence, VK_TRUE, retryTimeoutNs, dispatch);
	}
	if (result == vk::Result::eErrorDeviceLost) {
		vk::detail::resultCheck(result, "Buffer transfer fence wait");
	}
	if (result != vk::Result::eSuccess) {
		recoverTransfer(queue, dispatch, "Buffer transfer fence wait", firstResult);
	}
	if (firstResult == vk::Result::eTimeout) {
		throw std::runtime_error("Buffer transfer fence wait timed out");
	}
	vk::detail::resultCheck(firstResult, "Buffer transfer fence wait");
}

}

void copyBuffer(vk::Device device, const Dispatch& dispatch, vk::Queue queue, std::uint32_t queueFamily,
	const Buffer& source, const Buffer& destination, const vk::BufferCopy& region,
	vk::PipelineStageFlags destinationStage, vk::AccessFlags destinationAccess) {
	validateCopy(device, source, destination, region);
	if (!queue || !destinationStage) {
		throw std::invalid_argument("Buffer copy requires a queue and destination stage");
	}

	const vk::CommandPoolCreateInfo poolInfo(vk::CommandPoolCreateFlagBits::eTransient, queueFamily);
	const auto pool = ownChild(device, device.createCommandPool(poolInfo, nullptr, dispatch), dispatch);
	const auto fence = ownChild(device, device.createFence({}, nullptr, dispatch), dispatch);
	const vk::CommandBufferAllocateInfo allocation(pool.get(), vk::CommandBufferLevel::ePrimary, 1);
	// Destroying the pool also frees its temporary command buffer.
	const auto command = device.allocateCommandBuffers(allocation, dispatch).front();
	const vk::CommandBufferBeginInfo begin(vk::CommandBufferUsageFlagBits::eOneTimeSubmit);
	command.begin(begin, dispatch);
	command.copyBuffer(source.get(), destination.get(), region, dispatch);

	const vk::BufferMemoryBarrier barrier(
		vk::AccessFlagBits::eTransferWrite,
		destinationAccess,
		VK_QUEUE_FAMILY_IGNORED,
		VK_QUEUE_FAMILY_IGNORED,
		destination.get(),
		region.dstOffset,
		region.size
	);

	command.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, destinationStage, {}, {}, barrier, {}, dispatch);
	command.end(dispatch);

	vk::SubmitInfo submit;
	submit.setCommandBuffers(command);
	const auto result = queue.submit(1, &submit, fence.get(), dispatch);
	if (result == vk::Result::eSuccess) {
		waitForTransfer(device, dispatch, queue, fence.get());
		return;
	}
	// Submit OOM leaves referenced state unchanged. A lost device may leave this submission pending.
	if (result != vk::Result::eErrorOutOfHostMemory && result != vk::Result::eErrorOutOfDeviceMemory) {
		recoverTransfer(queue, dispatch, "Buffer transfer submit", result);
	}
	vk::detail::resultCheck(result, "Buffer transfer submit");
}

Buffer uploadVertexBuffer(vk::Device device, const Dispatch& dispatch, vk::Queue queue, std::uint32_t queueFamily,
	const vk::PhysicalDeviceMemoryProperties& properties, vk::DeviceSize nonCoherentAtomSize,
	std::span<const std::byte> data) {
	using Property = vk::MemoryPropertyFlagBits;
	using Usage = vk::BufferUsageFlagBits;
	const auto size = data.size();
	Buffer staging(
		device,
		dispatch,
		properties,
		nonCoherentAtomSize,
		size,
		Usage::eTransferSrc,
		Property::eHostVisible,
		Property::eHostCoherent
	);

	staging.map();
	staging.write(0, data);
	staging.unmap();

	Buffer destination(
		device,
		dispatch,
		properties,
		nonCoherentAtomSize,
		size,
		Usage::eTransferDst | Usage::eVertexBuffer,
		Property::eDeviceLocal
	);

	copyBuffer(
		device,
		dispatch,
		queue,
		queueFamily,
		staging,
		destination,
		vk::BufferCopy(0, 0, size),
		vk::PipelineStageFlagBits::eVertexInput,
		vk::AccessFlagBits::eVertexAttributeRead
	);

	return destination;
}

}
