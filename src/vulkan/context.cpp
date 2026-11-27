#include "vulkan/context.hpp"

#include "vulkan/swapchain.hpp"

#include <algorithm>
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

bool hasExtension(const std::vector<vk::ExtensionProperties>& extensions, const char* name) {
    return std::ranges::any_of(extensions, [name](const auto& extension) {
        return std::strcmp(extension.extensionName.data(), name) == 0;
    });
}

VKAPI_ATTR vk::Bool32 VKAPI_CALL debugCallback(
    vk::DebugUtilsMessageSeverityFlagBitsEXT severity, vk::DebugUtilsMessageTypeFlagsEXT,
    const vk::DebugUtilsMessengerCallbackDataEXT* data, void* userData) noexcept {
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

std::optional<QueueFamilies> findQueues(vk::PhysicalDevice physicalDevice, vk::SurfaceKHR surface,
                                       const Dispatch& dispatch) {
    const auto properties = physicalDevice.getQueueFamilyProperties(dispatch);
    std::optional<std::uint32_t> graphics;
    std::optional<std::uint32_t> present;
    for (std::uint32_t index = 0; index < properties.size(); ++index) {
        if (properties[index].queueCount == 0) {
            continue;
        }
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

} // namespace

VulkanContext::VulkanContext(std::span<const char* const> windowExtensions,
                             const CreateSurface& createSurface, bool validation,
                             ValidationLog& validationLog) {
    dispatch_.init(vkGetInstanceProcAddr);
    const auto available = vk::enumerateInstanceExtensionProperties(nullptr, dispatch_);
    std::vector<const char*> extensions(windowExtensions.begin(), windowExtensions.end());
    const auto enable = [&](const char* name) {
        if (std::ranges::none_of(extensions, [name](const char* enabled) {
                return std::strcmp(name, enabled) == 0;
            })) {
            extensions.push_back(name);
        }
    };

    if (hasExtension(available, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME)
        && hasExtension(available, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME)) {
        khrSurfaceMaintenance_ = hasExtension(available, VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
        extSurfaceMaintenance_ = hasExtension(available, VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
        if (khrSurfaceMaintenance_ || extSurfaceMaintenance_) {
            enable(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
            enable(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
        }
        if (khrSurfaceMaintenance_) {
            enable(VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
        }
        if (extSurfaceMaintenance_) {
            enable(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
        }
    }

    const vk::ApplicationInfo appInfo(
        "Project Mosaic", VK_MAKE_API_VERSION(0, 0, 1, 0), nullptr, 0, VK_API_VERSION_1_0);
    const std::array layers{static_cast<const char*>(validationLayer)};
    const vk::Bool32 syncValidation = VK_TRUE;
    const std::array settings{
        vk::LayerSettingEXT(validationLayer, "validate_sync", vk::LayerSettingTypeEXT::eBool32, 1, &syncValidation)
    };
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
        const auto installed = vk::enumerateInstanceLayerProperties(dispatch_);
        if (std::ranges::none_of(installed, [](const auto& layer) {
                return std::strcmp(layer.layerName.data(), validationLayer) == 0;
            })) {
            throw std::runtime_error("Install VK_LAYER_KHRONOS_validation or launch with --no-validation");
        }
        const auto layerExtensions = vk::enumerateInstanceExtensionProperties(std::string(validationLayer), dispatch_);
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
    instance_ = ownRoot(vk::createInstance(createInfo, nullptr, dispatch_), dispatch_);
    dispatch_.init(instance_.get());

    if (validation) {
        messenger_ = ownChild(instance_.get(),
            instance_.get().createDebugUtilsMessengerEXT(debugInfo, nullptr, dispatch_), dispatch_);
        std::puts("Vulkan validation and synchronization validation enabled");
    }

    surface_ = ownChild(instance_.get(), createSurface(instance_.get()), dispatch_);
    if (!surface_) {
        throw std::runtime_error("Window surface provider returned a null Vulkan surface");
    }
    createDevice();
    const auto device = device_.get();
    pipelineLayout_ = ownChild(device, device.createPipelineLayout({}, nullptr, dispatch_), dispatch_);
    for (auto& frame : frames_) {
        frame.imageAvailable = ownChild(device, device.createSemaphore({}, nullptr, dispatch_), dispatch_);
        frame.acquisition = ownChild(device, device.createFence({}, nullptr, dispatch_), dispatch_);
        const vk::FenceCreateInfo signaled(vk::FenceCreateFlagBits::eSignaled);
        frame.submission = ownChild(device, device.createFence(signaled, nullptr, dispatch_), dispatch_);
    }
}

void VulkanContext::createDevice() {
    vk::PhysicalDeviceSwapchainMaintenance1FeaturesKHR maintenance;
    std::vector<const char*> extensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    for (const auto candidate : instance_.get().enumeratePhysicalDevices(dispatch_)) {
        if (candidate.getProperties(dispatch_).deviceType == vk::PhysicalDeviceType::eCpu) {
            continue;
        }
        const auto available = candidate.enumerateDeviceExtensionProperties(nullptr, dispatch_);
        if (!hasExtension(available, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
            continue;
        }
        const auto queues = findQueues(candidate, surface_.get(), dispatch_);
        if (!queues || candidate.getSurfaceFormatsKHR(surface_.get(), dispatch_).empty()
                    || candidate.getSurfacePresentModesKHR(surface_.get(), dispatch_).empty()
                    || !(candidate.getSurfaceCapabilitiesKHR(surface_.get(), dispatch_).supportedUsageFlags
                         & vk::ImageUsageFlagBits::eColorAttachment)) {
            continue;
        }

        physicalDevice_ = candidate;
        graphicsFamily_ = queues->graphics;
        presentFamily_ = queues->present;
        const char* maintenanceName = nullptr;
        if (khrSurfaceMaintenance_ && hasExtension(available, VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME)) {
            maintenanceName = VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
        } else if (extSurfaceMaintenance_ && hasExtension(available, VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME)) {
            maintenanceName = VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
        }
        if (maintenanceName) {
            vk::PhysicalDeviceFeatures2 features;
            features.setPNext(&maintenance);
            candidate.getFeatures2KHR(&features, dispatch_);
            presentFences_ = maintenance.swapchainMaintenance1 == VK_TRUE;
            if (presentFences_) {
                extensions.push_back(maintenanceName);
            }
        }
        break;
    }
    if (!physicalDevice_) {
        throw std::runtime_error("No Vulkan GPU supports graphics, presentation and a color swapchain");
    }

    constexpr float priority = 1.0f;
    const std::array queueInfos{
        vk::DeviceQueueCreateInfo({}, graphicsFamily_, 1, &priority),
        vk::DeviceQueueCreateInfo({}, presentFamily_, 1, &priority)
    };
    const auto queueCount = graphicsFamily_ == presentFamily_ ? 1u : 2u;
    vk::DeviceCreateInfo deviceInfo;
    deviceInfo.setQueueCreateInfoCount(queueCount).setPQueueCreateInfos(queueInfos.data())
        .setPEnabledExtensionNames(extensions);
    if (presentFences_) {
        deviceInfo.setPNext(&maintenance);
    }

    device_ = ownRoot(physicalDevice_.createDevice(deviceInfo, nullptr, dispatch_), dispatch_);
    dispatch_.init(device_.get());
    graphicsQueue_ = device_.get().getQueue(graphicsFamily_, 0, dispatch_);
    presentQueue_ = device_.get().getQueue(presentFamily_, 0, dispatch_);
    const auto properties = physicalDevice_.getProperties(dispatch_);
    std::printf("Vulkan GPU: %s | graphics family %u | present family %u | present fences: %s\n",
                properties.deviceName.data(), graphicsFamily_, presentFamily_,
                presentFences_ ? extensions.back() : "unavailable");
}

void VulkanContext::waitForFence(vk::Fence fence) const {
    requireSuccess(device_.get().waitForFences(1, &fence, VK_TRUE, infiniteTimeout, dispatch_),
                   "waitForFences");
}

void VulkanContext::drain() {
    // WSI acquisition can be pending independently of our queue submissions.
    for (auto& frame : frames_) {
        if (frame.acquisitionPending) {
            waitForFence(frame.acquisition.get());
        }
    }
    device_.get().waitIdle(dispatch_);
    if (swapchain_ && presentFences_) {
        for (const auto& image : swapchain_->images) {
            if (image.presentationPending) {
                waitForFence(image.presentation.get());
            }
        }
    }
}

VulkanContext::~VulkanContext() noexcept {
    try {
        drain();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Vulkan teardown wait failed: %s\n", error.what());
    }
}

VulkanContext::FrameResult VulkanContext::drawFrame(vk::Extent2D framebufferSize) {
    if (framebufferSize.width == 0 || framebufferSize.height == 0) {
        return {};
    }
    FrameResult frameResult;
    if (rebuild_) {
        try {
            if (!recreateSwapchain(framebufferSize)) {
                return {};
            }
        } catch (const vk::OutOfDateKHRError&) {
            return {};
        }
        rebuild_ = false;
        frameResult.recreated = true;
    }

    const auto device = device_.get();
    auto& frame = frames_[currentFrame_];
    const auto submission = frame.submission.get();
    const auto acquisition = frame.acquisition.get();
    waitForFence(submission);
    for (auto& image : swapchain_->images) {
        if (image.lastSubmission == submission) {
            image.lastSubmission = nullptr;
            break;
        }
    }
    if (frame.acquisitionPending) {
        waitForFence(acquisition);
        device.resetFences(acquisition, dispatch_);
        frame.acquisitionPending = false;
    }

    const auto chain = swapchain_->handle.get();
    const auto available = frame.imageAvailable.get();
    std::uint32_t imageIndex{};
    const auto acquired = device.acquireNextImageKHR(chain, acquireTimeoutNs, available,
                                                     acquisition, &imageIndex, dispatch_);
    if (acquired == vk::Result::eErrorOutOfDateKHR) {
        invalidateSwapchain();
        return frameResult;
    }
    if (acquired == vk::Result::eTimeout || acquired == vk::Result::eNotReady) {
        return frameResult;
    }
    if (acquired != vk::Result::eSuboptimalKHR) {
        requireSuccess(acquired, "acquireNextImageKHR");
    }
    frame.acquisitionPending = true;

    auto& image = swapchain_->images[imageIndex];
    if (image.lastSubmission) {
        waitForFence(image.lastSubmission);
    }
    const auto presentation = image.presentation.get();
    if (image.presentationPending) {
        waitForFence(presentation);
        device.resetFences(presentation, dispatch_);
        image.presentationPending = false;
    }

    const std::array waitStages{vk::PipelineStageFlags(vk::PipelineStageFlagBits::eColorAttachmentOutput)};
    const std::array waitSemaphores{available};
    const std::array signalSemaphores{image.renderFinished.get()};
    const std::array buffers{swapchain_->commandBuffers[imageIndex]};
    const vk::SubmitInfo submit(waitSemaphores, waitStages, buffers, signalSemaphores);

    // A failed or timed-out acquire leaves the frame's submit fence intact.
    device.resetFences(submission, dispatch_);
    graphicsQueue_.submit(submit, submission, dispatch_);
    image.lastSubmission = submission;
    currentFrame_ = (currentFrame_ + 1) % frames_.size();

    const vk::SwapchainPresentFenceInfoKHR presentFence(1, &presentation);
    const vk::PresentInfoKHR present(1, signalSemaphores.data(),
                                     1, &chain, &imageIndex, nullptr,
                                     presentFences_ ? &presentFence : nullptr);
    const auto presented = presentQueue_.presentKHR(&present, dispatch_);
    frameResult.presented = presented == vk::Result::eSuccess || presented == vk::Result::eSuboptimalKHR;
    // WSI still enqueues the present wait when it reports out-of-date or surface lost.
    image.presentationPending = presentFences_ && (frameResult.presented
        || presented == vk::Result::eErrorOutOfDateKHR || presented == vk::Result::eErrorSurfaceLostKHR);
    if (!frameResult.presented && presented != vk::Result::eErrorOutOfDateKHR) {
        requireSuccess(presented, "queuePresentKHR");
    }
    if (acquired == vk::Result::eSuboptimalKHR || presented != vk::Result::eSuccess) {
        invalidateSwapchain();
    }
    return frameResult;
}

} // namespace mosaic
