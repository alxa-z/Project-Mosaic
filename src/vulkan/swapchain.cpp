#include "vulkan/swapchain.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>

namespace mosaic {
namespace {

vk::SurfaceFormatKHR chooseFormat(const std::vector<vk::SurfaceFormatKHR>& formats) {
    constexpr vk::SurfaceFormatKHR preferred(vk::Format::eB8G8R8A8Srgb, vk::ColorSpaceKHR::eSrgbNonlinear);
    if (formats.empty()) {
        throw std::runtime_error("Vulkan surface advertises no swapchain image formats");
    }
    if (formats.size() == 1 && formats.front().format == vk::Format::eUndefined) {
        return {preferred.format, formats.front().colorSpace};
    }
    return std::ranges::find(formats, preferred) != formats.end() ? preferred : formats.front();
}

vk::CompositeAlphaFlagBitsKHR chooseCompositeAlpha(vk::CompositeAlphaFlagsKHR supported) {
    using Alpha = vk::CompositeAlphaFlagBitsKHR;
    for (auto alpha : {Alpha::eOpaque, Alpha::ePreMultiplied, Alpha::ePostMultiplied, Alpha::eInherit}) {
        if (supported & alpha) {
            return alpha;
        }
    }
    throw std::runtime_error("Vulkan surface advertises no composite alpha modes");
}

} // namespace

bool VulkanContext::recreateSwapchain(vk::Extent2D framebufferSize) {
    const auto physicalDevice = physicalDevice_;
    const auto surface = surface_.get();
    const auto capabilities = physicalDevice.getSurfaceCapabilitiesKHR(surface, dispatch_);
    auto extent = capabilities.currentExtent;
    if (extent.width == std::numeric_limits<std::uint32_t>::max()) {
        extent.setWidth(std::clamp(framebufferSize.width, capabilities.minImageExtent.width,
                                  capabilities.maxImageExtent.width));
        extent.setHeight(std::clamp(framebufferSize.height, capabilities.minImageExtent.height,
                                   capabilities.maxImageExtent.height));
    }
    if (extent.width == 0 || extent.height == 0) {
        return false;
    }

    const auto format = chooseFormat(physicalDevice.getSurfaceFormatsKHR(surface, dispatch_));
    const auto modes = physicalDevice.getSurfacePresentModesKHR(surface, dispatch_);
    const auto mode = std::ranges::find(modes, vk::PresentModeKHR::eMailbox) != modes.end()
        ? vk::PresentModeKHR::eMailbox : vk::PresentModeKHR::eFifo;
    auto imageCount = capabilities.minImageCount + 1;
    if (capabilities.maxImageCount != 0) {
        imageCount = std::min(imageCount, capabilities.maxImageCount);
    }

    const std::array queueFamilies{graphicsFamily_, presentFamily_};
    vk::SwapchainCreateInfoKHR info;
    info.setSurface(surface).setMinImageCount(imageCount)
        .setImageFormat(format.format).setImageColorSpace(format.colorSpace).setImageExtent(extent)
        .setImageArrayLayers(1).setImageUsage(vk::ImageUsageFlagBits::eColorAttachment)
        .setPreTransform(capabilities.currentTransform).setCompositeAlpha(chooseCompositeAlpha(capabilities.supportedCompositeAlpha))
        .setPresentMode(mode).setClipped(VK_TRUE);
    if (graphicsFamily_ != presentFamily_) {
        info.setImageSharingMode(vk::SharingMode::eConcurrent).setQueueFamilyIndices(queueFamilies);
    }

    if (swapchain_) {
        drain();
        swapchain_.reset();
    }

    const auto device = device_.get();
    auto next = std::make_unique<Swapchain>();
    next->handle = ownChild(device, device.createSwapchainKHR(info, nullptr, dispatch_), dispatch_);
    const auto images = device.getSwapchainImagesKHR(next->handle.get(), dispatch_);
    next->renderPass = createRenderPass(device, dispatch_, format.format);
    next->pipeline = createTrianglePipeline(device, dispatch_, pipelineLayout_.get(), next->renderPass.get(), extent);
    next->images.reserve(images.size());
    for (const auto image : images) {
        auto& entry = next->images.emplace_back();
        const vk::ImageSubresourceRange range(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);
        const vk::ImageViewCreateInfo view({}, image, vk::ImageViewType::e2D, format.format, {}, range);
        entry.view = ownChild(device, device.createImageView(view, nullptr, dispatch_), dispatch_);

        const std::array attachments{entry.view.get()};
        const vk::FramebufferCreateInfo framebuffer({}, next->renderPass.get(), attachments, extent.width, extent.height, 1);
        entry.framebuffer = ownChild(device, device.createFramebuffer(framebuffer, nullptr, dispatch_), dispatch_);
        entry.renderFinished = ownChild(device, device.createSemaphore({}, nullptr, dispatch_), dispatch_);
        if (presentFences_) {
            entry.presentation = ownChild(device, device.createFence({}, nullptr, dispatch_), dispatch_);
        }
    }

    const vk::CommandPoolCreateInfo pool({}, graphicsFamily_);
    next->commandPool = ownChild(device, device.createCommandPool(pool, nullptr, dispatch_), dispatch_);
    const vk::CommandBufferAllocateInfo allocate(next->commandPool.get(), vk::CommandBufferLevel::ePrimary,
                                                static_cast<std::uint32_t>(images.size()));
    next->commandBuffers = device.allocateCommandBuffers(allocate, dispatch_);

    const std::array clearValues{vk::ClearValue(vk::ClearColorValue(std::array{0.02f, 0.04f, 0.10f, 1.0f}))};
    for (std::size_t index = 0; index < images.size(); ++index) {
        const auto commands = next->commandBuffers[index];
        commands.begin(vk::CommandBufferBeginInfo{}, dispatch_);
        const vk::RenderPassBeginInfo begin(next->renderPass.get(), next->images[index].framebuffer.get(),
                                           vk::Rect2D({}, extent), clearValues);
        commands.beginRenderPass(begin, vk::SubpassContents::eInline, dispatch_);
        commands.bindPipeline(vk::PipelineBindPoint::eGraphics, next->pipeline.get(), dispatch_);
        commands.draw(3, 1, 0, 0, dispatch_);
        commands.endRenderPass(dispatch_);
        commands.end(dispatch_);
    }
    swapchain_ = std::move(next);
    return true;
}

} // namespace mosaic
