/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "XWax.hpp"

#include <cmath>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <numeric>
namespace ao
{

// Timecode format name mapping
static constexpr const char* timecode_names[] = {
    "serato_2a",      // Serato_2a
    "serato_2b",      // Serato_2b
    "serato_cd",      // Serato_CD
    "traktor_a",      // Traktor_A
    "traktor_b",      // Traktor_B
    "traktor_mk2_a",  // Traktor_MK2_A
    "traktor_mk2_b",  // Traktor_MK2_B
    "traktor_mk2_cd", // Traktor_MK2_CD
    "mixvibes_v2",    // MixVibes_V2
    "mixvibes_7inch", // MixVibes_7inch
    "pioneer_a",      // Pioneer_A
    "pioneer_b",      // Pioneer_B
};

XWaxDVS::XWaxDVS() = default;
XWaxDVS::~XWaxDVS() = default;

const char* XWaxDVS::get_timecode_name() const
{
  const int idx = static_cast<int>(inputs.vinyl_type.value);
  if(idx >= 0 && idx < static_cast<int>(std::size(timecode_names)))
    return timecode_names[idx];
  return timecode_names[0];
}

void XWaxDVS::init_timecoder()
{
  using filter_type = std::decay_t<decltype(inputs.pitch_filter.value)>;
  const bool legacy_pitch = (inputs.pitch_filter.value == static_cast<filter_type>(1));
  const bool rpm_45 = inputs.speed.value == Speed::RPM_45;
  if(!m_decoder.prepare(get_timecode_name(), rpm_45, legacy_pitch, m_setup.rate))
    m_decoder.prepare("serato_2a", rpm_45, legacy_pitch, m_setup.rate);

  std::fill(std::begin(m_quality_ring), std::end(m_quality_ring), 0);
  m_quality_ring_index = 0;
  m_quality_ring_filled = 0;
  m_quality_last_position = -1;
  m_quality_last_pitch = 0.0;
}

void XWaxDVS::prepare(halp::setup setup)
{
  m_setup = setup;

  // Force reinitialization on next process call
  m_last_vinyl_type = -1;
  m_last_speed = -1;
  m_last_pitch_filter = -1;
}

void XWaxDVS::operator()(halp::tick_flicks tk)
{
  const int frames = tk.frames;

  // Check if we need to reinitialize the timecoder due to parameter changes
  const int current_vinyl_type = static_cast<int>(inputs.vinyl_type.value);
  const int current_speed = static_cast<int>(inputs.speed.value);
  const int current_pitch_filter = static_cast<int>(inputs.pitch_filter.value);

  if(current_vinyl_type != m_last_vinyl_type ||
     current_speed != m_last_speed ||
     current_pitch_filter != m_last_pitch_filter)
  {
    init_timecoder();
    m_last_vinyl_type = current_vinyl_type;
    m_last_speed = current_speed;
    m_last_pitch_filter = current_pitch_filter;
  }

  if(!m_decoder.prepared() || inputs.audio.channels < 2 || frames <= 0)
  {
    outputs.speed = 0.0;
    outputs.tempo = 0.0;
    outputs.position = 0.0;
    outputs.timecode = -1;
    outputs.quality = 0.0;
    outputs.valid = false;
    clock_out.valid = false;
    return;
  }

  const auto reading = m_decoder.decode(
      inputs.audio.channel(0, frames).data(), inputs.audio.channel(1, frames).data(),
      frames);
  const double pitch = reading.pitch;
  outputs.speed = pitch;
  outputs.tempo = pitch * inputs.tempo;

  {
    const auto s = dvs_decoder::clock(
        reading, inputs.leadin.value,
        tk.host_time_ns + int64_t(double(frames) / m_setup.rate * 1e9));
    clock_out.valid = s.valid;
    clock_out.running = s.running;
    clock_out.position = s.position;
    clock_out.speed = s.speed;
    clock_out.host_ns = s.host_ns;
  }

  // Get position from the timecoder
  const signed int position_ms = reading.position_ms;

  if(position_ms >= 0)
  {
    // Valid position - convert from milliseconds to seconds and apply lead-in offset
    const double position_sec = static_cast<double>(position_ms) / 1000.0;
    const double leadin_sec = static_cast<double>(inputs.leadin.value);
    outputs.position = this->convert_output(position_sec - leadin_sec);
    outputs.timecode = this->convert_output(position_sec);
    outputs.valid = true;
  }
  else
  {
    // Invalid position
    outputs.position = 0.0;
    outputs.timecode = -1;
    outputs.valid = false;
  }

  // Calculate signal quality based on position and pitch stability
  // Similar to Mixxx's approach
  int position_quality = 0;
  if(position_ms == -1)
  {
    position_quality = 0;
  }
  else if(m_quality_last_position == -1 ||
          std::abs(position_ms - m_quality_last_position) >= 5)
  {
    // Position changed by at least 5ms - normal operation
    position_quality = 100;
  }
  else
  {
    // Position changed by less than 5ms - might indicate issues
    position_quality = 50;
  }
  m_quality_last_position = position_ms;

  int pitch_quality = 0;
  if(m_quality_ring_filled > 0)
  {
    const double pitch_diff = pitch - m_quality_last_pitch;
    if(pitch_diff != 0.0)
    {
      const double pitch_stability = std::abs(pitch / pitch_diff);
      if(pitch_stability < 3.0)
        pitch_quality = 0;
      else if(pitch_stability > 6.0)
        pitch_quality = 100;
      else
        pitch_quality = 75;
    }
  }
  m_quality_last_pitch = pitch;

  // Update quality ring buffer
  m_quality_ring[m_quality_ring_index] = position_quality + pitch_quality;
  m_quality_ring_index = (m_quality_ring_index + 1) % QUALITY_RING_SIZE;
  if(m_quality_ring_filled < QUALITY_RING_SIZE)
    m_quality_ring_filled++;

  // Calculate average quality
  const int quality_sum = std::accumulate(
      m_quality_ring, m_quality_ring + m_quality_ring_filled, 0);
  const double quality = static_cast<double>(quality_sum) /
                         (2.0 * 100.0 * static_cast<double>(m_quality_ring_filled));
  outputs.quality = std::clamp(quality, 0.0, 1.0);
}

}
