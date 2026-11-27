#include "application.hpp"

namespace mosaic {

Application::Application(bool validation)
    : renderer_(window_.vulkanExtensions(), [this](vk::Instance instance) {
          return window_.createSurface(instance);
      }, validation, validationLog_) {}

void Application::run() {
    while (!window_.shouldClose()) {
        Window::pollEvents();
        if (window_.shouldClose()) {
            break;
        }
        if (window_.takeFramebufferResize()) {
            renderer_.invalidateSwapchain();
        }
        const auto size = window_.framebufferSize();
        if (window_.iconified() || size.width == 0 || size.height == 0) {
            Window::waitEvents();
            continue;
        }
        renderer_.drawFrame(size);
    }
}

} // namespace mosaic
