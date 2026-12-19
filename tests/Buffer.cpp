#include "vulkan/BufferTransfer.h"
#include "vulkan/Vertex.h"

#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

using mosaic::Buffer;
using mosaic::Vertex;
using Property = vk::MemoryPropertyFlagBits;

static_assert(!std::is_copy_constructible_v<Buffer>);
static_assert(!std::is_copy_assignable_v<Buffer>);
static_assert(std::is_nothrow_move_constructible_v<Buffer>);
static_assert(std::is_nothrow_move_assignable_v<Buffer>);
static_assert(std::is_nothrow_destructible_v<Buffer>);
static_assert(std::is_standard_layout_v<Vertex> && std::is_trivially_copyable_v<Vertex>);
static_assert(sizeof(float) == 4 && sizeof(Vertex) == 5 * sizeof(float));
static_assert(offsetof(Vertex, position) == 0 && offsetof(Vertex, color) == 2 * sizeof(float));

constexpr vk::DeviceSize atomSize = 64;
constexpr vk::DeviceSize allocationSize = 130;
constexpr vk::DeviceSize bufferSize = 115;
constexpr auto usage = vk::BufferUsageFlagBits::eVertexBuffer;
constexpr std::array bytes{std::byte{11}, std::byte{22}, std::byte{33}};

void check(bool condition, const char* message) {
	if (!condition) {
		throw std::runtime_error(message);
	}
}

template<class Error, class Operation>
void expectFailure(Operation operation, const char* message) {
	try {
		operation();
	}
	catch (const Error&) {
		return;
	}
	throw std::runtime_error(message);
}

struct MockDevice {
	std::array<char, 64> calls{};
	std::size_t callCount{};
	std::array<std::byte, allocationSize> memory{};
	VkDeviceSize createdSize{};
	VkBufferUsageFlags createdUsage{};
	VkDeviceSize bindOffset{};
	VkDeviceSize mapOffset{};
	VkDeviceSize mapSize{};
	VkMappedMemoryRange flushRange{};
	char failAt{};
	VkResult failureResult{VK_ERROR_OUT_OF_DEVICE_MEMORY};
	VkBufferUsageFlags firstUsage{};
	VkCommandPoolCreateFlags poolFlags{};
	std::uint32_t queueFamily{};
	VkCommandBufferAllocateInfo commandAllocation{};
	VkCommandBufferUsageFlags beginFlags{};
	VkBuffer source{};
	VkBuffer destination{};
	VkBufferCopy region{};
	VkPipelineStageFlags sourceStage{};
	VkPipelineStageFlags destinationStage{};
	VkBufferMemoryBarrier barrier{};
	VkFence submittedFence{};
	VkFence waitedFence{};
	VkResult firstWait{VK_SUCCESS};
	VkResult nextWait{VK_SUCCESS};
	VkResult idleResult{VK_SUCCESS};
	int traceFd{-1};
	bool waitStarted{};
	std::uint64_t waitTimeout{};

	static MockDevice& from(VkDevice device) noexcept {
		return *reinterpret_cast<MockDevice*>(device);
	}

	template<class Handle>
	Handle handle(std::size_t offset = 0) noexcept {
		const auto value = reinterpret_cast<std::uintptr_t>(this) + offset;
		if constexpr (std::is_pointer_v<Handle>) {
			return reinterpret_cast<Handle>(value);
		}
		else {
			return static_cast<Handle>(value);
		}
	}

	VkResult record(char call) noexcept {
		if (traceFd != -1 && write(traceFd, &call, 1) != 1) std::_Exit(125);
		calls.at(callCount++) = call;

		return failAt == call ? failureResult : VK_SUCCESS;
	}

	void expect(std::string_view expected) const {
		check(std::string_view(calls.data(), callCount) == expected, "Unexpected Vulkan calls or lifetime order");
	}

	static VKAPI_ATTR VkResult VKAPI_CALL createBuffer(VkDevice device, const VkBufferCreateInfo* info,
		const VkAllocationCallbacks*, VkBuffer* buffer) noexcept {
		auto& mock = from(device);
		mock.createdSize = info->size;
		mock.createdUsage = info->usage;
		if (mock.callCount == 0) mock.firstUsage = info->usage;
		*buffer = mock.handle<VkBuffer>(mock.callCount);

		return mock.record('C');
	}

