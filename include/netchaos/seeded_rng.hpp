#pragma once
#include <cstdint>
#include <limits>
namespace netchaos {
class SeededRng {
public:
 explicit SeededRng(std::uint64_t seed=0x853c49e6748fea9bULL,std::uint64_t stream=0xda3e39cb94b95bdbULL) noexcept {
  increment_=(stream<<1U)|1U; (void)next_u32(); state_+=seed; (void)next_u32();
 }
 [[nodiscard]] std::uint32_t next_u32() noexcept {
  const std::uint64_t old=state_; state_=old*6364136223846793005ULL+increment_;
  const auto x=static_cast<std::uint32_t>(((old>>18U)^old)>>27U);
  const auto r=static_cast<std::uint32_t>(old>>59U);
  return (x>>r)|(x<<((0U-r)&31U));
 }
 [[nodiscard]] double unit_interval() noexcept { return static_cast<double>(next_u32())/(static_cast<double>(std::numeric_limits<std::uint32_t>::max())+1.0); }
 [[nodiscard]] std::uint64_t state() const noexcept { return state_; }
private: std::uint64_t state_{0},increment_{0};
};
}
