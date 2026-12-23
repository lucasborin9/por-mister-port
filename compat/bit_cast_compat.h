// Force-included into every C++ file of the MiSTer armhf build (see cmake/mister-armhf.cmake).
// Debian bullseye's libstdc++ 10 has <bit> but no std::bit_cast (added in GCC 11).
// clang provides __builtin_bit_cast, which is what newer libstdc++ uses internally.
#pragma once
#ifdef __cplusplus
#include <bit>
#if !defined(__cpp_lib_bit_cast)
#include <type_traits>
namespace std {
template <class To, class From>
[[nodiscard]] constexpr To bit_cast(const From& from) noexcept {
    static_assert(sizeof(To) == sizeof(From), "bit_cast requires equal sizes");
    static_assert(is_trivially_copyable_v<To> && is_trivially_copyable_v<From>,
                  "bit_cast requires trivially copyable types");
    return __builtin_bit_cast(To, from);
}
}  // namespace std
#endif
#endif