	static VKAPI_ATTR void VKAPI_CALL getRequirements(VkDevice device, VkBuffer,
		VkMemoryRequirements* requirements) noexcept {
		from(device).record('R');
		*requirements = {allocationSize, atomSize, 1};
	}

	static VKAPI_ATTR VkResult VKAPI_CALL allocate(VkDevice device, const VkMemoryAllocateInfo*,
		const VkAllocationCallbacks*, VkDeviceMemory* memory) noexcept {
		auto& mock = from(device);
		*memory = mock.handle<VkDeviceMemory>();

		return mock.record('A');
	}

	static VKAPI_ATTR VkResult VKAPI_CALL bind(VkDevice device, VkBuffer, VkDeviceMemory, VkDeviceSize offset) noexcept {
		from(device).bindOffset = offset;

		return from(device).record('B');
	}

	static VKAPI_ATTR void VKAPI_CALL destroy(VkDevice device, VkBuffer, const VkAllocationCallbacks*) noexcept {
		from(device).record('D');
	}

	static VKAPI_ATTR void VKAPI_CALL free(VkDevice device, VkDeviceMemory, const VkAllocationCallbacks*) noexcept {
		from(device).record('F');
	}

	static VKAPI_ATTR VkResult VKAPI_CALL map(VkDevice device, VkDeviceMemory, VkDeviceSize offset, VkDeviceSize size,
		VkMemoryMapFlags, void** data) noexcept {
		auto& mock = from(device);
		mock.mapOffset = offset;
		mock.mapSize = size;
		*data = mock.memory.data() + offset;

		return mock.record('M');
	}

	static VKAPI_ATTR VkResult VKAPI_CALL flush(VkDevice device, std::uint32_t, const VkMappedMemoryRange* range) noexcept {
		from(device).flushRange = *range;

		return from(device).record('W');
	}

	static VKAPI_ATTR void VKAPI_CALL unmap(VkDevice device, VkDeviceMemory) noexcept {
		from(device).record('U');
	}

	static VKAPI_ATTR VkResult VKAPI_CALL createPool(VkDevice device, const VkCommandPoolCreateInfo* info,
		const VkAllocationCallbacks*, VkCommandPool* pool) noexcept {
		auto& mock = from(device);
		mock.poolFlags = info->flags;
		mock.queueFamily = info->queueFamilyIndex;
		*pool = mock.handle<VkCommandPool>();

		return mock.record('P');
	}

	static VKAPI_ATTR void VKAPI_CALL destroyPool(VkDevice device, VkCommandPool, const VkAllocationCallbacks*) noexcept {
		from(device).record('p');
	}

	static VKAPI_ATTR VkResult VKAPI_CALL createFence(VkDevice device, const VkFenceCreateInfo*,
		const VkAllocationCallbacks*, VkFence* fence) noexcept {
		auto& mock = from(device);
		*fence = mock.handle<VkFence>();

		return mock.record('G');
	}

	static VKAPI_ATTR void VKAPI_CALL destroyFence(VkDevice device, VkFence, const VkAllocationCallbacks*) noexcept {
		from(device).record('g');
	}

	static VKAPI_ATTR VkResult VKAPI_CALL allocateCommands(VkDevice device, const VkCommandBufferAllocateInfo* info,
		VkCommandBuffer* command) noexcept {
		auto& mock = from(device);
		mock.commandAllocation = *info;
		*command = mock.handle<VkCommandBuffer>();

		return mock.record('L');
	}

	static VKAPI_ATTR VkResult VKAPI_CALL begin(VkCommandBuffer command, const VkCommandBufferBeginInfo* info) noexcept {
		auto& mock = from(reinterpret_cast<VkDevice>(command));
		mock.beginFlags = info->flags;

		return mock.record('S');
	}

