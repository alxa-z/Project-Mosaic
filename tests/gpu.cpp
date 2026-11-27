#include "vulkan/context.hpp"
#include "window.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace std::chrono_literals;

void render(mosaic::Window& window, mosaic::VulkanContext& renderer, bool expectRecreation) {
    auto frames = 0;
    bool recreated = false;
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (frames < 20 && std::chrono::steady_clock::now() < deadline) {
        mosaic::Window::pollEvents();
        if (window.takeFramebufferResize()) {
            renderer.invalidateSwapchain();
        }
        const auto result = renderer.drawFrame(window.framebufferSize());
        frames += result.presented ? 1 : 0;
        recreated = recreated || result.recreated;
    }
    if (frames != 20 || (expectRecreation && !recreated)) {
        throw std::runtime_error("Expected 20 successful presentations and the requested swapchain recreation");
    }
}

void checkZeroExtent(mosaic::VulkanContext& renderer) {
    renderer.invalidateSwapchain();
    const auto paused = renderer.drawFrame(vk::Extent2D{});
    if (paused.presented || paused.recreated) {
        throw std::runtime_error("Zero-sized framebuffer did not pause rendering");
    }
}

bool waitIconified(const mosaic::Window& window, bool expected) {
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (window.iconified() != expected && std::chrono::steady_clock::now() < deadline) {
        glfwWaitEventsTimeout(0.02);
    }
    return window.iconified() == expected;
}

} // namespace

int main(int argc, char** argv) {
    const std::string_view mode = argc == 2 ? argv[1] : "";
    try {
        mosaic::ValidationLog log;
        bool skipped = false;
        {
            mosaic::Window window;
            const bool wayland = glfwGetPlatform() == GLFW_PLATFORM_WAYLAND;
            std::cout << "GLFW backend: " << (wayland ? "Wayland" : "X11") << '\n';
            if (mode.empty()) {
                struct SurfaceCreationFailed {};
                try {
                    const mosaic::VulkanContext incomplete(window.vulkanExtensions(),
                        [](vk::Instance) -> vk::SurfaceKHR { throw SurfaceCreationFailed{}; }, true, log);
                    throw std::runtime_error("Expected the injected surface initializer to fail");
                } catch (const SurfaceCreationFailed&) {
                    // Instance and debug messenger must both unwind before creating the next context.
                }
            }

            mosaic::VulkanContext renderer(window.vulkanExtensions(),
                [&window](vk::Instance instance) { return window.createSurface(instance); }, true, log);
            render(window, renderer, true);

            if (mode.empty()) {
                checkZeroExtent(renderer);
                render(window, renderer, true);
            } else if (mode == "resize") {
                for (const auto width : {640, 1000, 1280}) {
                    int windowWidth{}, windowHeight{};
                    glfwGetWindowSize(window.nativeHandle(), &windowWidth, &windowHeight);
                    if (windowWidth == width && windowHeight == width * 9 / 16) {
                        continue;
                    }
                    const auto before = window.framebufferSize();
                    glfwSetWindowSize(window.nativeHandle(), width, width * 9 / 16);
                    const auto deadline = std::chrono::steady_clock::now() + 3s;
                    while (window.framebufferSize() == before && std::chrono::steady_clock::now() < deadline) {
                        glfwWaitEventsTimeout(0.02);
                    }
                    if (window.framebufferSize() == before) {
                        if (wayland) {
                            std::cerr << "Wayland compositor did not grant the requested resize\n";
                            skipped = true;
                            break;
                        }
                        throw std::runtime_error("Framebuffer did not resize");
                    }
                    render(window, renderer, true);
                }
            } else if (mode == "minimize") {
                if (wayland) {
                    std::cerr << "Wayland does not provide programmatic minimize and restore through GLFW\n";
                    skipped = true;
                } else {
                    glfwIconifyWindow(window.nativeHandle());
                    if (!waitIconified(window, true)) {
                        std::cerr << "Window manager did not iconify the window\n";
                        skipped = true;
                    } else {
                        checkZeroExtent(renderer);
                        glfwRestoreWindow(window.nativeHandle());
                        if (!waitIconified(window, false)) {
                            throw std::runtime_error("Window did not restore");
                        }
                        render(window, renderer, true);
                    }
                }
            }
            glfwSetWindowShouldClose(window.nativeHandle(), GLFW_TRUE);
            if (!window.shouldClose()) {
                throw std::runtime_error("Window did not request shutdown");
            }
        }
        const auto errors = log.errors.load();
        const auto warnings = log.warnings.load();
        std::cout << "Vulkan validation: " << errors << " errors, " << warnings << " warnings\n";
        if (errors != 0 || warnings != 0) {
            return 1;
        }
        return skipped ? 77 : 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
