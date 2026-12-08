/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "LtcEncoder.hpp"

#include <ltc.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ao
{
namespace
{
LTC_TV_STANDARD standard(ossia::sync::frame_rate r) noexcept
{
  const int fps = ossia::sync::nominal_fps(r);
  if(fps == 24)
    return LTC_TV_FILM_24;
  if(fps == 25 || fps == 50)
    return LTC_TV_625_50;
  return LTC_TV_525_60;
}

SMPTETimecode to_ltc(const ossia::sync::smpte_time& t) noexcept
{
  SMPTETimecode tc{};
  std::memcpy(tc.timezone, "+0000", 6);
  tc.hours = uint8_t(t.hours);
  tc.mins = uint8_t(t.minutes);
  tc.secs = uint8_t(t.seconds);
  tc.frame = uint8_t(t.frames);
  return tc;
}
}

ltc_encoder::~ltc_encoder()
{
  if(m_encoder)
    ltc_encoder_free(m_encoder);
}

bool ltc_encoder::prepare(
    double sample_rate, ossia::sync::frame_rate rate, double level_dbfs)
{
  if(m_encoder)
    ltc_encoder_free(m_encoder);
  m_encoder = nullptr;
  m_running = false;
  if(sample_rate <= 0.)
    return false;
  m_sample_rate = sample_rate;
  constexpr double slowest = 24000. / 1001.;
  m_encoder = ltc_encoder_create(sample_rate, slowest, LTC_TV_FILM_24, 0);
  if(!m_encoder)
    return false;
  ltc_encoder_set_volume(m_encoder, level_dbfs);
  m_byte_samples.reserve(ltc_encoder_get_buffersize(m_encoder));
  set_rate(rate);
  return true;
}

void ltc_encoder::set_rate(ossia::sync::frame_rate rate) noexcept
{
  m_rate = rate;
  if(m_encoder)
    ltc_encoder_reinit(
        m_encoder, m_sample_rate, ossia::sync::exact_fps(rate), standard(rate), 0);
  m_loaded_frame = -1;
  m_running = false;
}

double ltc_encoder::position() const noexcept
{
  return m_position;
}

void ltc_encoder::encode_byte(double speed) noexcept
{
  const bool forward = speed > 0.;
  const int64_t index = forward ? m_boundary : m_boundary - 1;
  if(index < 0)
  {
    m_byte_samples.clear();
    m_byte_pos = 0;
    return;
  }
  const int64_t frame = index / 10;
  if(frame != m_loaded_frame)
  {
    auto tc = to_ltc(ossia::sync::from_frame_count(frame, m_rate));
    ltc_encoder_set_timecode(m_encoder, &tc);
    m_loaded_frame = frame;
  }
  ltc_encoder_encode_byte(m_encoder, int(index % 10), 1. / speed);
  ltcsnd_sample_t* buf{};
  const int len = ltc_encoder_get_bufferptr(m_encoder, &buf, 1);
  const auto n = std::min<std::size_t>(std::max(len, 0), m_byte_samples.capacity());
  m_byte_samples.resize(n);
  for(std::size_t i = 0; i < n; i++)
    m_byte_samples[i] = (float(buf[i]) - 128.f) / 127.f;
  m_byte_pos = 0;
  m_boundary += forward ? 1 : -1;
}

void ltc_encoder::locate(double seconds, double speed) noexcept
{
  if(!m_encoder)
    return;
  const double bytes_per_second = 10. * ossia::sync::exact_fps(m_rate);
  const double pos = std::max(seconds, 0.);
  const double at = pos * bytes_per_second;
  const bool forward = speed >= 0.;
  m_boundary = int64_t(forward ? std::ceil(at - 1e-9) : std::floor(at + 1e-9));
  const double gap = std::abs(double(m_boundary) - at) / bytes_per_second;
  const double v = std::max(std::abs(speed), min_speed);
  m_silence = int64_t(std::llround(gap / v * m_sample_rate));
  m_byte_samples.clear();
  m_byte_pos = 0;
  m_position = pos;
  m_running = true;
}

float ltc_encoder::next(double speed) noexcept
{
  if(!m_running)
    return 0.f;
  if(std::abs(speed) < min_speed)
    return 0.f;
  m_position += speed / m_sample_rate;
  if(m_silence > 0)
  {
    m_silence--;
    return 0.f;
  }
  if(m_byte_pos >= m_byte_samples.size())
  {
    encode_byte(speed);
    if(m_byte_samples.empty())
      return 0.f;
  }
  return m_byte_samples[m_byte_pos++];
}
}