	static VKAPI_ATTR void VKAPI_CALL copy(VkCommandBuffer command, VkBuffer source, VkBuffer destination,
		std::uint32_t count, const VkBufferCopy* regions) noexcept {
		auto& mock = from(reinterpret_cast<VkDevice>(command));
		mock.source = source;
		mock.destination = destination;
		if (count == 1) mock.region = *regions;
		mock.record('Y');
	}

	static VKAPI_ATTR void VKAPI_CALL pipelineBarrier(VkCommandBuffer command, VkPipelineStageFlags source,
		VkPipelineStageFlags destination, VkDependencyFlags, std::uint32_t, const VkMemoryBarrier*,
		std::uint32_t count, const VkBufferMemoryBarrier* barriers, std::uint32_t,
		const VkImageMemoryBarrier*) noexcept {
		auto& mock = from(reinterpret_cast<VkDevice>(command));
		mock.sourceStage = source;
		mock.destinationStage = destination;
		if (count == 1) mock.barrier = *barriers;
		mock.record('H');
	}

	static VKAPI_ATTR VkResult VKAPI_CALL end(VkCommandBuffer command) noexcept {
		return from(reinterpret_cast<VkDevice>(command)).record('E');
	}

	static VKAPI_ATTR VkResult VKAPI_CALL submit(VkQueue queue, std::uint32_t count,
		const VkSubmitInfo* info, VkFence fence) noexcept {
		auto& mock = from(reinterpret_cast<VkDevice>(queue));
		if (count == 1 && info->commandBufferCount == 1 && *info->pCommandBuffers == mock.handle<VkCommandBuffer>()) {
			mock.submittedFence = fence;
		}

		return mock.record('Q');
	}

	static VKAPI_ATTR VkResult VKAPI_CALL wait(VkDevice device, std::uint32_t count, const VkFence* fences,
		VkBool32 waitAll, std::uint64_t timeout) noexcept {
		auto& mock = from(device);
		if (count == 1 && waitAll) mock.waitedFence = *fences;
		mock.waitTimeout = timeout;
		mock.record('T');

		return std::exchange(mock.waitStarted, true) ? mock.nextWait : mock.firstWait;
	}
	static VKAPI_ATTR VkResult VKAPI_CALL waitIdle(VkQueue queue) noexcept {
		auto& mock = from(reinterpret_cast<VkDevice>(queue));
		mock.record('I');

		return mock.idleResult;
	}
};

mosaic::Dispatch mockDispatch() {
	mosaic::Dispatch dispatch;
	dispatch.vkCreateBuffer = &MockDevice::createBuffer;
	dispatch.vkGetBufferMemoryRequirements = &MockDevice::getRequirements;
	dispatch.vkAllocateMemory = &MockDevice::allocate;
	dispatch.vkBindBufferMemory = &MockDevice::bind;
	dispatch.vkDestroyBuffer = &MockDevice::destroy;
	dispatch.vkFreeMemory = &MockDevice::free;
	dispatch.vkMapMemory = &MockDevice::map;
	dispatch.vkFlushMappedMemoryRanges = &MockDevice::flush;
	dispatch.vkUnmapMemory = &MockDevice::unmap;
	dispatch.vkCreateCommandPool = &MockDevice::createPool;
	dispatch.vkDestroyCommandPool = &MockDevice::destroyPool;
	dispatch.vkCreateFence = &MockDevice::createFence;
	dispatch.vkDestroyFence = &MockDevice::destroyFence;
	dispatch.vkAllocateCommandBuffers = &MockDevice::allocateCommands;
	dispatch.vkBeginCommandBuffer = &MockDevice::begin;
	dispatch.vkCmdCopyBuffer = &MockDevice::copy;
	dispatch.vkCmdPipelineBarrier = &MockDevice::pipelineBarrier;
	dispatch.vkEndCommandBuffer = &MockDevice::end;
	dispatch.vkQueueSubmit = &MockDevice::submit;
	dispatch.vkWaitForFences = &MockDevice::wait;
	dispatch.vkQueueWaitIdle = &MockDevice::waitIdle;

	return dispatch;
}

vk::PhysicalDeviceMemoryProperties memoryProperties(vk::MemoryPropertyFlags flags) {
	vk::PhysicalDeviceMemoryProperties properties;
	properties.memoryHeapCount = 1;
	properties.memoryTypeCount = 1;
	properties.memoryTypes[0] = vk::MemoryType(flags, 0);

	return properties;
}

