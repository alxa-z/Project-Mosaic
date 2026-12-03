#include "vulkan/VulkanContext.h"

#include "vulkan/Swapchain.h"
#include "vulkan/Vertex.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace mosaic {
namespace {

constexpr char validationLayer[] = "VK_LAYER_KHRONOS_validation";
constexpr std::uint64_t acquireTimeoutNs = 100'000'000;
constexpr auto infiniteTimeout = std::numeric_limits<std::uint64_t>::max();
constexpr std::array<Vertex, 3> triangleVertices{{
	{{0.00f, -0.65f}, {1.0f, 0.0f, 0.0f}},
	{{-0.42f, 0.55f}, {0.0f, 1.0f, 0.0f}},
	{{0.42f, 0.55f}, {0.0f, 0.0f, 1.0f}}
}};

#ifdef NDEBUG
constexpr bool debugBuild = false;
#else
constexpr bool debugBuild = true;
#endif

void reportMemoryProperties(const vk::PhysicalDeviceMemoryProperties& properties,
	const vk::PhysicalDeviceLimits& limits) {
	constexpr auto bytesPerMiB = 1024.0 * 1024.0;
	std::printf("Vulkan memory: %u heaps, %u types | nonCoherentAtomSize: %" PRIu64
		" bytes | maxMemoryAllocationCount: %u\n", properties.memoryHeapCount, properties.memoryTypeCount,
		limits.nonCoherentAtomSize, limits.maxMemoryAllocationCount);
	for (std::uint32_t index = 0; index < properties.memoryHeapCount; ++index) {
		const auto& heap = properties.memoryHeaps[index];
		std::printf("  Heap %u: %" PRIu64 " bytes (%.2f MiB) | %s\n", index, heap.size,
			static_cast<double>(heap.size) / bytesPerMiB, vk::to_string(heap.flags).c_str());
	}
	for (std::uint32_t index = 0; index < properties.memoryTypeCount; ++index) {
		const auto& type = properties.memoryTypes[index];
		std::printf("  Type %u: heap %u | %s\n", index, type.heapIndex, vk::to_string(type.propertyFlags).c_str());
	}
}

bool hasExtension(const std::vector<vk::ExtensionProperties>& extensions, const char* name) {
	return std::ranges::any_of(extensions, [name](const auto& extension) {
		return std::strcmp(extension.extensionName.data(), name) == 0;
	});
}

VKAPI_ATTR vk::Bool32 VKAPI_CALL debugCallback(vk::DebugUtilsMessageSeverityFlagBitsEXT severity,
	vk::DebugUtilsMessageTypeFlagsEXT, const vk::DebugUtilsMessengerCallbackDataEXT* data,
	void* userData) noexcept {
	auto& log = *static_cast<ValidationLog*>(userData);
	const bool error = severity == vk::DebugUtilsMessageSeverityFlagBitsEXT::eError;
	(error ? log.errors : log.warnings).fetch_add(1, std::memory_order_relaxed);
	std::fprintf(stderr, "[Vulkan] %s: %s\n", error ? "ERROR" : "WARNING", data->pMessage);
	return VK_FALSE;
}

struct QueueFamilies {
	std::uint32_t graphics;
	std::uint32_t present;
};

std::optional<QueueFamilies> findQueues(
	vk::PhysicalDevice physicalDevice, vk::SurfaceKHR surface, const Dispatch& dispatch) {
	const auto properties = physicalDevice.getQueueFamilyProperties(dispatch);
	std::optional<std::uint32_t> graphics;
	std::optional<std::uint32_t> present;
	for (std::uint32_t index = 0; index < properties.size(); ++index) {
		if (properties[index].queueCount == 0) continue;
		const bool canDraw = bool(properties[index].queueFlags & vk::QueueFlagBits::eGraphics);
		const bool canPresent = physicalDevice.getSurfaceSupportKHR(index, surface, dispatch);
		if (canDraw && canPresent) {
			return QueueFamilies{index, index};
		}
		if (canDraw && !graphics) {
			graphics = index;
		}
		if (canPresent && !present) {
			present = index;
		}
	}
	if (graphics && present) {
		return QueueFamilies{*graphics, *present};
	}
	return std::nullopt;
}

void requireSuccess(vk::Result result, const char* operation) {
	if (result != vk::Result::eSuccess) {
		throw std::runtime_error(std::string(operation) + " failed: " + vk::to_string(result));
	}
}

}

