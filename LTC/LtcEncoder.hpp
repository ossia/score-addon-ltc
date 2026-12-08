#pragma once
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <ossia/sync/smpte.hpp>

#include <cstdint>
#include <vector>

struct LTCEncoder;

namespace ao
{
/**
 * LTC to audio: the one encoder of the LTC endpoints and of the LTC Generator.
 * It writes the timeline at the speed it plays, backwards too, one byte at a
 * time, and starts on a byte boundary after a locate, with the silence that
 * puts it where the position is. Drop frames are counted as they are.
 */
class ltc_encoder
{
public:
  ltc_encoder() = default;
  ~ltc_encoder();
  ltc_encoder(const ltc_encoder&) = delete;
  ltc_encoder& operator=(const ltc_encoder&) = delete;

  //! Allocates, for every frame rate at this sample rate
  bool prepare(double sample_rate, ossia::sync::frame_rate rate, double level_dbfs);
  [[nodiscard]] bool prepared() const noexcept { return m_encoder != nullptr; }
  [[nodiscard]] double sample_rate() const noexcept { return m_sample_rate; }
  [[nodiscard]] ossia::sync::frame_rate rate() const noexcept { return m_rate; }

  //! Real-time safe: the rate of the frames from the next locate on
  void set_rate(ossia::sync::frame_rate rate) noexcept;

  //! The next sample is at `seconds`, from 0, playing at `speed`
  void locate(double seconds, double speed = 1.) noexcept;
  void stop() noexcept { m_running = false; }
  [[nodiscard]] bool running() const noexcept { return m_running; }

  //! Where the next sample is
  [[nodiscard]] double position() const noexcept;

  //! `frames` samples from -1 to 1 of the timeline playing at `speed` seconds
  //! per second; silence when stopped. Below a tenth of the speed, LTC is not
  //! readable: it holds still.
  template <typename T>
  void generate(T* out, int frames, double speed = 1.) noexcept
  {
    for(int i = 0; i < frames; i++)
      out[i] = T(next(speed));
  }

  //! The slowest speed it writes
  static constexpr double min_speed = 0.1;

private:
  float next(double speed) noexcept;
  void encode_byte(double speed) noexcept;

  LTCEncoder* m_encoder{};
  double m_sample_rate{};
  ossia::sync::frame_rate m_rate{ossia::sync::frame_rate::fps_25};
  std::vector<float> m_byte_samples;
  std::size_t m_byte_pos{};
  //! The byte boundary the next byte starts at, in bytes from 0
  int64_t m_boundary{};
  int64_t m_loaded_frame{-1};
  int64_t m_silence{};
  double m_position{};
  bool m_running{};
};
}