Buffer makeBuffer(MockDevice& mock, const mosaic::Dispatch& dispatch, vk::MemoryPropertyFlags flags) {
	return Buffer(vk::Device(mock.handle<VkDevice>()), dispatch, memoryProperties(flags),
		atomSize, bufferSize, usage, Property::eHostVisible, Property::eHostCoherent);
}

void testMovesAndCoherentWrites() {
	const auto dispatch = mockDispatch();
	MockDevice first;
	MockDevice second;
	constexpr auto coherent = Property::eHostVisible | Property::eHostCoherent;
	{
		auto original = makeBuffer(first, dispatch, coherent);
		check(first.createdSize == bufferSize && first.createdUsage == static_cast<VkBufferUsageFlags>(usage) &&
			first.bindOffset == 0, "Incorrect buffer creation or binding parameters");
		check(original.getRequirements().size == allocationSize && original.getRequirements().alignment == atomSize &&
			original.getAllocationInfo().propertyFlags == coherent, "Incorrect buffer allocation metadata");
		expectFailure<std::logic_error>([&] { original.write(0, bytes); }, "Unmapped write was accepted");
		original.map();
		check(first.mapOffset == 0 && first.mapSize == bufferSize, "Coherent buffer mapped the wrong range");
		expectFailure<std::logic_error>([&] { original.map(); }, "Duplicate mapping was accepted");
		expectFailure<std::out_of_range>([&] { original.write(bufferSize - 2, bytes); },
			"Write into allocation padding was accepted");
		expectFailure<std::out_of_range>([&] { original.write(VK_WHOLE_SIZE, bytes); },
			"Overflowing write was accepted");

		const auto handle = original.get();
		Buffer moved(std::move(original));
		check(!original && !original.get() && original.getAllocationInfo().size == 0 &&
			original.getRequirements().size == 0 && !original.getDevice() && !original.getUsage() &&
			original.getSize() == 0 && moved.get() == handle, "Incorrect move construction");
		original.unmap();
		expectFailure<std::logic_error>([&] { original.map(); }, "A moved-from buffer was mapped");

		auto replacement = makeBuffer(second, dispatch, coherent);
		replacement.map();
		replacement = std::move(moved);
		check(!moved && replacement.get() == handle && replacement.getDevice() == vk::Device(first.handle<VkDevice>()) &&
			replacement.getUsage() == usage && replacement.getSize() == bufferSize, "Incorrect move assignment");
		second.expect("CRABMDUF");
		replacement.write(bufferSize, {});
		replacement.write(bufferSize - bytes.size(), bytes);
		check(first.memory[112] == bytes[0] && first.memory[114] == bytes[2] && first.memory[115] == std::byte{},
			"Coherent write misplaced bytes");
		first.expect("CRABM");
		replacement.unmap();
		replacement.unmap();
	}
	first.expect("CRABMUDF");
	second.expect("CRABMDUF");
}

