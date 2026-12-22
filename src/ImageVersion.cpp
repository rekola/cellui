#include <cellui/Image.h>

#include <atomic>

namespace cellui {

uint64_t nextImageVersion() {
  static std::atomic<uint64_t> version{ 0 };
  return version.fetch_add(1, std::memory_order_relaxed) + 1;
}

}  // namespace cellui
