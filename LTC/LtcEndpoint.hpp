#pragma once

/* SPDX-License-Identifier: GPL-3.0-or-later */

#include <LTC/LtcDecoder.hpp>
#include <LTC/LtcEncoder.hpp>

#include <ossia/audio/audio_bridge.hpp>
#include <ossia/sync/endpoint.hpp>
#include <ossia/sync/smpte.hpp>

#include <cstdint>
#include <memory>
#include <vector>


namespace ao
{
struct ltc_endpoint_options
{
  bool receive{};
  bool send{};
  //! 0-based channels of the audio engine
  int input_channel{};
  int output_channel{};
  ossia::sync::frame_rate rate{ossia::sync::frame_rate::fps_25};
  //! What is sent at the start of the timeline, in seconds
  double offset{};
  double level_dbfs{-18.};
};

/**
 * LTC read from a channel of the audio engine's inputs, and written to one of
 * its outputs while a timeline leads it.
 */
class ltc_endpoint : public ossia::sync::endpoint
{
public:
  explicit ltc_endpoint(const ltc_endpoint_options& opts);
  ~ltc_endpoint() override;

  //! Allocates for the engine's rate; again from the audio thread if it changes
  bool prepare(double sample_rate) noexcept;

  bool uses_audio() const noexcept override { return true; }
  void audio_in(
      const ossia::audio_tick_state& st, const ossia::sync::tick_info& tick) noexcept override;
  void audio_out(
      const ossia::audio_tick_state& st, const ossia::sync::tick_info& tick) noexcept override;

  void send(
      const ossia::sync::tick_info& tick, const ossia::sync::timeline_state& before,
      const ossia::sync::timeline_state& after) noexcept override;
  void transport(
      const ossia::sync::tick_info& tick, ossia::sync::transport_event ev,
      const ossia::sync::timeline_state& at) noexcept override;

protected:
  //! `host_ns`: when the first frame came in
  void decode(const float* data, int frames, int64_t host_ns, double sample_rate) noexcept;
  void locate(double seconds, double speed) noexcept;
  void generate(int frames, double speed) noexcept;

  ltc_endpoint_options m_opts;
  double m_sample_rate{};

  ltc_decoder m_decoder;
  ltc_encoder m_encoder;
  std::vector<float> m_out;
  int m_out_frames{};
};

/**
 * LTC on a channel of a device the engine reaches through audio bridges:
 * secondary sound cards, GStreamer, libav, NDI, Link Audio. It reads the
 * channel as the engine gets it, and adds to the channel what it generated
 * the tick before, one tick ahead of the timeline so that it is on time.
 */
class ltc_bridge_endpoint final
    : public ltc_endpoint
    , public ossia::audio_tap
{
public:
  //! The channels are those of the bridges
  ltc_bridge_endpoint(
      const ltc_endpoint_options& opts, std::shared_ptr<ossia::audio_bridge> in,
      std::shared_ptr<ossia::audio_bridge> out);
  ~ltc_bridge_endpoint() override;

  //! Once prepared: the bridges start calling it
  void attach() noexcept;
  void detach() noexcept override;

  void audio_in(
      const ossia::audio_tick_state& st, const ossia::sync::tick_info& tick) noexcept override;
  void audio_out(
      const ossia::audio_tick_state& st, const ossia::sync::tick_info& tick) noexcept override;
  void send(
      const ossia::sync::tick_info& tick, const ossia::sync::timeline_state& before,
      const ossia::sync::timeline_state& after) noexcept override;
  void transport(
      const ossia::sync::tick_info& tick, ossia::sync::transport_event ev,
      const ossia::sync::timeline_state& at) noexcept override;

  void input(
      std::span<const float* const> channels, int frames, double latency) noexcept override;
  void output(std::span<float* const> channels, int frames) noexcept override;

private:
  std::shared_ptr<ossia::audio_bridge> m_in;
  std::shared_ptr<ossia::audio_bridge> m_out_bridge;
  ossia::sync::tick_info m_tick{};
  std::vector<float> m_pending;
  int m_pending_frames{};
};
}
