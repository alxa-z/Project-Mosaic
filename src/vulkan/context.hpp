#pragma once

#include "vulkan/handles.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <span>

namespace mosaic {

struct ValidationLog {
    std::atomic_uint warnings{};
    std::atomic_uint errors{};
};

class VulkanContext {
public:
    using CreateSurface = std::function<vk::SurfaceKHR(vk::Instance)>;

    struct FrameResult {
        bool presented{};
        bool recreated{};
    };

    VulkanContext(std::span<const char* const> windowExtensions, const CreateSurface& createSurface,
                  bool validation, ValidationLog& validationLog);
    ~VulkanContext() noexcept;

    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;
    VulkanContext(VulkanContext&&) = delete;
    VulkanContext& operator=(VulkanContext&&) = delete;

    void invalidateSwapchain() noexcept { rebuild_ = true; }
    FrameResult drawFrame(vk::Extent2D framebufferSize);

private:
    struct FrameSync {
        DeviceHandle<vk::Semaphore> imageAvailable;
        DeviceHandle<vk::Fence> acquisition;
        DeviceHandle<vk::Fence> submission;
        bool acquisitionPending{};
    };

    struct Swapchain;

    void createDevice();
    bool recreateSwapchain(vk::Extent2D framebufferSize);
    void drain();
    void waitForFence(vk::Fence fence) const;

    // Dispatch and parents must outlive all handles referencing them.
    Dispatch dispatch_;
    RootHandle<vk::Instance> instance_;
    ChildHandle<vk::Instance, vk::DebugUtilsMessengerEXT> messenger_;
    ChildHandle<vk::Instance, vk::SurfaceKHR> surface_;
    bool khrSurfaceMaintenance_{};
    bool extSurfaceMaintenance_{};
    vk::PhysicalDevice physicalDevice_;
    std::uint32_t graphicsFamily_{};
    std::uint32_t presentFamily_{};
    RootHandle<vk::Device> device_;
    bool presentFences_{};
    vk::Queue graphicsQueue_;
    vk::Queue presentQueue_;
    DeviceHandle<vk::PipelineLayout> pipelineLayout_;
    std::array<FrameSync, 2> frames_;
    std::unique_ptr<Swapchain> swapchain_;
    std::size_t currentFrame_{};
    bool rebuild_{true};
};

} // namespace mosaic