void testNonCoherentRanges() {
	const auto dispatch = mockDispatch();
	MockDevice mock;
	const auto properties = memoryProperties(Property::eHostVisible);
	const vk::Device device(mock.handle<VkDevice>());
	const vk::MemoryRequirements requirements(allocationSize, atomSize, 1);
	{
		auto allocation = mosaic::allocateDeviceMemory(device, dispatch, properties, requirements, atomSize,
			Property::eHostVisible);
		expectFailure<std::out_of_range>([&] { allocation.map(allocationSize); }, "End offset was accepted");
		expectFailure<std::out_of_range>([&] { allocation.map(2, 0); }, "Empty mapping was accepted");
		expectFailure<std::out_of_range>([&] { allocation.map(3, allocationSize); }, "Oversized mapping was accepted");
		mock.expect("A");

		allocation.map(62, 10);
		check(mock.mapOffset == 0 && mock.mapSize == 128, "Mapping did not cover both atoms");
		expectFailure<std::out_of_range>([&] { allocation.write(61, bytes); }, "Write before mapped range was accepted");
		expectFailure<std::out_of_range>([&] { allocation.write(70, bytes); }, "Write after mapped range was accepted");
		allocation.write(64, bytes);
		check(mock.memory[64] == bytes[0] && mock.flushRange.offset == 64 && mock.flushRange.size == 64,
			"Flush did not cover the single written atom");
		allocation.write(63, bytes);
		check(mock.memory[63] == bytes[0] && mock.memory[65] == bytes[2] && mock.flushRange.offset == 0 &&
			mock.flushRange.size == 128, "Flush did not cover the write crossing an atom boundary");
		allocation.unmap();

		allocation.map(125);
		check(mock.mapOffset == 64 && mock.mapSize == 66, "Tail mapping exceeded the allocation");
		allocation.write(allocationSize - bytes.size(), bytes);
		check(mock.memory.back() == bytes.back() && mock.flushRange.offset == 64 && mock.flushRange.size == 66,
			"Tail flush did not end exactly at the allocation boundary");
	}
	mock.expect("AMWWUMWUF");

	MockDevice invisible;
	const vk::Device invisibleDevice(invisible.handle<VkDevice>());
	auto local = mosaic::allocateDeviceMemory(invisibleDevice, dispatch, memoryProperties(Property::eDeviceLocal),
		requirements, atomSize, Property::eDeviceLocal);
	expectFailure<std::logic_error>([&] { local.map(); }, "Non-host-visible memory was mapped");
	invisible.expect("A");
}

void testFailures() {
	const auto dispatch = mockDispatch();
	for (const auto [operation, expected] : {
		std::pair{'C', "C"}, std::pair{'A', "CRAD"}, std::pair{'B', "CRABDF"}
	}) {
		MockDevice mock;
		mock.failAt = operation;
		expectFailure<vk::OutOfDeviceMemoryError>([&] { (void)makeBuffer(mock, dispatch, Property::eHostVisible); },
			"Buffer initialization failure did not propagate");
		mock.expect(expected);
	}

	MockDevice incompatible;
	expectFailure<std::runtime_error>([&] { (void)makeBuffer(incompatible, dispatch, Property::eDeviceLocal); },
		"Incompatible memory type was accepted");
	incompatible.expect("CRD");

	MockDevice mock;
	{
		auto buffer = makeBuffer(mock, dispatch, Property::eHostVisible);
		mock.failAt = 'M';
		expectFailure<vk::OutOfDeviceMemoryError>([&] { buffer.map(); }, "Vulkan mapping failure did not propagate");
		buffer.unmap();
		mock.expect("CRABM");
		mock.failAt = 'W';
		buffer.map();
		expectFailure<vk::OutOfDeviceMemoryError>([&] { buffer.write(0, bytes); }, "Vulkan flush failure did not propagate");
	}
	mock.expect("CRABMMWDUF");
}

