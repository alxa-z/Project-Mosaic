#include "vulkan/Swapchain.h"

#include "vulkan/Vertex.h"
#include "TriangleFrag.h"
#include "TriangleVert.h"

#include <array>
#include <cstddef>
#include <stdexcept>

namespace mosaic {

DeviceHandle<vk::RenderPass> createRenderPass(vk::Device device, const Dispatch& dispatch, vk::Format format) {
	using enum vk::ImageLayout;
	const std::array attachments{
		vk::AttachmentDescription(
			{},
			format,
			vk::SampleCountFlagBits::e1,
			vk::AttachmentLoadOp::eClear,
			vk::AttachmentStoreOp::eStore,
			vk::AttachmentLoadOp::eDontCare,
			vk::AttachmentStoreOp::eDontCare,
			eUndefined,
			ePresentSrcKHR
		)
	};
	
	const std::array colorReferences{vk::AttachmentReference(0, eColorAttachmentOptimal)};
	vk::SubpassDescription subpass;
	subpass.setPipelineBindPoint(vk::PipelineBindPoint::eGraphics).setColorAttachments(colorReferences);
	const std::array subpasses{subpass};

	constexpr auto colorOutput = vk::PipelineStageFlagBits::eColorAttachmentOutput;
	const std::array dependencies{
		vk::SubpassDependency(
			VK_SUBPASS_EXTERNAL,
			0,
			colorOutput,
			colorOutput,
			{},
			vk::AccessFlagBits::eColorAttachmentWrite
		)
	};

	const vk::RenderPassCreateInfo info({}, attachments, subpasses, dependencies);
	return ownChild(device, device.createRenderPass(info, nullptr, dispatch), dispatch);
}

DeviceHandle<vk::Pipeline> createTrianglePipeline(vk::Device device, const Dispatch& dispatch,
	vk::PipelineLayout layout, vk::RenderPass renderPass, vk::Extent2D extent) {
	const vk::ShaderModuleCreateInfo vertexInfo({}, sizeof(shaders::triangleVert), shaders::triangleVert);
	const vk::ShaderModuleCreateInfo fragmentInfo({}, sizeof(shaders::triangleFrag), shaders::triangleFrag);
	const auto vertex = ownChild(device, device.createShaderModule(vertexInfo, nullptr, dispatch), dispatch);
	const auto fragment = ownChild(device, device.createShaderModule(fragmentInfo, nullptr, dispatch), dispatch);
	const std::array stages{
		vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eVertex, vertex.get(), "main"),
		vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eFragment, fragment.get(), "main")
	};

	const std::array bindings{vk::VertexInputBindingDescription(0, sizeof(Vertex), vk::VertexInputRate::eVertex)};
	const std::array attributes{
		vk::VertexInputAttributeDescription(0, 0, vk::Format::eR32G32Sfloat, offsetof(Vertex, position)),
		vk::VertexInputAttributeDescription(1, 0, vk::Format::eR32G32B32Sfloat, offsetof(Vertex, color))
	};

	const vk::PipelineVertexInputStateCreateInfo vertexInput({}, bindings, attributes);
	const vk::PipelineInputAssemblyStateCreateInfo assembly({}, vk::PrimitiveTopology::eTriangleList);
	const std::array viewports{
		vk::Viewport(
			0.0f,
			0.0f,
			static_cast<float>(extent.width),
			static_cast<float>(extent.height),
			0.0f,
			1.0f
		)
	};

	const std::array scissors{vk::Rect2D({}, extent)};
	const vk::PipelineViewportStateCreateInfo viewport({}, viewports, scissors);
	vk::PipelineRasterizationStateCreateInfo rasterizer;
	rasterizer.setPolygonMode(vk::PolygonMode::eFill)
		.setCullMode(vk::CullModeFlagBits::eNone)
		.setLineWidth(1.0f);

	const vk::PipelineMultisampleStateCreateInfo multisample({}, vk::SampleCountFlagBits::e1);
	using Color = vk::ColorComponentFlagBits;
	vk::PipelineColorBlendAttachmentState blendAttachment;
	blendAttachment.setColorWriteMask(Color::eR | Color::eG | Color::eB | Color::eA);
	const std::array blendAttachments{blendAttachment};
	vk::PipelineColorBlendStateCreateInfo blend;
	blend.setAttachments(blendAttachments);

	vk::GraphicsPipelineCreateInfo info;
	info.setStages(stages)
		.setPVertexInputState(&vertexInput)
		.setPInputAssemblyState(&assembly)
		.setPViewportState(&viewport)
		.setPRasterizationState(&rasterizer)
		.setPMultisampleState(&multisample)
		.setPColorBlendState(&blend)
		.setLayout(layout)
		.setRenderPass(renderPass)
		.setSubpass(0);

	// Adopt any returned handle before handling a partial pipeline creation failure.
	vk::Pipeline handle;
	const auto result = device.createGraphicsPipelines({}, 1, &info, nullptr, &handle, dispatch);
	auto pipeline = ownChild(device, handle, dispatch);
	if (result != vk::Result::eSuccess) {
		throw std::runtime_error("createGraphicsPipelines failed: " + vk::to_string(result));
	}

	return pipeline;
}

}
