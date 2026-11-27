#pragma once

#include "vulkan/context.hpp"
#include "window.hpp"

namespace mosaic {

class Application {
public:
    explicit Application(bool validation);
    void run();

private:
    ValidationLog validationLog_;
    Window window_;
    VulkanContext renderer_;
};

} // namespace mosaic
