#pragma once

#include <type_traits>
#include <utility>

namespace mosaic {

// A non-null handle is owned. The caller must retire all GPU work before release.
template<class Handle, class Destroy>
class OwnedHandle {
    static_assert(std::is_nothrow_move_constructible_v<Destroy>);
    static_assert(std::is_nothrow_move_assignable_v<Destroy>);
    static_assert(std::is_nothrow_invocable_v<const Destroy&, Handle>);

public:
    OwnedHandle() noexcept = default;
    OwnedHandle(Handle handle, Destroy destroy) noexcept
        : destroy_(std::move(destroy)), handle_(handle) {}

    ~OwnedHandle() noexcept { reset(); }

    OwnedHandle(const OwnedHandle&) = delete;
    OwnedHandle& operator=(const OwnedHandle&) = delete;

    OwnedHandle(OwnedHandle&& other) noexcept
        : destroy_(std::move(other.destroy_)), handle_(std::exchange(other.handle_, Handle{})) {}

    OwnedHandle& operator=(OwnedHandle&& other) noexcept {
        if (this != &other) {
            reset();
            destroy_ = std::move(other.destroy_);
            handle_ = std::exchange(other.handle_, Handle{});
        }
        return *this;
    }

    [[nodiscard]] Handle get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return static_cast<bool>(handle_); }

    void reset() noexcept {
        if (const auto handle = std::exchange(handle_, Handle{})) {
            destroy_(handle);
        }
    }

private:
    Destroy destroy_{};
    Handle handle_{};
};

} // namespace mosaic
