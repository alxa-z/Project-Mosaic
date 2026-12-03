#ifndef MOSAIC_WINDOW_H
#define MOSAIC_WINDOW_H

#include <vulkan/vulkan.hpp>

#include <span>

struct GLFWwindow;

namespace mosaic {

class Window {
private:
	GLFWwindow* window{};
	bool resized{};

public:
	Window();
	~Window() noexcept;

	Window(const Window&) = delete;
	Window& operator=(const Window&) = delete;
	Window(Window&&) = delete;
	Window& operator=(Window&&) = delete;

	[[nodiscard]] bool shouldClose() const noexcept;
	[[nodiscard]] bool iconified() const noexcept;
	[[nodiscard]] vk::Extent2D framebufferSize() const noexcept;
	[[nodiscard]] bool takeFramebufferResize() noexcept;
	[[nodiscard]] std::span<const char* const> vulkanExtensions() const;
	[[nodiscard]] vk::SurfaceKHR createSurface(vk::Instance instance) const;

	[[nodiscard]] GLFWwindow* nativeHandle() const noexcept {
		return window;
	}

	static void pollEvents() noexcept;
	static void waitEvents() noexcept;
};

}

#endif
