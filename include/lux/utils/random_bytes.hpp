#pragma once

#include <cstddef>
#include <vector>

namespace lux {

/**
 * @brief Generate cryptographically secure random bytes from the operating system's CSPRNG.
 *
 * Uses BCryptGenRandom on Windows, arc4random_buf on Apple platforms and getrandom elsewhere, so the output is
 * suitable for keys, nonces, tokens and salts.
 *
 * @param count The number of random bytes to generate.
 * @return A vector containing the generated random bytes.
 * @throws lux::formatted_exception if the operating system cannot provide random bytes.
 */
[[nodiscard]] std::vector<std::byte> random_bytes(std::size_t count);

} // namespace lux