VulkanContext::VulkanContext(std::span<const char* const> windowExtensions, const CreateSurface& createSurface,
	bool validation, ValidationLog& validationLog) {
	dispatch.init(vkGetInstanceProcAddr);
	const auto available = vk::enumerateInstanceExtensionProperties(nullptr, dispatch);
	std::vector<const char*> extensions(windowExtensions.begin(), windowExtensions.end());
	const auto enable = [&](const char* name) {
		if (std::ranges::none_of(extensions, [name](const char* enabled) {
				return std::strcmp(name, enabled) == 0;
			})) {
			extensions.push_back(name);
		}
	};

	if (hasExtension(available, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME) &&
		hasExtension(available, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME)) {
		khrSurfaceMaintenance = hasExtension(available, VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
		extSurfaceMaintenance = hasExtension(available, VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
		if (khrSurfaceMaintenance || extSurfaceMaintenance) {
			enable(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
			enable(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
		}
		if (khrSurfaceMaintenance) {
			enable(VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
		}
		if (extSurfaceMaintenance) {
			enable(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
		}
	}

	const vk::ApplicationInfo appInfo(
		"Project Mosaic", VK_MAKE_API_VERSION(0, 0, 1, 0), nullptr, 0, VK_API_VERSION_1_0);
	const std::array layers{static_cast<const char*>(validationLayer)};
	const vk::Bool32 syncValidation = VK_TRUE;
	const std::array settings{vk::LayerSettingEXT(
		validationLayer, "validate_sync", vk::LayerSettingTypeEXT::eBool32, 1, &syncValidation)};
	vk::LayerSettingsCreateInfoEXT layerSettings(settings);
	using Severity = vk::DebugUtilsMessageSeverityFlagBitsEXT;
	using Message = vk::DebugUtilsMessageTypeFlagBitsEXT;
	vk::DebugUtilsMessengerCreateInfoEXT debugInfo;
	debugInfo.setMessageSeverity(Severity::eWarning | Severity::eError)
		.setMessageType(Message::eGeneral | Message::eValidation | Message::ePerformance)
		.setPfnUserCallback(&debugCallback)
		.setPUserData(&validationLog);

	vk::InstanceCreateInfo createInfo;
	createInfo.setPApplicationInfo(&appInfo);
	if (validation) {
		const auto installed = vk::enumerateInstanceLayerProperties(dispatch);
		if (std::ranges::none_of(installed, [](const auto& layer) {
				return std::strcmp(layer.layerName.data(), validationLayer) == 0;
			})) {
			throw std::runtime_error("Install VK_LAYER_KHRONOS_validation or launch with --no-validation");
		}
		const auto layerExtensions =
			vk::enumerateInstanceExtensionProperties(std::string(validationLayer), dispatch);
		for (const auto name : {VK_EXT_DEBUG_UTILS_EXTENSION_NAME, VK_EXT_LAYER_SETTINGS_EXTENSION_NAME}) {
			if (!hasExtension(available, name) && !hasExtension(layerExtensions, name)) {
				throw std::runtime_error(std::string("Vulkan validation requires ") + name);
			}
			enable(name);
		}
		layerSettings.setPNext(&debugInfo);
		createInfo.setPEnabledLayerNames(layers).setPNext(&layerSettings);
	}
	createInfo.setPEnabledExtensionNames(extensions);
	instance = ownRoot(vk::createInstance(createInfo, nullptr, dispatch), dispatch);
	dispatch.init(instance.get());

	if (validation) {
		messenger = ownChild(
			instance.get(), instance.get().createDebugUtilsMessengerEXT(debugInfo, nullptr, dispatch), dispatch);
		std::puts("Vulkan validation and synchronization validation enabled");
	}

	surface = ownChild(instance.get(), createSurface(instance.get()), dispatch);
	if (!surface) {
		throw std::runtime_error("Window surface provider returned a null Vulkan surface");
	}
	createDevice();
	if (debugBuild || validation) {
		reportMemoryProperties(memoryProperties, physicalDeviceLimits);
	}
	const auto device = this->device.get();
	pipelineLayout = ownChild(device, device.createPipelineLayout({}, nullptr, dispatch), dispatch);

	const auto vertices = std::as_bytes(std::span(triangleVertices));
	using Property = vk::MemoryPropertyFlagBits;
	vertexBuffer = Buffer(
		device,
		dispatch,
		memoryProperties,
		physicalDeviceLimits.nonCoherentAtomSize,
		vertices.size(),
		vk::BufferUsageFlagBits::eVertexBuffer,
		Property::eHostVisible,
		Property::eHostCoherent
	);

	vertexBuffer.map();
	vertexBuffer.write(0, vertices);
	vertexBuffer.unmap();

	for (auto& frame : frames) {
		frame.imageAvailable = ownChild(device, device.createSemaphore({}, nullptr, dispatch), dispatch);
		frame.acquisition = ownChild(device, device.createFence({}, nullptr, dispatch), dispatch);
		const vk::FenceCreateInfo signaled(vk::FenceCreateFlagBits::eSignaled);
		frame.submission = ownChild(device, device.createFence(signaled, nullptr, dispatch), dispatch);
	}
}

void VulkanContext::createDevice() {
	vk::PhysicalDeviceSwapchainMaintenance1FeaturesKHR maintenance;
	std::vector<const char*> extensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
	for (const auto candidate : instance.get().enumeratePhysicalDevices(dispatch)) {
		if (candidate.getProperties(dispatch).deviceType == vk::PhysicalDeviceType::eCpu) {
			continue;
		}
		const auto available = candidate.enumerateDeviceExtensionProperties(nullptr, dispatch);
		if (!hasExtension(available, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
			continue;
		}
		const auto queues = findQueues(candidate, surface.get(), dispatch);
		if (!queues || candidate.getSurfaceFormatsKHR(surface.get(), dispatch).empty() ||
			candidate.getSurfacePresentModesKHR(surface.get(), dispatch).empty() ||
			!(candidate.getSurfaceCapabilitiesKHR(surface.get(), dispatch).supportedUsageFlags &
				vk::ImageUsageFlagBits::eColorAttachment)) {
			continue;
		}

		physicalDevice = candidate;
		graphicsFamily = queues->graphics;
		presentFamily = queues->present;
		const char* maintenanceName = nullptr;
		if (khrSurfaceMaintenance && hasExtension(available, VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME)) {
			maintenanceName = VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
		}
		else if (extSurfaceMaintenance && hasExtension(available, VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME)) {
			maintenanceName = VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
		}
		if (maintenanceName) {
			vk::PhysicalDeviceFeatures2 features;
			features.setPNext(&maintenance);
			candidate.getFeatures2KHR(&features, dispatch);
			presentFences = maintenance.swapchainMaintenance1 == VK_TRUE;
			if (presentFences) {
				extensions.push_back(maintenanceName);
			}
		}
		break;
	}
	if (!physicalDevice) {
		throw std::runtime_error("No Vulkan GPU supports graphics, presentation and a color swapchain");
	}

	constexpr float priority = 1.0f;
	const std::array queueInfos{vk::DeviceQueueCreateInfo({}, graphicsFamily, 1, &priority),
		vk::DeviceQueueCreateInfo({}, presentFamily, 1, &priority)};
	const auto queueCount = graphicsFamily == presentFamily ? 1u : 2u;
	vk::DeviceCreateInfo deviceInfo;
	deviceInfo.setQueueCreateInfoCount(queueCount)
		.setPQueueCreateInfos(queueInfos.data())
		.setPEnabledExtensionNames(extensions);
	if (presentFences) {
		deviceInfo.setPNext(&maintenance);
	}

	device = ownRoot(physicalDevice.createDevice(deviceInfo, nullptr, dispatch), dispatch);
	dispatch.init(device.get());
	graphicsQueue = device.get().getQueue(graphicsFamily, 0, dispatch);
	presentQueue = device.get().getQueue(presentFamily, 0, dispatch);
	const auto properties = physicalDevice.getProperties(dispatch);
	memoryProperties = physicalDevice.getMemoryProperties(dispatch);
	physicalDeviceLimits = properties.limits;
	std::printf("Vulkan GPU: %s | graphics family %u | present family %u | present fences: %s\n",
		properties.deviceName.data(), graphicsFamily, presentFamily,
		presentFences ? extensions.back() : "unavailable");
}

MemoryAllocation VulkanContext::allocateMemory(const vk::MemoryRequirements& requirements,
	vk::MemoryPropertyFlags required, vk::MemoryPropertyFlags preferred) const {
	return allocateDeviceMemory(device.get(), dispatch, memoryProperties, requirements,
		physicalDeviceLimits.nonCoherentAtomSize, required, preferred);
}

void VulkanContext::waitForFence(vk::Fence fence) const {
	requireSuccess(device.get().waitForFences(1, &fence, VK_TRUE, infiniteTimeout, dispatch), "waitForFences");
}

void VulkanContext::drain() {
	// WSI acquisition can be pending independently of our queue submissions.
	for (auto& frame : frames) {
		if (frame.acquisitionPending) {
			waitForFence(frame.acquisition.get());
		}
	}
	device.get().waitIdle(dispatch);
	if (swapchain && presentFences) {
		for (const auto& image : swapchain->images) {
			if (image.presentationPending) {
				waitForFence(image.presentation.get());
			}
		}
	}
}

VulkanContext::~VulkanContext() noexcept {
	try {
		drain();
	}
	catch (const std::exception& error) {
		std::fprintf(stderr, "Vulkan teardown wait failed: %s\n", error.what());
	}
}

VulkanContext::FrameResult VulkanContext::drawFrame(vk::Extent2D framebufferSize) {
	if (framebufferSize.width == 0 || framebufferSize.height == 0) {
		return {};
	}
	FrameResult frameResult;
	if (rebuild) {
		try {
			if (!recreateSwapchain(framebufferSize)) {
				return {};
			}
		}
		catch (const vk::OutOfDateKHRError&) {
			return {};
		}
		rebuild = false;
		frameResult.recreated = true;
	}

	const auto device = this->device.get();
	auto& frame = frames[currentFrame];
	const auto submission = frame.submission.get();
	const auto acquisition = frame.acquisition.get();
	waitForFence(submission);
	for (auto& image : swapchain->images) {
		if (image.lastSubmission == submission) {
			image.lastSubmission = nullptr;
			break;
		}
	}
	if (frame.acquisitionPending) {
		waitForFence(acquisition);
		device.resetFences(acquisition, dispatch);
		frame.acquisitionPending = false;
	}

	const auto chain = swapchain->handle.get();
	const auto available = frame.imageAvailable.get();
	std::uint32_t imageIndex{};
	const auto acquired =
		device.acquireNextImageKHR(chain, acquireTimeoutNs, available, acquisition, &imageIndex, dispatch);
	if (acquired == vk::Result::eErrorOutOfDateKHR) {
		invalidateSwapchain();
		return frameResult;
	}
	if (acquired == vk::Result::eTimeout || acquired == vk::Result::eNotReady) return frameResult;
	if (acquired != vk::Result::eSuboptimalKHR) {
		requireSuccess(acquired, "acquireNextImageKHR");
	}
	frame.acquisitionPending = true;

	auto& image = swapchain->images[imageIndex];
	if (image.lastSubmission) {
		waitForFence(image.lastSubmission);
	}
	const auto presentation = image.presentation.get();
	if (image.presentationPending) {
		waitForFence(presentation);
		device.resetFences(presentation, dispatch);
		image.presentationPending = false;
	}

	const std::array waitStages{vk::PipelineStageFlags(vk::PipelineStageFlagBits::eColorAttachmentOutput)};
	const std::array waitSemaphores{available};
	const std::array signalSemaphores{image.renderFinished.get()};
	const std::array buffers{swapchain->commandBuffers[imageIndex]};
	const vk::SubmitInfo submit(waitSemaphores, waitStages, buffers, signalSemaphores);

	// A failed or timed-out acquire leaves the frame's submit fence intact.
	device.resetFences(submission, dispatch);
	graphicsQueue.submit(submit, submission, dispatch);
	image.lastSubmission = submission;
	currentFrame = (currentFrame + 1) % frames.size();

	const vk::SwapchainPresentFenceInfoKHR presentFence(1, &presentation);
	const vk::PresentInfoKHR present(
		1, signalSemaphores.data(), 1, &chain, &imageIndex, nullptr, presentFences ? &presentFence : nullptr);
	const auto presented = presentQueue.presentKHR(&present, dispatch);
	frameResult.presented = presented == vk::Result::eSuccess || presented == vk::Result::eSuboptimalKHR;
	// WSI still enqueues the present wait when it reports out-of-date or surface lost.
	image.presentationPending =
		presentFences && (frameResult.presented || presented == vk::Result::eErrorOutOfDateKHR ||
							 presented == vk::Result::eErrorSurfaceLostKHR);
	if (!frameResult.presented && presented != vk::Result::eErrorOutOfDateKHR) {
		requireSuccess(presented, "queuePresentKHR");
	}
	if (acquired == vk::Result::eSuboptimalKHR || presented != vk::Result::eSuccess) {
		invalidateSwapchain();
	}
	return frameResult;
}

}
