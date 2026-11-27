#pragma once

#include "vulkan/context.hpp"

#include <vector>

namespace mosaic {

struct VulkanContext::Swapchain {
    struct Image {
        DeviceHandle<vk::ImageView> view;
        DeviceHandle<vk::Framebuffer> framebuffer;
        DeviceHandle<vk::Semaphore> renderFinished;
        DeviceHandle<vk::Fence> presentation;
        vk::Fence lastSubmission;
        bool presentationPending{};
    };

    DeviceHandle<vk::SwapchainKHR> handle;
    DeviceHandle<vk::RenderPass> renderPass;
    DeviceHandle<vk::Pipeline> pipeline;
    std::vector<Image> images;
    DeviceHandle<vk::CommandPool> commandPool;
    std::vector<vk::CommandBuffer> commandBuffers;
};

DeviceHandle<vk::RenderPass> createRenderPass(vk::Device device, const Dispatch& dispatch, vk::Format format);
DeviceHandle<vk::Pipeline> createTrianglePipeline(vk::Device device, const Dispatch& dispatch,
                                                 vk::PipelineLayout layout, vk::RenderPass renderPass,
                                                 vk::Extent2D extent);

} // namespace mosaic
