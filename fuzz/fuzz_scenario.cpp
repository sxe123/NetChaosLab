#include "netchaos/scenario.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

constexpr std::size_t max_fuzz_input_bytes = 1024U * 1024U;

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
    if (size > max_fuzz_input_bytes) return 0;

    std::string input;
    if (size != 0U) {
        input.assign(reinterpret_cast<const char*>(data), size);
    }

    try {
        (void)netchaos::parse_scenario_json(input);
    } catch (const std::invalid_argument&) {
        // Invalid scenarios are expected; crashes and sanitizer findings are not.
    }
    return 0;
}
