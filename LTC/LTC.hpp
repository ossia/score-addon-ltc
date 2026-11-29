#pragma once

#include <LTC/LtcEncoder.hpp>

#include <halp/audio.hpp>
#include <halp/controls.hpp>
#include <halp/meta.hpp>

#include <cmath>
#include <ltc.h>

namespace ao
{
struct LTCGenerator
{
  halp_meta(name, "LTC Generator")
  halp_meta(author, "ossia team")
  halp_meta(category, "Timing/Audio")
  halp_meta(
      description,
      "Generate an LTC audio timecode signal synchronized to playback, with selectable "
      "frame rate and offset.")
  halp_meta(manual_url, "https://ossia.io/score-docs/processes/ltc-generator.html")
  halp_meta(c_name, "avnd_ltc_gen")
  halp_meta(uuid, "f87bec01-d2c1-4bdf-bda7-792bc62b0c49")

  struct
  {
    halp::spinbox_i32<"Offset (s)", halp::irange{-128000, 128000, 0}> offset;

    struct : halp::enum_t<LTC_TV_STANDARD, "Framerate">
    {
      struct range
      {
        std::string_view values[4]
            = {"525 (30fps)", "625 (25 fps)", "1125 (30fps)", "Film (24 fps)"};
        LTC_TV_STANDARD init{};
      };
    } rate;
  } inputs;

  struct
  {
    halp::audio_channel<"LTC", double> audio;
  } outputs;

  void prepare(halp::setup setup);

  using tick = halp::tick_flicks;
  void operator()(halp::tick_flicks tk);

private:
  ossia::sync::frame_rate frame_rate() const noexcept;

  ltc_encoder m_encoder;
  double m_offset{};
  double m_sample_rate{};
  int64_t m_next_flicks{-1};
};
}
