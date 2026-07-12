#include <cstddef>
#include <cstdint>
#include <span>

#include "lob/moldudp64.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                       std::size_t size) {
  lob::moldudp64::Sequencer sequencer;
  const auto* bytes=reinterpret_cast<const std::byte*>(data);
  (void)sequencer.consume(std::span<const std::byte>(bytes,size),
      [](std::uint64_t,std::span<const std::byte>){},
      [](const lob::moldudp64::Gap&gap){
        (void)lob::moldudp64::encode_request(
            gap.session,gap.expected,
            static_cast<std::uint16_t>(gap.missing>65'534?65'534:gap.missing));
      });
  return 0;
}
