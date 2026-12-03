#include "Application.h"

namespace mosaic {

Application::Application(bool validation)
	: renderer(window.vulkanExtensions(),
		[this](vk::Instance instance) {
			return window.createSurface(instance);
		},
		validation, validationLog) {}

void Application::run() {
	while (!window.shouldClose()) {
		Window::pollEvents();

		if (window.shouldClose()) break;
		if (window.takeFramebufferResize()) {
			renderer.invalidateSwapchain();
		}

		const auto size = window.framebufferSize();
		if (window.iconified() || size.width == 0 || size.height == 0) {
			Window::waitEvents();
			continue;
		}
		
		renderer.drawFrame(size);
	}
}

}