void testCopyValidation() {
	using Usage = vk::BufferUsageFlagBits;
	const auto dispatch = mockDispatch();
	MockDevice mock;
	MockDevice other;
	const vk::Device device(mock.handle<VkDevice>());
	const vk::Queue queue(mock.handle<VkQueue>());
	const auto properties = memoryProperties(Property::eDeviceLocal);
	const Buffer source(device, dispatch, properties, atomSize, bufferSize, Usage::eTransferSrc, Property::eDeviceLocal);
	const Buffer destination(device, dispatch, properties, atomSize, bufferSize,
		Usage::eTransferDst | Usage::eTransferSrc, Property::eDeviceLocal);
	const Buffer vertexOnly(device, dispatch, properties, atomSize, bufferSize,
		Usage::eVertexBuffer, Property::eDeviceLocal);
	const Buffer foreign(vk::Device(other.handle<VkDevice>()), dispatch, properties, atomSize, bufferSize,
		Usage::eTransferDst | Usage::eTransferSrc, Property::eDeviceLocal);
	const Buffer empty;
	const auto copy = [&](const Buffer& from, const Buffer& to, const vk::BufferCopy& region) {
		mosaic::copyBuffer(device, dispatch, queue, 3, from, to, region,
			vk::PipelineStageFlagBits::eTransfer, vk::AccessFlagBits::eTransferRead);
	};

	const vk::BufferCopy valid(0, 0, 1);
	expectFailure<std::invalid_argument>([&] { copy(empty, destination, valid); }, "Accepted null source");
	expectFailure<std::invalid_argument>([&] { copy(source, empty, valid); }, "Accepted null destination");
	expectFailure<std::invalid_argument>([&] { copy(foreign, destination, valid); }, "Accepted foreign source");
	expectFailure<std::invalid_argument>([&] { copy(source, foreign, valid); }, "Accepted foreign destination");
	expectFailure<std::invalid_argument>([&] { copy(vertexOnly, destination, valid); }, "Accepted missing source usage");
	expectFailure<std::invalid_argument>([&] { copy(source, vertexOnly, valid); }, "Accepted missing destination usage");
	expectFailure<std::invalid_argument>([&] { copy(source, destination, {0, 0, 0}); }, "Accepted empty region");
	expectFailure<std::invalid_argument>([&] { copy(destination, destination, {4, 5, 4}); }, "Accepted overlap");
	constexpr auto maximum = std::numeric_limits<vk::DeviceSize>::max();
	for (const auto& region : {vk::BufferCopy(bufferSize, 0, 1), vk::BufferCopy(0, bufferSize - 1, 2),
		vk::BufferCopy(maximum, 0, 2), vk::BufferCopy(0, maximum, 2), vk::BufferCopy(1, 1, maximum)}) {
		expectFailure<std::out_of_range>([&] { copy(source, destination, region); }, "Accepted invalid bounds");
	}
	mock.expect("CRABCRABCRAB");

	copy(destination, destination, {bufferSize - 8, bufferSize - 4, 4});
	mock.expect("CRABCRABCRABPGLSYHEQTgp");
	check(mock.region.srcOffset == bufferSize - 8 && mock.region.dstOffset == bufferSize - 4 && mock.region.size == 4 &&
		mock.barrier.offset == bufferSize - 4 && mock.barrier.size == 4, "Copy or barrier did not preserve the region");
}

Buffer upload(MockDevice& mock, const mosaic::Dispatch& dispatch, vk::MemoryPropertyFlags flags) {
	return mosaic::uploadVertexBuffer(vk::Device(mock.handle<VkDevice>()), dispatch, vk::Queue(mock.handle<VkQueue>()),
		3, memoryProperties(Property::eDeviceLocal | Property::eHostVisible | flags), atomSize, bytes);
}

void testVertexUpload() {
	const auto dispatch = mockDispatch();
	for (const bool coherent : {true, false}) {
		MockDevice mock;
		{
			const auto destination = upload(mock, dispatch, coherent ? Property::eHostCoherent : Property{});
			mock.expect(coherent ? "CRABMUCRABPGLSYHEQTgpDF" : "CRABMWUCRABPGLSYHEQTgpDF");
			check(mock.firstUsage == VK_BUFFER_USAGE_TRANSFER_SRC_BIT &&
				mock.createdUsage == (VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) &&
				(destination.getAllocationInfo().propertyFlags & Property::eDeviceLocal), "Unexpected upload buffers");
			check(mock.memory[0] == bytes[0] && mock.memory[1] == bytes[1] && mock.memory[2] == bytes[2],
				"Staging data was not written");
			if (!coherent) {
				check(mock.flushRange.offset == 0 && mock.flushRange.size == atomSize, "Incorrect staging flush");
			}
			check(mock.poolFlags == VK_COMMAND_POOL_CREATE_TRANSIENT_BIT && mock.queueFamily == 3 &&
				mock.commandAllocation.commandPool == mock.handle<VkCommandPool>() &&
				mock.commandAllocation.level == VK_COMMAND_BUFFER_LEVEL_PRIMARY &&
				mock.commandAllocation.commandBufferCount == 1 &&
				mock.beginFlags == VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, "Incorrect command setup");
			check(mock.source == mock.handle<VkBuffer>() && mock.destination == static_cast<VkBuffer>(destination.get()) &&
				mock.source != mock.destination && mock.region.srcOffset == 0 && mock.region.dstOffset == 0 &&
				mock.region.size == bytes.size(), "Incorrect vertex copy");
			check(mock.sourceStage == VK_PIPELINE_STAGE_TRANSFER_BIT &&
				mock.destinationStage == VK_PIPELINE_STAGE_VERTEX_INPUT_BIT &&
				mock.barrier.srcAccessMask == VK_ACCESS_TRANSFER_WRITE_BIT &&
				mock.barrier.dstAccessMask == VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT &&
				mock.barrier.srcQueueFamilyIndex == VK_QUEUE_FAMILY_IGNORED &&
				mock.barrier.dstQueueFamilyIndex == VK_QUEUE_FAMILY_IGNORED && mock.barrier.buffer == mock.destination &&
				mock.barrier.offset == 0 && mock.barrier.size == bytes.size(), "Incorrect vertex memory dependency");
			check(mock.submittedFence && mock.submittedFence == mock.waitedFence &&
				mock.waitTimeout == std::numeric_limits<std::uint64_t>::max(), "Incorrect submission fence wait");
		}
		mock.expect(coherent ? "CRABMUCRABPGLSYHEQTgpDFDF" : "CRABMWUCRABPGLSYHEQTgpDFDF");
	}
}

