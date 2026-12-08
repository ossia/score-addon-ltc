#pragma once

/* SPDX-License-Identifier: GPL-3.0-or-later */

#include <LTC/DvsDecoder.hpp>

#include <ossia/audio/audio_bridge.hpp>
#include <ossia/sync/endpoint.hpp>

#include <memory>
#include <string>
#include <vector>

namespace ao
{
struct dvs_endpoint_options
{
  //! The 0-based channel of the left side; the right one follows it
  int input_channel{};
  //! An xwax timecode name: serato_2a, traktor_a...
  std::string vinyl{"serato_2a"};
  bool rpm_45{};
  //! Seconds of the record before its zero
  double leadin{};
};

/**
 * Control vinyl (DVS) read as a clock: the position on the record, running
 * while it turns. From the main audio device's inputs, or from a device
 * bridged to the engine.
 */
class dvs_endpoint final
    : public ossia::sync::endpoint
    , public ossia::audio_tap
{
public:
  dvs_endpoint(const dvs_endpoint_options& opts, std::shared_ptr<ossia::audio_bridge> in = {});
  ~dvs_endpoint() override;

  //! Off the audio thread: builds the record's lookup table
  bool prepare(double sample_rate);
  //! Once prepared, for a bridged device: the bridge starts calling it
  void attach() noexcept;
  void detach() noexcept override;

  bool uses_audio() const noexcept override { return true; }
  void audio_in(
      const ossia::audio_tick_state& st, const ossia::sync::tick_info& tick) noexcept override;
  void input(
      std::span<const float* const> channels, int frames, double latency) noexcept override;

private:
  void decode(const float* l, const float* r, int frames, int64_t host_ns) noexcept;

  dvs_endpoint_options m_opts;
  std::shared_ptr<ossia::audio_bridge> m_in;
  dvs_decoder m_decoder;
  ossia::sync::tick_info m_tick{};
};
}
