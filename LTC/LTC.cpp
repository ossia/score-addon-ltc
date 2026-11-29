#include "LTC.hpp"

#include <algorithm>
#include <cmath>

namespace ao
{

ossia::sync::frame_rate LTCGenerator::frame_rate() const noexcept
{
  switch(inputs.rate)
  {
    case LTC_TV_STANDARD::LTC_TV_625_50:
      return ossia::sync::frame_rate::fps_25;
    case LTC_TV_STANDARD::LTC_TV_FILM_24:
      return ossia::sync::frame_rate::fps_24;
    default:
      return ossia::sync::frame_rate::fps_30;
  }
}

void LTCGenerator::prepare(halp::setup setup)
{
  m_sample_rate = setup.rate;
  m_encoder.prepare(setup.rate, frame_rate(), -3.);
  m_next_flicks = -1;
}

void LTCGenerator::operator()(halp::tick_flicks tk)
{
  auto* out = outputs.audio.channel;
  if(!out)
    return;
  if(!m_encoder.prepared() || tk.end_in_flicks == tk.start_in_flicks)
  {
    m_encoder.stop();
    std::fill_n(out, tk.frames, 0.);
    m_next_flicks = -1;
    return;
  }

  if(const auto r = frame_rate(); r != m_encoder.rate())
    m_encoder.set_rate(r);
  const double offset = inputs.offset.value;
  const double at = tk.start_in_flicks / 705'600'000. + offset;
  const double played = (tk.end_in_flicks - tk.start_in_flicks) / 705'600'000.;
  const double real = m_sample_rate > 0. ? tk.frames / m_sample_rate : 0.;
  const double speed = real > 0. ? played / real : 1.;
  const double fps = ossia::sync::exact_fps(m_encoder.rate());
  if(!m_encoder.running() || tk.start_in_flicks != m_next_flicks || offset != m_offset
     || std::abs(m_encoder.position() - at) > 2. / fps)
    m_encoder.locate(at, speed);
  m_offset = offset;
  m_next_flicks = tk.end_in_flicks;

  m_encoder.generate(out, tk.frames, speed);
}
}
