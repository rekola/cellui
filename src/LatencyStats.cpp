#include <cellui/LatencyStats.h>

#include <algorithm>
#include <bit>
#include <cstdio>

namespace cellui {

namespace {

// Eight buckets for each doubling, and one for each microsecond below sixteen.
constexpr int kSubBits = 3;
constexpr size_t kSub = size_t{1} << kSubBits;
constexpr size_t kBuckets = 40 * kSub;

size_t bucketOf(uint64_t us) {
  if (us < kSub) return static_cast<size_t>(us);
  const int shift = std::bit_width(us) - 1 - kSubBits;
  return std::min(kBuckets - 1, static_cast<size_t>(shift + 1) * kSub + static_cast<size_t>((us >> shift) - kSub));
}

int64_t upperEnd(size_t bucket) {
  if (bucket < kSub) return static_cast<int64_t>(bucket);
  const size_t shift = bucket / kSub - 1;
  return static_cast<int64_t>(((bucket % kSub + kSub + 1) << shift) - 1);
}

struct Histogram {
  std::array<std::atomic<uint64_t>, kBuckets> buckets{};
  std::atomic<int64_t> max{0};
};

Histogram & histogram(Latency kind) {
  static std::array<Histogram, kLatencyCount> all;
  return all[static_cast<size_t>(kind)];
}

}  // namespace

void LatencyStats::add(Latency kind, Clock::duration time) {
  if (!enabled() || kind == Latency::COUNT) return;
  const int64_t us = std::max<int64_t>(0, std::chrono::duration_cast<std::chrono::microseconds>(time).count());
  Histogram & h = histogram(kind);
  h.buckets[bucketOf(static_cast<uint64_t>(us))].fetch_add(1, std::memory_order_relaxed);
  int64_t before = h.max.load(std::memory_order_relaxed);
  while (us > before && !h.max.compare_exchange_weak(before, us, std::memory_order_relaxed)) { }
}

LatencyStats::Summary LatencyStats::summary(Latency kind) {
  Summary s;
  if (kind == Latency::COUNT) return s;
  const Histogram & h = histogram(kind);
  std::array<uint64_t, kBuckets> counts{};
  for (size_t i = 0; i < kBuckets; i++) s.count += counts[i] = h.buckets[i].load(std::memory_order_relaxed);
  s.max = h.max.load(std::memory_order_relaxed);
  auto quantile = [&](uint64_t percent) {
    const uint64_t rank = (s.count * percent + 99) / 100;
    uint64_t seen = 0;
    for (size_t i = 0; i < kBuckets; i++) {
      seen += counts[i];
      if (seen >= rank) return i + 1 == kBuckets ? s.max : std::min(s.max, upperEnd(i));
    }
    return s.max;
  };
  if (s.count) s.median = quantile(50), s.p99 = quantile(99);
  return s;
}

std::string LatencyStats::report() {
  std::string out;
  for (size_t i = 0; i < kLatencyCount; i++) {
    const auto kind = static_cast<Latency>(i);
    const Summary s = summary(kind);
    if (!s.count) continue;
    char line[160];
    std::snprintf(line, sizeof line, "%s count=%llu median_us=%lld p99_us=%lld max_us=%lld\n", latencyName(kind), static_cast<unsigned long long>(s.count),
                  static_cast<long long>(s.median), static_cast<long long>(s.p99), static_cast<long long>(s.max));
    out += line;
  }
  return out;
}

void LatencyStats::reset() {
  for (size_t i = 0; i < kLatencyCount; i++) {
    Histogram & h = histogram(static_cast<Latency>(i));
    for (auto & bucket : h.buckets) bucket.store(0, std::memory_order_relaxed);
    h.max.store(0, std::memory_order_relaxed);
  }
}

InputLatency::InputLatency(LatencyStats::Clock::time_point collected) : collected_(collected), previous_(current()) {
  LatencyStats::addSince(Latency::INPUT, collected);
  current() = this;
}

const InputLatency *& InputLatency::current() {
  static thread_local const InputLatency * event = nullptr;
  return event;
}

}  // namespace cellui
