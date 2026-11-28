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
  m_frame.reserve(ltc_encoder_get_buffersize(m_encoder));
  set_rate(rate);
  return true;
}

void ltc_encoder::set_rate(ossia::sync::frame_rate rate) noexcept
{
  m_rate = rate;
  if(m_encoder)
    ltc_encoder_reinit(
        m_encoder, m_sample_rate, ossia::sync::exact_fps(rate), standard(rate), 0);
  m_running = false;
}

double ltc_encoder::position() const noexcept
{
  const double fps = ossia::sync::exact_fps(m_rate);
  return double(m_frame_index) / fps
         + (double(m_frame_pos) - double(m_silence)) / m_sample_rate;
}

void ltc_encoder::encode_frame() noexcept
{
  ltc_encoder_encode_frame(m_encoder);
  ltcsnd_sample_t* buf{};
  const int len = ltc_encoder_get_bufferptr(m_encoder, &buf, 1);
  const auto n = std::min<std::size_t>(std::max(len, 0), m_frame.capacity());
  m_frame.resize(n);
  for(std::size_t i = 0; i < n; i++)
    m_frame[i] = (float(buf[i]) - 128.f) / 127.f;
  m_frame_pos = 0;
}

void ltc_encoder::locate(double seconds) noexcept
{
  if(!m_encoder)
    return;
  const double fps = ossia::sync::exact_fps(m_rate);
  const double pos = std::max(seconds, 0.);
  m_frame_index = int64_t(std::ceil(pos * fps - 1e-9));
  m_silence = int64_t(std::llround((double(m_frame_index) / fps - pos) * m_sample_rate));

  auto tc = to_ltc(ossia::sync::from_frame_count(m_frame_index, m_rate));
  ltc_encoder_set_timecode(m_encoder, &tc);
  encode_frame();
  m_running = true;
}

float ltc_encoder::next() noexcept
{
  if(!m_running)
    return 0.f;
  if(m_silence > 0)
  {
    m_silence--;
    return 0.f;
  }
  if(m_frame_pos >= m_frame.size())
  {
    m_frame_index++;
    ltc_encoder_inc_timecode(m_encoder);
    encode_frame();
  }
  return m_frame_pos < m_frame.size() ? m_frame[m_frame_pos++] : 0.f;
}
}
