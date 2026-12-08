/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "LtcEndpoint.hpp"

#include <ltc.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ao
{
namespace
{
constexpr int max_block = 16384;
}

ltc_endpoint::ltc_endpoint(const ltc_endpoint_options& opts)
    : m_opts{opts}
{
  m_out.resize(max_block);
}

ltc_endpoint::~ltc_endpoint() = default;

bool ltc_endpoint::prepare(double sample_rate) noexcept
{
  if(sample_rate <= 0.)
    return false;
  if(sample_rate == m_sample_rate)
    return true;

  // Only on the first tick, or when the engine's rate changed
  m_sample_rate = sample_rate;
  m_decoder.prepare(sample_rate, m_opts.rate);
  m_encoder.prepare(sample_rate, m_opts.rate, m_opts.level_dbfs);
  return m_decoder.prepared() && m_encoder.prepared();
}

void ltc_endpoint::audio_in(
    const ossia::audio_tick_state& st, const ossia::sync::tick_info& tick) noexcept
{
  m_out_frames = 0;
  if(!prepare(tick.rate) || !m_opts.receive)
    return;
  const int ch = m_opts.input_channel;
  if(ch < 0 || ch >= st.n_in || !st.inputs[ch] || st.frames == 0)
    return;
  decode(st.inputs[ch], int(st.frames), tick.host_ns, tick.rate);
}

void ltc_endpoint::decode(
    const float* data, int frames, int64_t host_ns, double) noexcept
{
  m_decoder.decode(data, frames, host_ns, [this](const ltc_frame& f) {
    publish(f.sample);
  });
}

void ltc_endpoint::locate(double seconds, double speed) noexcept
{
  m_encoder.locate(seconds, speed);
}

void ltc_endpoint::generate(int frames, double speed) noexcept
{
  frames = std::clamp(frames, 0, max_block);
  m_encoder.generate(m_out.data(), frames, speed);
  m_out_frames = frames;
}

void ltc_endpoint::send(
    const ossia::sync::tick_info& tick, const ossia::sync::timeline_state& before,
    const ossia::sync::timeline_state& after) noexcept
{
  if(!m_opts.send || !prepare(tick.rate))
    return;
  if(!after.running)
  {
    m_encoder.stop();
    return;
  }
  const double fps = ossia::sync::exact_fps(m_opts.rate);
  const double real = tick.rate > 0. && tick.frames > 0 ? tick.frames / tick.rate : 0.;
  const double speed = real > 0. ? (after.seconds - before.seconds) / real : 1.;
  if(!m_encoder.running()
     || std::abs(m_encoder.position() - (before.seconds + m_opts.offset)) > 2. / fps)
    locate(before.seconds + m_opts.offset, speed);
  generate(tick.frames, speed);
}

void ltc_endpoint::transport(
    const ossia::sync::tick_info& tick, ossia::sync::transport_event ev,
    const ossia::sync::timeline_state& at) noexcept
{
  if(!m_opts.send || !prepare(tick.rate))
    return;
  if(ev == ossia::sync::transport_event::stopped || !at.running)
  {
    m_encoder.stop();
    return;
  }
  // `at` is where the tick ended; the samples start where it started
  const double tick_seconds = tick.rate > 0. ? tick.frames / tick.rate : 0.;
  locate(at.seconds - tick_seconds + m_opts.offset, 1.);
  generate(tick.frames, 1.);
}

void ltc_endpoint::audio_out(
    const ossia::audio_tick_state& st, const ossia::sync::tick_info&) noexcept
{
  const int ch = m_opts.output_channel;
  if(m_out_frames == 0 || ch < 0 || ch >= st.n_out || !st.outputs[ch])
    return;
  const auto n = std::min<std::size_t>(m_out_frames, st.frames);
  std::copy_n(m_out.data(), n, st.outputs[ch]);
  m_out_frames = 0;
}

ltc_bridge_endpoint::ltc_bridge_endpoint(
    const ltc_endpoint_options& opts, std::shared_ptr<ossia::audio_bridge> in,
    std::shared_ptr<ossia::audio_bridge> out)
    : ltc_endpoint{opts}
    , m_in{std::move(in)}
    , m_out_bridge{std::move(out)}
{
  m_pending.resize(max_block);
}

void ltc_bridge_endpoint::attach() noexcept
{
  if(m_in && m_opts.receive)
    m_in->set_tap(this);
  if(m_out_bridge && m_opts.send)
    m_out_bridge->set_tap(this);
}

ltc_bridge_endpoint::~ltc_bridge_endpoint()
{
  detach();
}

void ltc_bridge_endpoint::detach() noexcept
{
  if(m_in && m_in->tap() == this)
    m_in->set_tap(nullptr);
  if(m_out_bridge && m_out_bridge->tap() == this)
    m_out_bridge->set_tap(nullptr);
}

void ltc_bridge_endpoint::audio_in(
    const ossia::audio_tick_state&, const ossia::sync::tick_info& tick) noexcept
{
  m_tick = tick;
  m_out_frames = 0;
  prepare(tick.rate);
  if(m_in && m_opts.receive && tick.paused)
    m_in->pump(tick.frames);
}

void ltc_bridge_endpoint::input(
    std::span<const float* const> channels, int frames, double latency) noexcept
{
  const int ch = m_opts.input_channel;
  if(m_tick.host_ns == 0 || m_sample_rate <= 0. || ch < 0 || ch >= int(channels.size())
     || !channels[ch] || frames <= 0)
    return;
  decode(
      channels[ch], frames, m_tick.host_ns - int64_t(latency * 1e9), m_sample_rate);
}

void ltc_bridge_endpoint::send(
    const ossia::sync::tick_info& tick, const ossia::sync::timeline_state& before,
    const ossia::sync::timeline_state& after) noexcept
{
  const double advance = after.seconds - before.seconds;
  auto b = before;
  auto a = after;
  b.seconds += advance;
  a.seconds += advance;
  ltc_endpoint::send(tick, b, a);
}

void ltc_bridge_endpoint::transport(
    const ossia::sync::tick_info& tick, ossia::sync::transport_event ev,
    const ossia::sync::timeline_state& at) noexcept
{
  auto next = at;
  next.seconds += tick.rate > 0. ? tick.frames / tick.rate : 0.;
  ltc_endpoint::transport(tick, ev, next);
}

void ltc_bridge_endpoint::audio_out(
    const ossia::audio_tick_state&, const ossia::sync::tick_info&) noexcept
{
  const int n = std::min<int>(m_out_frames, int(m_pending.size()));
  std::copy_n(m_out.data(), n, m_pending.data());
  m_pending_frames = n;
  m_out_frames = 0;
}

void ltc_bridge_endpoint::output(std::span<float* const> channels, int frames) noexcept
{
  const int ch = m_opts.output_channel;
  if(ch < 0 || ch >= int(channels.size()) || !channels[ch])
    return;
  const int n = std::min(frames, m_pending_frames);
  float* dst = channels[ch];
  for(int i = 0; i < n; i++)
    dst[i] += m_pending[i];
  m_pending_frames = 0;
}
}
