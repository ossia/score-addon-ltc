#pragma once
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <ossia/sync/smpte.hpp>
#include <ossia/sync/source.hpp>

#include <cstdint>
#include <optional>

struct LTCDecoder;
struct LTCFrameExt;

namespace ao
{
//! A decoded LTC frame.
struct ltc_frame
{
  ossia::sync::smpte_time time{};
  //! The clock it gives: where the frame ends, and when that was on the host
  ossia::sync::source_sample sample{};
  bool reverse{};
  bool drop_frame{};
  float volume_dbfs{-96.f};
};

/**
 * LTC from audio, with the host time each frame ended at: the one decoder of
 * the LTC endpoints and of the LTC Input process.
 */
class ltc_decoder
{
public:
  ltc_decoder() = default;
  ~ltc_decoder();
  ltc_decoder(const ltc_decoder&) = delete;
  ltc_decoder& operator=(const ltc_decoder&) = delete;

  //! `rate`: the frame rate, or nullopt to tell it from the frames. Allocates.
  bool prepare(double sample_rate, std::optional<ossia::sync::frame_rate> rate, int queue = 32);
  [[nodiscard]] bool prepared() const noexcept { return m_decoder != nullptr; }
  //! Real-time safe: the frame rate of the frames to come, or nullopt to tell it
  void set_rate(std::optional<ossia::sync::frame_rate> rate) noexcept { m_rate = rate; }
  [[nodiscard]] double sample_rate() const noexcept { return m_sample_rate; }

  //! `host_ns`: when the first frame of `data` came in. Calls f(ltc_frame) per frame.
  template <typename T, typename F>
  void decode(const T* data, int frames, int64_t host_ns, F&& f) noexcept
  {
    const int64_t start = m_in_position;
    write(data, frames);
    ltc_frame out;
    while(read(start, host_ns, out))
      f(out);
  }

private:
  void write(const float* data, int frames) noexcept;
  void write(const double* data, int frames) noexcept;
  bool read(int64_t start, int64_t host_ns, ltc_frame& out) noexcept;
  bool accept(LTCFrameExt& f, int64_t start, int64_t host_ns, ltc_frame& out) noexcept;

  LTCDecoder* m_decoder{};
  double m_sample_rate{};
  std::optional<ossia::sync::frame_rate> m_rate;
  int64_t m_in_position{};
  int64_t m_last_end{-1};
  ossia::sync::smpte_time m_last{};
  bool m_has_last{};
  //! A frame away from the last one: kept until the next one confirms it
  int64_t m_candidate{};
  bool m_has_candidate{};
  int m_second{-1};
  int m_last_frame{};
  int m_detected_fps{};
};
}
