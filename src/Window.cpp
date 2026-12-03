#include "Window.h"

#include <GLFW/glfw3.h>

#include <cstdio>
#include <stdexcept>
#include <utility>

namespace mosaic {

	Window::Window() {
		glfwSetErrorCallback([](int code, const char* description) {
			std::fprintf(stderr, "[GLFW] %d: %s\n", code, description);
		});

		if (!glfwInit()) {
			throw std::runtime_error("Failed to initialize GLFW");
		}

		glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
		glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
		window = glfwCreateWindow(1280, 720, "Project Mosaic", nullptr, nullptr);
		if (!window) {
			glfwTerminate();
			throw std::runtime_error("Failed to create the Project Mosaic window");
		}

		glfwSetWindowUserPointer(window, this);
		glfwSetFramebufferSizeCallback(window, [](GLFWwindow* window, int, int) {
			static_cast<Window*>(glfwGetWindowUserPointer(window))->resized = true;
		});

		glfwSetWindowIconifyCallback(window, [](GLFWwindow* window, int) {
			static_cast<Window*>(glfwGetWindowUserPointer(window))->resized = true;
		});
	}

	Window::~Window() noexcept {
		glfwDestroyWindow(window);
		glfwTerminate();
	}

	bool Window::shouldClose() const noexcept {
		return glfwWindowShouldClose(window) == GLFW_TRUE;
	}

	bool Window::iconified() const noexcept {
		return glfwGetWindowAttrib(window, GLFW_ICONIFIED) == GLFW_TRUE;
	}

	vk::Extent2D Window::framebufferSize() const noexcept {
		int width{}, height{};
		glfwGetFramebufferSize(window, &width, &height);
		return {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
	}

	bool Window::takeFramebufferResize() noexcept {
		return std::exchange(resized, false);
	}

	std::span<const char* const> Window::vulkanExtensions() const {
		std::uint32_t count{};
		const auto extensions = glfwGetRequiredInstanceExtensions(&count);
		if (!extensions || count == 0) {
			throw std::runtime_error("GLFW could not find the Vulkan WSI extensions for this window system");
		}

		return {extensions, count};
	}

	vk::SurfaceKHR Window::createSurface(vk::Instance instance) const {
		VkSurfaceKHR surface = VK_NULL_HANDLE;
		const auto result = static_cast<vk::Result>(
			glfwCreateWindowSurface(static_cast<VkInstance>(instance), window, nullptr, &surface));
		if (result != vk::Result::eSuccess) {
			throw std::runtime_error("glfwCreateWindowSurface failed: " + vk::to_string(result));
		}
		
		return vk::SurfaceKHR(surface);
	}

	void Window::pollEvents() noexcept {
		glfwPollEvents();
	}

	void Window::waitEvents() noexcept {
		glfwWaitEvents();
	}

}
