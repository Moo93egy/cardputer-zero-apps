// SPDX-License-Identifier: MIT
// Helpers that wipe secret memory before it is released.
#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <string>
#include <vector>

namespace kdbx {

// Overwrites memory in a way the compiler may not optimise away.
void secure_wipe(void* data, std::size_t size);

// Allocator that wipes every block before handing it back to the heap.
template <typename T>
struct WipingAllocator {
    using value_type = T;
    WipingAllocator() noexcept = default;
    template <typename U>
    WipingAllocator(const WipingAllocator<U>&) noexcept {}

    T* allocate(std::size_t n) {
        if (n > std::numeric_limits<std::size_t>::max() / sizeof(T)) throw std::bad_alloc();
        return static_cast<T*>(::operator new(n * sizeof(T)));
    }
    void deallocate(T* p, std::size_t n) noexcept {
        secure_wipe(p, n * sizeof(T));
        ::operator delete(p);
    }
    template <typename U>
    bool operator==(const WipingAllocator<U>&) const noexcept { return true; }
    template <typename U>
    bool operator!=(const WipingAllocator<U>&) const noexcept { return false; }
};

using Bytes = std::vector<uint8_t>;
// Byte buffer for keys and decrypted data; wiped when it grows or is destroyed.
using SecureBytes = std::vector<uint8_t, WipingAllocator<uint8_t>>;

// Wipes the whole capacity of a string (including any small-string buffer) and empties it.
inline void wipe_string(std::string& s) {
    if (s.capacity() > 0) secure_wipe(&s[0], s.capacity());
    s.clear();
}

template <typename V>
inline void wipe_vector(V& v) {
    if (v.capacity() > 0) secure_wipe(v.data(), v.capacity() * sizeof(typename V::value_type));
    v.clear();
}

}  // namespace kdbx
