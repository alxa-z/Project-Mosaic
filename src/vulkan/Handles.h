#ifndef MOSAIC_HANDLES_H
#define MOSAIC_HANDLES_H

#include "vulkan/OwnedHandle.h"

#include <vulkan/vulkan.hpp>

namespace mosaic {

using Dispatch = vk::detail::DispatchLoaderDynamic;

template<class Handle>
struct RootDestroy {
	const Dispatch* dispatch{};

	void operator()(Handle object) const noexcept {
		object.destroy(nullptr, *dispatch);
	}
};

template<class Parent>
struct ChildDestroy {
	Parent parent{};
	const Dispatch* dispatch{};

	template<class Handle>
	void operator()(Handle object) const noexcept {
		parent.destroy(object, nullptr, *dispatch);
	}
};

struct DeviceMemoryFree {
	vk::Device device{};
	const Dispatch* dispatch{};

	void operator()(vk::DeviceMemory memory) const noexcept {
		device.freeMemory(memory, nullptr, *dispatch);
	}
};

template<class Handle>
using RootHandle = OwnedHandle<Handle, RootDestroy<Handle>>;

template<class Parent, class Handle>
using ChildHandle = OwnedHandle<Handle, ChildDestroy<Parent>>;

template<class Handle>
using DeviceHandle = ChildHandle<vk::Device, Handle>;

template<class Handle>
RootHandle<Handle> ownRoot(Handle object, const Dispatch& dispatch) noexcept {
	return {object, {&dispatch}};
}

template<class Parent, class Handle>
ChildHandle<Parent, Handle> ownChild(Parent parent, Handle object, const Dispatch& dispatch) noexcept {
	return {object, {parent, &dispatch}};
}

}

#endif
