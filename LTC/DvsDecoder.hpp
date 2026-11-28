#pragma once
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <ossia/sync/source.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

extern "C" {
struct timecoder;
struct timecode_def;
}

namespace ao
{
//! What the record says after a block.
struct dvs_reading
{
  //! Milliseconds on the record, -1 when it cannot tell
  int position_ms{-1};
  //! Seconds since the position was read, at the pitch
  double when{};
  double pitch{};
};

/**
 * Control vinyl read with xwax: the one decoder of the DVS endpoints and of
 * the XWax DVS process.
 */
class dvs_decoder
{
public:
  dvs_decoder();
  ~dvs_decoder();
  dvs_decoder(const dvs_decoder&) = delete;
  dvs_decoder& operator=(const dvs_decoder&) = delete;

  //! Off the audio thread: builds the record's lookup table
  bool prepare(
      const char* vinyl, bool rpm_45, bool legacy_pitch, double sample_rate,
      int max_block = 16384);
  [[nodiscard]] bool prepared() const noexcept { return m_def != nullptr; }
  [[nodiscard]] double sample_rate() const noexcept { return m_sample_rate; }

  template <typename T>
  dvs_reading decode(const T* l, const T* r, int frames) noexcept
  {
    frames = std::min(frames, int(m_pcm.size() / 2));
    for(int i = 0; i < frames; i++)
    {
      m_pcm[2 * i] = (signed short)std::lrint(std::clamp(double(l[i]), -1., 1.) * 32767.);
      m_pcm[2 * i + 1] = (signed short)std::lrint(std::clamp(double(r[i]), -1., 1.) * 32767.);
    }
    return submit(frames);
  }

  //! The clock of a reading made at the end of a block ending at `end_ns`
  static ossia::sync::source_sample
  clock(const dvs_reading& d, double leadin, int64_t end_ns) noexcept;

private:
  dvs_reading submit(int frames) noexcept;
  void clear() noexcept;

  timecoder* m_timecoder{};
  timecode_def* m_def{};
  double m_sample_rate{};
  std::vector<signed short> m_pcm;
};
}
