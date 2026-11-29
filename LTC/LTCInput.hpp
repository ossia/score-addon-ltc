#pragma once

/* SPDX-License-Identifier: GPL-3.0-or-later */

#include <LTC/LtcDecoder.hpp>

#include <halp/audio.hpp>
#include <halp/clock.hpp>
#include <halp/follow.hpp>
#include <halp/controls.hpp>
#include <halp/meta.hpp>

#include <cmath>
#include <optional>

namespace ao
{

/**
 * LTC (Linear Timecode) Input
 * Decodes LTC timecode from audio input
 * Outputs timecode values, frame rate, and validity status
 */
struct LTCInput
{
  halp_meta(name, "LTC Input")
  halp_meta(author, "ossia team")
  halp_meta(category, "Timing/Audio")
  halp_meta(manual_url, "https://ossia.io/score-docs/processes/ltc-input.html")
  halp_meta(c_name, "avnd_ltc_input")
  halp_meta(uuid, "31423401-13d3-4732-92a8-13e9d7aa56db")
  halp_meta(description, "Decode LTC (Linear Timecode) from audio input")

  enum class FrameRate
  {
    FPS_24 = 0,
    FPS_25 = 1,
    FPS_2997 = 2,
    FPS_30 = 3,
    Auto = 4
  };

  enum class OutputFormat
  {
    Seconds,
    Milliseconds,
    Microseconds,
    Nanoseconds,
    Flicks
  };

  struct
  {
    halp::audio_channel<"LTC Audio", double> audio;

    struct : halp::spinbox_i32<"Offset (s)", halp::irange{-128000, 128000, 0}>
    {
    } offset;

    halp::combobox_t<"Output Format", OutputFormat> format{OutputFormat::Seconds};
    struct : halp::combobox_t<"Framerate", FrameRate>
    {
      struct range
      {
        std::string_view values[5]{"24", "25", "29.97", "30", "Auto"};
        FrameRate init{FrameRate::Auto};
      };
    } framerate{{{FrameRate::Auto}}};

    struct : halp::spinbox_i32<"Queue Size", halp::irange{8, 256, 32}>
    {
      void update(LTCInput& self) { self.reinit_decoder(); }
    } queue_size;

    halp::follow_controls interval_drive;
  } inputs;

  struct
  {
    halp::val_port<"Timecode", double> timecode{0.0};
    halp::val_port<"Valid", bool> valid{false};
    halp::val_port<"Frame Rate", double> frame_rate{30.0};
    halp::val_port<"Drop Frame", bool> drop_frame{false};
    halp::val_port<"Reverse", bool> reverse{false};
    halp::val_port<"Volume (dBFS)", double> volume{-96.0};
  } outputs;

  //! The clock the LTC gives, for the interval this process is in
  halp::clock_sample clock_out;

  halp::setup m_setup{};

  void prepare(halp::setup setup)
  {
    m_setup = setup;
    reinit_decoder();
  }

  void reinit_decoder()
  {
    m_decoder.prepare(m_setup.rate, configured_rate(), inputs.queue_size.value);
    m_has_frame = false;
  }

  std::optional<ossia::sync::frame_rate> configured_rate() const noexcept
  {
    using ossia::sync::frame_rate;
    switch(inputs.framerate.value)
    {
      case FrameRate::FPS_24:
        return frame_rate::fps_24;
      case FrameRate::FPS_25:
        return frame_rate::fps_25;
      case FrameRate::FPS_2997:
        return frame_rate::fps_29_97;
      case FrameRate::FPS_30:
        return frame_rate::fps_30;
      case FrameRate::Auto:
      default:
        return std::nullopt;
    }
  }

  static double displayed_fps(ossia::sync::frame_rate r) noexcept
  {
    switch(ossia::sync::nominal_fps(r))
    {
      case 24:
        return 24.0;
      case 25:
        return 25.0;
      default:
        return ossia::sync::is_pulled_down(r) ? 29.97 : 30.0;
    }
  }

  double convert_output(double seconds) const
  {
    switch(inputs.format.value)
    {
      case OutputFormat::Seconds:
        return seconds;
      case OutputFormat::Milliseconds:
        return seconds * 1000.0;
      case OutputFormat::Microseconds:
        return seconds * 1e6;
      case OutputFormat::Nanoseconds:
        return seconds * 1e9;
      case OutputFormat::Flicks:
        return seconds * 705'600'000.0;
      default:
        return seconds;
    }
  }

  using tick = halp::tick_flicks;
  void operator()(halp::tick_flicks tk)
  {
    if(!m_decoder.prepared())
      return;

    const int frames = tk.frames;
    if(frames <= 0)
      return;

    m_decoder.set_rate(configured_rate());
    bool got_frame = false;
    m_decoder.decode(
        inputs.audio.channel, frames, tk.host_time_ns, [&](const ltc_frame& f) {
      m_last = f;
      got_frame = true;
    });

    const double offset = inputs.offset.value;
    if(got_frame)
    {
      m_has_frame = true;
      outputs.frame_rate = displayed_fps(m_last.time.rate);
      outputs.drop_frame = m_last.drop_frame;
      outputs.reverse = m_last.reverse;
      outputs.volume = m_last.volume_dbfs;
      outputs.timecode = convert_output(ossia::sync::to_seconds(m_last.time) + offset);
      outputs.valid = true;
    }

    const bool fresh
        = m_has_frame && (tk.host_time_ns - m_last.sample.host_ns) <= 500'000'000;
    if(!fresh)
      outputs.valid = false;

    clock_out.valid = fresh && m_last.sample.valid;
    clock_out.running = m_last.sample.running;
    clock_out.position = m_last.sample.position + offset;
    clock_out.speed = m_last.sample.speed;
    clock_out.host_ns = m_last.sample.host_ns;
  }

private:
  ltc_decoder m_decoder;
  ltc_frame m_last{};
  bool m_has_frame{};
};

} // namespace ao
