#pragma once
#include <algorithm>
#include <cstddef>

// The owning sensor service serializes all access. Peeking does not release
// samples: a network failure must not consume an unsent batch.
template <size_t Capacity> class SampleRing {
  float values_[Capacity] = {};
  size_t head_ = 0, count_ = 0, highWater_ = 0;

public:
  void reset() {
    head_ = count_ = highWater_ = 0;
  }
  bool push(float value) {
    if (count_ == Capacity)
      return false;
    values_[(head_ + count_) % Capacity] = value;
    highWater_ = std::max(highWater_, ++count_);
    return true;
  }
  size_t peek(float *out, size_t limit) const {
    const size_t n = std::min(limit, count_);
    for (size_t i = 0; i < n; i++)
      out[i] = values_[(head_ + i) % Capacity];
    return n;
  }
  bool consume(size_t n) {
    if (n > count_)
      return false;
    head_ = (head_ + n) % Capacity;
    count_ -= n;
    return true;
  }
  size_t size() const {
    return count_;
  }
  size_t highWater() const {
    return highWater_;
  }
};
