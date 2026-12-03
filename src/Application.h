#ifndef MOSAIC_APPLICATION_H
#define MOSAIC_APPLICATION_H

#include "vulkan/VulkanContext.h"
#include "Window.h"

namespace mosaic {

class Application {
private:
	ValidationLog validationLog;
	Window window;
	VulkanContext renderer;

public:
	explicit Application(bool validation);
	void run();
};

}

#endif
