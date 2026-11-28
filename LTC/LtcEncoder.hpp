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
 * It starts on a frame boundary after a locate, with the silence that puts the
 * frame's start where the position is, and counts drop frames as they are.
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

  //! The next sample is at `seconds`, from 0
  void locate(double seconds) noexcept;
  void stop() noexcept { m_running = false; }
  [[nodiscard]] bool running() const noexcept { return m_running; }

  //! Where the next sample is
  [[nodiscard]] double position() const noexcept;

  //! `frames` samples from -1 to 1, the encoder running; silence otherwise
  template <typename T>
  void generate(T* out, int frames) noexcept
  {
    for(int i = 0; i < frames; i++)
      out[i] = T(next());
  }

private:
  float next() noexcept;
  void encode_frame() noexcept;

  LTCEncoder* m_encoder{};
  double m_sample_rate{};
  ossia::sync::frame_rate m_rate{ossia::sync::frame_rate::fps_25};
  std::vector<float> m_frame;
  std::size_t m_frame_pos{};
  int64_t m_frame_index{};
  int64_t m_silence{};
  bool m_running{};
};
}
