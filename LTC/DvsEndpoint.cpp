/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "DvsEndpoint.hpp"

#include <algorithm>
#include <cmath>

namespace ao
{
dvs_endpoint::dvs_endpoint(
    const dvs_endpoint_options& opts, std::shared_ptr<ossia::audio_bridge> in)
    : m_opts{opts}
    , m_in{std::move(in)}
{
}

dvs_endpoint::~dvs_endpoint()
{
  detach();
}

bool dvs_endpoint::prepare(double sample_rate)
{
  return m_decoder.prepare(m_opts.vinyl.c_str(), m_opts.rpm_45, false, sample_rate);
}

void dvs_endpoint::attach() noexcept
{
  if(m_in)
    m_in->set_tap(this);
}

void dvs_endpoint::detach() noexcept
{
  if(m_in && m_in->tap() == this)
    m_in->set_tap(nullptr);
}

void dvs_endpoint::audio_in(
    const ossia::audio_tick_state& st, const ossia::sync::tick_info& tick) noexcept
{
  m_tick = tick;
  if(m_in)
  {
    if(tick.paused)
      m_in->pump(int(st.frames));
    return;
  }
  const int ch = m_opts.input_channel;
  if(ch < 0 || ch + 1 >= st.n_in || !st.inputs[ch] || !st.inputs[ch + 1])
    return;
  decode(st.inputs[ch], st.inputs[ch + 1], int(st.frames), tick.host_ns);
}

void dvs_endpoint::input(
    std::span<const float* const> channels, int frames, double latency) noexcept
{
  const int ch = m_opts.input_channel;
  if(m_tick.host_ns == 0 || ch < 0 || ch + 1 >= int(channels.size()) || !channels[ch]
     || !channels[ch + 1])
    return;
  decode(channels[ch], channels[ch + 1], frames, m_tick.host_ns - int64_t(latency * 1e9));
}

void dvs_endpoint::decode(
    const float* l, const float* r, int frames, int64_t host_ns) noexcept
{
  if(!m_decoder.prepared() || frames <= 0)
    return;
  const auto d = m_decoder.decode(l, r, frames);
  const auto s = dvs_decoder::clock(
      d, m_opts.leadin,
      host_ns + int64_t(double(frames) / m_decoder.sample_rate() * 1e9));
  if(s.valid)
    publish(s);
}
}
