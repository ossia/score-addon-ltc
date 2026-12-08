/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "DvsDecoder.hpp"

#include <timecoder.h>

#include <cmath>

namespace ao
{
dvs_decoder::dvs_decoder()
    : m_timecoder{new timecoder{}}
{
}

dvs_decoder::~dvs_decoder()
{
  clear();
  delete m_timecoder;
}

void dvs_decoder::clear() noexcept
{
  if(m_def)
  {
    if(m_timecoder->mon)
      timecoder_monitor_clear(m_timecoder);
    timecoder_clear(m_timecoder);
  }
  m_def = nullptr;
}

bool dvs_decoder::prepare(
    const char* vinyl, bool rpm_45, bool legacy_pitch, double sample_rate, int max_block)
{
  clear();
  if(sample_rate <= 0.)
    return false;
  auto def = timecoder_find_definition(vinyl, nullptr);
  if(!def)
    return false;
  timecoder_init(
      m_timecoder, def, rpm_45 ? 1.35 : 1.0, unsigned(sample_rate), false, legacy_pitch);
  m_def = def;
  m_sample_rate = sample_rate;
  m_pcm.resize(std::size_t(max_block) * 2);
  return true;
}

dvs_reading dvs_decoder::submit(int frames) noexcept
{
  dvs_reading d;
  if(!m_def || frames <= 0)
    return d;
  timecoder_submit(m_timecoder, m_pcm.data(), std::size_t(frames));
  d.pitch = timecoder_get_pitch(m_timecoder);
  d.position_ms = timecoder_get_position(m_timecoder, &d.when);
  if(d.position_ms >= 0 && !m_timecoder->forwards)
    d.position_ms -= int(std::lround(
        (m_def->bits - 1) * 1000. / (m_def->resolution * m_timecoder->speed)));
  return d;
}

ossia::sync::source_sample
dvs_decoder::clock(const dvs_reading& d, double leadin, int64_t end_ns) noexcept
{
  ossia::sync::source_sample s;
  if(d.position_ms < 0)
    return s;
  s.valid = true;
  s.running = std::abs(d.pitch) > 0.1;
  s.domain = ossia::sync::time_domain::seconds;
  s.position = double(d.position_ms) / 1000. - leadin + d.when * d.pitch;
  s.speed = d.pitch;
  s.host_ns = end_ns;
  return s;
}
}
