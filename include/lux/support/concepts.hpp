#pragma once

#include <concepts>
#include <type_traits>

namespace lux {

/**
 * @brief Concept to check if a type is trivially copyable for binary serialization.
 */
template <typename T>
concept trivially_copyable = std::is_trivially_copyable_v<T>;

/**
 * @brief Concept to check if a type can be written as raw bytes for binary serialization.
 *
 * Pointers are excluded: their bytes are an address, not the data they point to.
 */
template <typename T>
concept binary_writable = trivially_copyable<T> && !std::is_pointer_v<T> && !std::is_member_pointer_v<T> &&
                          !std::is_null_pointer_v<T>;

/**
 * @brief Concept to check if a type is an enum with a fixed underlying type, such as `enum class e` or
 * `enum e : std::uint8_t`.
 *
 * Only such an enum can be direct-list-initialized from a value of its underlying type.
 */
template <typename T>
concept enum_with_fixed_underlying_type = std::is_enum_v<T> && requires { T{std::underlying_type_t<T>{}}; };

/**
 * @brief Concept to check if a type can be read back from raw bytes for binary deserialization.
 *
 * Enums without a fixed underlying type are excluded: their range is narrower than their storage, so arbitrary bytes
 * can form an invalid value. An enum with a fixed underlying type accepts every value of that type.
 */
template <typename T>
concept binary_readable = binary_writable<T> && (!std::is_enum_v<T> || enum_with_fixed_underlying_type<T>);

/**
 * @brief Concept to check if a type can be read back from raw bytes and is default constructible.
 */
template <typename T>
concept trivially_readable = binary_readable<T> && std::default_initializable<T>;

/**
 * @brief Concept to check if a type is an rvalue reference.
 */
template <typename T>
concept rvalue = std::is_rvalue_reference_v<T&&>;

} // namespace lux