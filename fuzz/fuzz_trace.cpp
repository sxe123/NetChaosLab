#include "netchaos/trace.hpp"

#include <cstddef>
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

constexpr std::size_t max_fuzz_input_bytes = 64U * 1024U * 1024U;

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
    if (size > max_fuzz_input_bytes) {
        return 0;
    }

    std::string bytes;
    if (size != 0U) {
        bytes.assign(reinterpret_cast<const char*>(data), size);
    }

    std::istringstream input{std::move(bytes)};
    try {
        const auto events = netchaos::read_jsonl(input);
        (void)events;
    } catch (const std::invalid_argument&) {
        // Invalid inputs are expected; crashes, sanitizer findings, and hangs
        // are what the fuzzer is intended to discover.
    } catch (const std::runtime_error&) {
        // Stream failures are also non-crashing parser outcomes.
    }

    return 0;
}
