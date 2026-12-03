#include "vulkan/memory.hpp"

#include <iostream>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

using mosaic::findMemoryType;
using Property = vk::MemoryPropertyFlagBits;
using Allocation = mosaic::MemoryAllocation;

static_assert(!std::is_copy_constructible_v<Allocation>);
static_assert(!std::is_copy_assignable_v<Allocation>);
static_assert(std::is_nothrow_move_constructible_v<Allocation>);
static_assert(std::is_nothrow_move_assignable_v<Allocation>);
static_assert(std::is_nothrow_destructible_v<Allocation>);

void check(bool condition, const char* message) {
	if (!condition) {
		throw std::runtime_error(message);
	}
}

vk::PhysicalDeviceMemoryProperties memoryProperties() {
	vk::PhysicalDeviceMemoryProperties properties;
	properties.memoryHeapCount = 2;
	properties.memoryTypeCount = 6;
	properties.memoryTypes[0] = vk::MemoryType(Property::eDeviceLocal, 0);
	properties.memoryTypes[1] = vk::MemoryType(Property::eHostVisible | Property::eHostCoherent, 1);
	properties.memoryTypes[2] = vk::MemoryType(Property::eHostVisible | Property::eHostCached, 1);
	properties.memoryTypes[3] = vk::MemoryType(Property::eHostVisible | Property::eHostCached | Property::eHostCoherent, 1);
	properties.memoryTypes[4] = vk::MemoryType(Property::eHostVisible | Property::eHostCached, 1);
	properties.memoryTypes[5] = vk::MemoryType(
		Property::eDeviceLocal | Property::eHostVisible | Property::eHostCached | Property::eHostCoherent, 0);
	return properties;
}

void expectNoType(const vk::PhysicalDeviceMemoryProperties& properties, std::uint32_t bits,
	vk::MemoryPropertyFlags required, std::string_view reportedBits) {
	try {
		(void)findMemoryType(properties, bits, required, Property::eHostCached);
	}
	catch (const std::runtime_error& error) {
		const std::string_view message(error.what());
		check(message.find("No compatible Vulkan memory type") != message.npos &&
			message.find(reportedBits) != message.npos && message.find("required=") != message.npos &&
			message.find("preferred=") != message.npos, "Missing memory type selection diagnostics");
		return;
	}
	throw std::runtime_error("Selection unexpectedly found a memory type");
}

void testSelection() {
	const auto properties = memoryProperties();
	constexpr auto visible = Property::eHostVisible;
	constexpr auto coherent = Property::eHostCoherent;
	constexpr auto cached = Property::eHostCached;
	constexpr auto local = Property::eDeviceLocal;
	check(findMemoryType(properties, 0b000100, {}) == 2, "Single compatible type");
	check(findMemoryType(properties, 0b100010, visible) == 1, "Multiple compatible types with empty preferences");
	check(findMemoryType(properties, 0b000110, visible, local | coherent | cached) == 1,
		"Incompatible bits were not excluded before scoring");
	check(findMemoryType(properties, 0b101001, local, cached) == 5,
		"Preferred flag did not rank compatible types, or required flag was sacrificed");
	check(findMemoryType(properties, 0b001110, visible | coherent | cached) == 3, "Multiple required flags");
	check(findMemoryType(properties, 0b001110, visible, cached) == 2, "Preferred flag selection");
	check(findMemoryType(properties, 0b001110, visible, local | coherent | cached) == 3,
		"Selection did not maximize the number of partial preferred matches");
	check(findMemoryType(properties, 0b010100, visible, cached) == 2, "Tie did not select the lowest index");
	check(findMemoryType(properties, 0b000101, local, cached) == 0, "Preferred flag overrode a required flag");

	expectNoType(properties, 0b000001, visible, "memoryTypeBits=0x1,");
	expectNoType(properties, 0, {}, "memoryTypeBits=0x0,");
	expectNoType(properties, 1u << 6, {}, "memoryTypeBits=0x40,");

	vk::PhysicalDeviceMemoryProperties maxTypes;
	maxTypes.memoryTypeCount = VK_MAX_MEMORY_TYPES;
	constexpr auto highestIndex = VK_MAX_MEMORY_TYPES - 1;
	maxTypes.memoryTypes[highestIndex].propertyFlags = local;
	check(findMemoryType(maxTypes, std::uint32_t{1} << highestIndex, local) == highestIndex,
		"Highest memory type bit was not selected");
}

struct MockDevice {
	VkMemoryAllocateInfo allocateInfo{};
	VkDeviceMemory freedMemory{};
	unsigned int allocations{};
	unsigned int releases{};
	unsigned int freeDispatch{};
	bool failAllocation{};
};

template<class Handle>
Handle fakeMemory(VkDevice device) noexcept {
	if constexpr (std::is_pointer_v<Handle>) {
		return reinterpret_cast<Handle>(device);
	}
	else {
		return static_cast<Handle>(reinterpret_cast<std::uintptr_t>(device));
	}
}