void testTransferFailures() {
	const auto dispatch = mockDispatch();
	for (const auto [operation, expected] : {
		std::pair{'W', "CRABMWDUF"},
		std::pair{'P', "CRABMWUCRABPDFDF"},
		std::pair{'G', "CRABMWUCRABPGpDFDF"},
		std::pair{'L', "CRABMWUCRABPGLgpDFDF"},
		std::pair{'S', "CRABMWUCRABPGLSgpDFDF"},
		std::pair{'E', "CRABMWUCRABPGLSYHEgpDFDF"},
		std::pair{'Q', "CRABMWUCRABPGLSYHEQgpDFDF"}
	}) {
		MockDevice mock;
		mock.failAt = operation;
		expectFailure<vk::OutOfDeviceMemoryError>([&] { (void)upload(mock, dispatch, {}); },
			"Transfer setup or submission failure did not propagate");
		mock.expect(expected);
	}

	MockDevice submitOutOfHostMemory;
	submitOutOfHostMemory.failAt = 'Q';
	submitOutOfHostMemory.failureResult = VK_ERROR_OUT_OF_HOST_MEMORY;
	expectFailure<vk::OutOfHostMemoryError>([&] { (void)upload(submitOutOfHostMemory, dispatch, {}); },
		"Host memory allocation failure during submit did not propagate");
	submitOutOfHostMemory.expect("CRABMWUCRABPGLSYHEQgpDFDF");

	for (const auto idleResult : {VK_SUCCESS, VK_ERROR_DEVICE_LOST}) {
		MockDevice submitLost;
		submitLost.failAt = 'Q';
		submitLost.failureResult = VK_ERROR_DEVICE_LOST;
		submitLost.idleResult = idleResult;
		expectFailure<vk::DeviceLostError>([&] { (void)upload(submitLost, dispatch, {}); },
			"Device loss during submit did not propagate after queue idle");
		submitLost.expect("CRABMWUCRABPGLSYHEQIgpDFDF");
	}

	MockDevice submitUnknown;
	submitUnknown.failAt = 'Q';
	submitUnknown.failureResult = VK_ERROR_UNKNOWN;
	expectFailure<vk::UnknownError>([&] { (void)upload(submitUnknown, dispatch, {}); },
		"Ambiguous submit failure did not propagate after queue idle");
	submitUnknown.expect("CRABMWUCRABPGLSYHEQIgpDFDF");

	MockDevice waitFailure;
	waitFailure.firstWait = VK_ERROR_OUT_OF_HOST_MEMORY;
	expectFailure<vk::OutOfHostMemoryError>([&] { (void)upload(waitFailure, dispatch, {}); },
		"Fence wait failure did not propagate");
	waitFailure.expect("CRABMWUCRABPGLSYHEQTTgpDFDF");
	check(waitFailure.waitTimeout == 100'000'000, "Fence retry did not use a finite timeout");

	MockDevice repeated;
	repeated.firstWait = VK_ERROR_OUT_OF_HOST_MEMORY;
	repeated.nextWait = VK_TIMEOUT;
	expectFailure<vk::OutOfHostMemoryError>([&] { (void)upload(repeated, dispatch, {}); },
		"First wait failure did not propagate after exceptional queue idle");
	repeated.expect("CRABMWUCRABPGLSYHEQTTIgpDFDF");

	MockDevice idleLost;
	idleLost.firstWait = VK_ERROR_UNKNOWN;
	idleLost.idleResult = VK_ERROR_DEVICE_LOST;
	expectFailure<vk::DeviceLostError>([&] { (void)upload(idleLost, dispatch, {}); },
		"Device loss during queue idle did not propagate");
	idleLost.expect("CRABMWUCRABPGLSYHEQTIgpDFDF");

	MockDevice timeout;
	timeout.firstWait = VK_TIMEOUT;
	expectFailure<std::runtime_error>([&] { (void)upload(timeout, dispatch, {}); }, "Fence timeout did not propagate");
	timeout.expect("CRABMWUCRABPGLSYHEQTTgpDFDF");

	MockDevice lost;
	lost.firstWait = VK_ERROR_OUT_OF_DEVICE_MEMORY;
	lost.nextWait = VK_ERROR_DEVICE_LOST;
	expectFailure<vk::DeviceLostError>([&] { (void)upload(lost, dispatch, {}); }, "Device loss did not propagate");
	lost.expect("CRABMWUCRABPGLSYHEQTTgpDFDF");
}

