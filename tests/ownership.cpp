#include "vulkan/owned_handle.hpp"

#include <array>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace {

struct Trace {
    std::array<int, 8> destroyed{};
    std::size_t count{};
};

struct RecordDestruction {
    Trace* trace{};
    void operator()(int handle) const noexcept { trace->destroyed.at(trace->count++) = handle; }
};

using Handle = mosaic::OwnedHandle<int, RecordDestruction>;
static_assert(!std::is_copy_constructible_v<Handle>);
static_assert(!std::is_copy_assignable_v<Handle>);
static_assert(std::is_nothrow_move_constructible_v<Handle>);
static_assert(std::is_nothrow_move_assignable_v<Handle>);
static_assert(std::is_nothrow_destructible_v<Handle>);

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void testTransfer() {
    Trace trace;
    Trace replacementTrace;
    {
        Handle original(1, {&trace});
        Handle moved(std::move(original));
        check(!original && moved.get() == 1, "Move construction failed to transfer ownership");
        Handle replaced(2, {&replacementTrace});
        replaced = std::move(moved);
        check(!moved && replaced.get() == 1, "Move assignment failed to transfer ownership");
        check(replacementTrace.count == 1 && replacementTrace.destroyed[0] == 2,
              "Move assignment failed to destroy the previous handle using its original parent");
        replaced.reset();
        replaced.reset();
    }
    check(trace.count == 1 && trace.destroyed[0] == 1, "Transferred handle was not destroyed exactly once");
    check(replacementTrace.count == 1, "Replaced handle was destroyed twice");
}

void testPartialConstruction() {
    Trace trace;
    struct InitializationFailed {};
    struct Resources {
        Handle parent;
        Handle child;
        explicit Resources(Trace& trace) : parent(1, {&trace}), child(2, {&trace}) {
            throw InitializationFailed{};
        }
    };
    try {
        const Resources resources(trace);
        throw std::runtime_error("Expected construction to fail");
    } catch (const InitializationFailed&) {
        check(trace.count == 2 && trace.destroyed[0] == 2 && trace.destroyed[1] == 1,
              "Partial initialization did not unwind child before parent");
    }
}

} // namespace

int main() {
    try {
        testTransfer();
        testPartialConstruction();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
