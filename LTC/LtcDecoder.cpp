/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "LtcDecoder.hpp"

#include <ltc.h>

#include <algorithm>

namespace ao
{
namespace
{
ossia::sync::frame_rate detect(const LTCFrame& f, int detected_fps) noexcept
{
  using ossia::sync::frame_rate;
  if(f.dfbit)
    return frame_rate::fps_29_97df;
  int fps = detected_fps;
  if(fps == 0)
  {
    const int frame = f.frame_tens * 10 + f.frame_units;
    fps = frame >= 25 ? 30 : frame >= 24 ? 25 : 24;
  }
  return fps >= 30 ? frame_rate::fps_30 : fps >= 25 ? frame_rate::fps_25 : frame_rate::fps_24;
}
}

ltc_decoder::~ltc_decoder()
{
  if(m_decoder)
    ltc_decoder_free(m_decoder);
}

bool ltc_decoder::prepare(
    double sample_rate, std::optional<ossia::sync::frame_rate> rate, int queue)
{
  if(m_decoder)
    ltc_decoder_free(m_decoder);
  m_decoder = nullptr;
  m_sample_rate = sample_rate;
  m_rate = rate;
  m_in_position = 0;
  m_has_last = false;
  m_second = -1;
  m_max_frame = 0;
  m_detected_fps = 0;
  if(sample_rate <= 1.)
    return false;
  const double fps = rate ? ossia::sync::exact_fps(*rate) : 30.;
  m_decoder = ltc_decoder_create(int(sample_rate / fps), queue);
  return m_decoder != nullptr;
}

void ltc_decoder::write(const float* data, int frames) noexcept
{
  ltc_decoder_write_float(m_decoder, const_cast<float*>(data), frames, m_in_position);
  m_in_position += frames;
}

void ltc_decoder::write(const double* data, int frames) noexcept
{
  ltc_decoder_write_double(m_decoder, const_cast<double*>(data), frames, m_in_position);
  m_in_position += frames;
}

bool ltc_decoder::read(int64_t start, int64_t host_ns, ltc_frame& out) noexcept
{
  LTCFrameExt f;
  if(ltc_decoder_read(m_decoder, &f) <= 0)
    return false;

  SMPTETimecode tc;
  ltc_frame_to_time(&tc, &f.ltc, 0);

  const int second = tc.hours * 3600 + tc.mins * 60 + tc.secs;
  if(!f.reverse)
  {
    if(second == m_second + 1 && m_second >= 0)
      m_detected_fps = m_max_frame + 1;
    if(second != m_second)
    {
      m_second = second;
      m_max_frame = 0;
    }
    m_max_frame = std::max<int>(m_max_frame, tc.frame);
  }
  auto rate = m_rate ? *m_rate : detect(f.ltc, m_detected_fps);
  if(f.ltc.dfbit && ossia::sync::nominal_fps(rate) == 30)
    rate = ossia::sync::frame_rate::fps_29_97df;
  const ossia::sync::smpte_time t{tc.hours, tc.mins, tc.secs, tc.frame, 0, rate};

  out.time = t;
  out.reverse = f.reverse != 0;
  out.drop_frame = f.ltc.dfbit != 0;
  out.volume_dbfs = f.volume;

  const int64_t count = ossia::sync::to_frame_count(t);
  const bool running
      = !out.reverse && m_has_last && count == ossia::sync::to_frame_count(m_last) + 1;
  m_last = t;
  m_has_last = true;

  const double fps = ossia::sync::exact_fps(rate);
  auto& s = out.sample;
  s = {};
  s.valid = !out.reverse;
  s.running = running;
  s.domain = ossia::sync::time_domain::seconds;
  s.rate = rate;
  s.position = ossia::sync::to_seconds(t) + 1. / fps;
  s.host_ns = host_ns + int64_t(double(f.off_end + 1 - start) / m_sample_rate * 1e9);
  return true;
}
}