void testFatalTransferFailure(VkResult submitResult) {
	std::array<int, 2> channel{};
	check(pipe(channel.data()) == 0, "Could not create fatal transfer test pipe");
	const auto child = fork();
	if (child == -1) {
		close(channel[0]);
		close(channel[1]);
		throw std::runtime_error("Could not fork fatal transfer test");
	}
	if (child == 0) {
		alarm(5);
		close(channel[0]);
		if (dup2(channel[1], STDERR_FILENO) == -1) std::_Exit(125);
		const auto dispatch = mockDispatch();
		MockDevice mock;
		mock.traceFd = channel[1];
		mock.idleResult = VK_ERROR_OUT_OF_DEVICE_MEMORY;
		if (submitResult != VK_SUCCESS) {
			mock.failAt = 'Q';
			mock.failureResult = submitResult;
		}
		else {
			mock.firstWait = VK_TIMEOUT;
			mock.nextWait = VK_TIMEOUT;
		}
		try {
			(void)upload(mock, dispatch, {});
		}
		catch (...) {
			std::_Exit(125);
		}
		std::_Exit(125);
	}

	close(channel[1]);
	std::string output;
	std::array<char, 256> chunk{};
	auto count = read(channel[0], chunk.data(), chunk.size());
	while (count > 0) {
		output.append(chunk.data(), static_cast<std::size_t>(count));
		count = read(channel[0], chunk.data(), chunk.size());
	}
	close(channel[0]);
	int status{};
	check(waitpid(child, &status, 0) == child && count == 0, "Could not collect fatal transfer test");
	check(WIFEXITED(status) && WEXITSTATUS(status) == EXIT_FAILURE, "Fatal transfer returned or unwound");
	const auto expected = submitResult != VK_SUCCESS
		? "CRABMWUCRABPGLSYHEQIFatal Vulkan transfer error: Buffer transfer submit returned " +
			std::to_string(submitResult)
		: "CRABMWUCRABPGLSYHEQTTIFatal Vulkan transfer error: Buffer transfer fence wait returned 2";
	check(output == expected + ", queue idle recovery returned -2\n",
		"Fatal transfer did not report both errors or destroyed pending resources");
}

}

int main() {
	try {
		testMovesAndCoherentWrites();
		testNonCoherentRanges();
		testFailures();
		testCopyValidation();
		testVertexUpload();
		testTransferFailures();
		testFatalTransferFailure(VK_SUCCESS);
		testFatalTransferFailure(VK_ERROR_UNKNOWN);
		testFatalTransferFailure(VK_ERROR_DEVICE_LOST);

		return 0;
	}
	catch (const std::exception& error) {
		std::cerr << error.what() << '\n';

		return 1;
	}
}
