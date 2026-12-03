#ifndef MOSAIC_OWNEDHANDLE_H
#define MOSAIC_OWNEDHANDLE_H

#include <type_traits>
#include <utility>

namespace mosaic {

// A non-null handle is owned. The caller must retire all GPU work before release.
template<class Handle, class Destroy>
class OwnedHandle {
private:
	static_assert(std::is_nothrow_move_constructible_v<Destroy>);
	static_assert(std::is_nothrow_move_assignable_v<Destroy>);
	static_assert(std::is_nothrow_invocable_v<const Destroy&, Handle>);

	Destroy destroy{};
	Handle handle{};

public:
	OwnedHandle() noexcept = default;

	OwnedHandle(Handle handle, Destroy destroy) noexcept : destroy(std::move(destroy)), handle(handle) {}

	~OwnedHandle() noexcept {
		reset();
	}

	OwnedHandle(const OwnedHandle&) = delete;
	OwnedHandle& operator=(const OwnedHandle&) = delete;

	OwnedHandle(OwnedHandle&& other) noexcept
		: destroy(std::move(other.destroy)), handle(std::exchange(other.handle, Handle{})) {}

	OwnedHandle& operator=(OwnedHandle&& other) noexcept {
		if (this != &other) {
			reset();
			destroy = std::move(other.destroy);
			handle = std::exchange(other.handle, Handle{});
		}
		return *this;
	}

	[[nodiscard]] Handle get() const noexcept {
		return handle;
	}

	[[nodiscard]] const Destroy& getDeleter() const noexcept {
		return destroy;
	}

	explicit operator bool() const noexcept {
		return static_cast<bool>(handle);
	}

	void reset() noexcept {
		if (const auto released = std::exchange(handle, Handle{})) {
			destroy(released);
		}
	}
};

}

#endif
