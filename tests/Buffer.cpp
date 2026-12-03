#include "vulkan/Vertex.h"
#include "vulkan/buffer.hpp"

#include <array>
#include <iostream>
#include <stdexcept>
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
	std::array<char, 32> calls{};
	std::size_t callCount{};
	std::array<std::byte, allocationSize> memory{};
	VkDeviceSize createdSize{};
	VkBufferUsageFlags createdUsage{};
	VkDeviceSize bindOffset{};
	VkDeviceSize mapOffset{};
	VkDeviceSize mapSize{};
	VkMappedMemoryRange flushRange{};
	char failAt{};

	static MockDevice& from(VkDevice device) noexcept {
		return *reinterpret_cast<MockDevice*>(device);
	}

	template<class Handle>
	Handle handle() noexcept {
		if constexpr (std::is_pointer_v<Handle>) {
			return reinterpret_cast<Handle>(this);
		}
		else {
			return static_cast<Handle>(reinterpret_cast<std::uintptr_t>(this));
		}
	}

	VkResult record(char call) noexcept {
		calls.at(callCount++) = call;

		return failAt == call ? VK_ERROR_OUT_OF_DEVICE_MEMORY : VK_SUCCESS;
	}

	void expect(std::string_view expected) const {
		check(std::string_view(calls.data(), callCount) == expected, "Unexpected Vulkan calls or lifetime order");
	}

	static VKAPI_ATTR VkResult VKAPI_CALL createBuffer(VkDevice device, const VkBufferCreateInfo* info,
		const VkAllocationCallbacks*, VkBuffer* buffer) noexcept {
		auto& mock = from(device);
		mock.createdSize = info->size;
		mock.createdUsage = info->usage;
		*buffer = mock.handle<VkBuffer>();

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
			original.getRequirements().size == 0 && moved.get() == handle, "Incorrect move construction");
		original.unmap();
		expectFailure<std::logic_error>([&] { original.map(); }, "A moved-from buffer was mapped");

		auto replacement = makeBuffer(second, dispatch, coherent);
		replacement.map();
		replacement = std::move(moved);
		check(!moved && replacement.get() == handle, "Incorrect move assignment");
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

}

int main() {
	try {
		testMovesAndCoherentWrites();
		testNonCoherentRanges();
		testFailures();

		return 0;
	}
	catch (const std::exception& error) {
		std::cerr << error.what() << '\n';

		return 1;
	}
}