VKAPI_ATTR VkResult VKAPI_CALL mockAllocate(VkDevice device, const VkMemoryAllocateInfo* info,
	const VkAllocationCallbacks*, VkDeviceMemory* memory) noexcept {
	auto& trace = *reinterpret_cast<MockDevice*>(device);
	++trace.allocations;
	trace.allocateInfo = *info;
	if (trace.failAllocation) {
		return VK_ERROR_OUT_OF_DEVICE_MEMORY;
	}
	*memory = fakeMemory<VkDeviceMemory>(device);
	return VK_SUCCESS;
}

template<unsigned int dispatchId>
VKAPI_ATTR void VKAPI_CALL mockFree(VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks*) noexcept {
	auto& trace = *reinterpret_cast<MockDevice*>(device);
	++trace.releases;
	trace.freedMemory = memory;
	trace.freeDispatch = dispatchId;
}

template<unsigned int dispatchId>
mosaic::Dispatch mockDispatch() {
	mosaic::Dispatch dispatch;
	dispatch.vkAllocateMemory = &mockAllocate;
	dispatch.vkFreeMemory = &mockFree<dispatchId>;
	return dispatch;
}

void testAllocationOwnership() {
	const auto properties = memoryProperties();
	const auto firstDispatch = mockDispatch<1>();
	const auto secondDispatch = mockDispatch<2>();
	MockDevice firstTrace;
	MockDevice secondTrace;
	const vk::Device firstDevice(reinterpret_cast<VkDevice>(&firstTrace));
	const vk::Device secondDevice(reinterpret_cast<VkDevice>(&secondTrace));
	const vk::MemoryRequirements requirements(4096, 256, 0b001110);
	const auto allocate = [&properties, &requirements](vk::Device device, const mosaic::Dispatch& dispatch) {
		return mosaic::allocateDeviceMemory(device, dispatch, properties, requirements, 256, Property::eHostVisible,
			Property::eHostCached | Property::eHostCoherent);
	};

	{
		const Allocation empty;
		check(!empty && !empty.get() && empty.getInfo().size == 0, "Default owner was not empty");
		auto first = allocate(firstDevice, firstDispatch);
		const auto info = first.getInfo();
		check(first && info.size == requirements.size && info.memoryTypeIndex == 3 &&
			info.propertyFlags == properties.memoryTypes[3].propertyFlags, "Allocation metadata was incorrect");
		check(firstTrace.allocateInfo.allocationSize == info.size &&
			firstTrace.allocateInfo.memoryTypeIndex == info.memoryTypeIndex, "Incorrect Vulkan allocation parameters");
		const auto firstMemory = first.get();
		Allocation moved(std::move(first));
		check(!first && !first.get() && first.getInfo().size == 0 && moved.get() == firstMemory &&
			moved.getInfo().size == info.size && firstTrace.releases == 0, "Move construction lost the allocation");

		auto replaced = allocate(secondDevice, secondDispatch);
		const auto secondMemory = replaced.get();
		replaced = std::move(moved);
		check(!moved && replaced.get() == firstMemory && replaced.getInfo().propertyFlags == info.propertyFlags,
			"Move assignment lost the allocation");
		check(secondTrace.releases == 1 && secondTrace.freedMemory == static_cast<VkDeviceMemory>(secondMemory) &&
			secondTrace.freeDispatch == 2 && firstTrace.releases == 0, "Move assignment freed the wrong allocation");
	}
	check(firstTrace.releases == 1 &&
		firstTrace.freedMemory == fakeMemory<VkDeviceMemory>(static_cast<VkDevice>(firstDevice)) &&
		firstTrace.freeDispatch == 1 && secondTrace.releases == 1, "Allocation was not freed exactly once");

	firstTrace.failAllocation = true;
	try {
		(void)allocate(firstDevice, firstDispatch);
	}
	catch (const vk::OutOfDeviceMemoryError&) {
		check(firstTrace.allocations == 2 && firstTrace.releases == 1, "Failed allocation acquired an owner");
		return;
	}
	throw std::runtime_error("Expected Vulkan allocation failure to propagate");
}

void testAllocationFeatureFiltering() {
	vk::PhysicalDeviceMemoryProperties properties;
	properties.memoryHeapCount = 2;
	properties.memoryHeaps[1].flags = vk::MemoryHeapFlagBits::eTileMemoryQCOM;
	properties.memoryTypeCount = 4;
	constexpr auto local = Property::eDeviceLocal;
	properties.memoryTypes[0] = vk::MemoryType(local | Property::eProtected, 0);
	properties.memoryTypes[1] = vk::MemoryType(local | Property::eDeviceCoherentAMD, 0);
	properties.memoryTypes[2] = vk::MemoryType(local, 1);
	properties.memoryTypes[3] = vk::MemoryType(local, 0);
	const auto dispatch = mockDispatch<1>();
	MockDevice trace;
	const vk::Device device(reinterpret_cast<VkDevice>(&trace));
	const auto memory = mosaic::allocateDeviceMemory(device, dispatch, properties, {4096, 256, 0b1111}, 256, local);
	check(memory.getInfo().memoryTypeIndex == 3, "Allocation used a memory type that requires an opt-in feature");
}

}

int main() {
	try {
		testSelection();
		testAllocationOwnership();
		testAllocationFeatureFiltering();
		return 0;
	}
	catch (const std::exception& error) {
		std::cerr << error.what() << '\n';
		return 1;
	}
}
