// The LTC Input process reads LTC with the LTC endpoints' decoder: its
// timecode is the real time of the frame, drop-frame included, and its clock
// is where the LTC was at the host time it gives.

#include <LTC/LTCInput.hpp>
#include <LTC/LtcEndpoint.hpp>

#include <catch2/catch_all.hpp>

#include <cmath>
#include <vector>

namespace
{
using namespace ossia::sync;
constexpr double rate = 48000.;
constexpr int block = 512;

struct rig
{
  ao::ltc_endpoint tx;
  ao::LTCInput input;
  lead_state lead;
  std::vector<float> wire = std::vector<float>(block);
  std::vector<double> in = std::vector<double>(block);
  int64_t ticks{};

  explicit rig(frame_rate fps)
      : tx{{.receive = false, .send = true, .output_channel = 0, .rate = fps}}
  {
    tx.prepare(rate);
    input.inputs.framerate.value = ao::LTCInput::FrameRate::Auto;
    input.prepare({.input_channels = 1, .output_channels = 0, .frames = block, .rate = rate});
    input.inputs.audio.channel = in.data();
  }

  int64_t now_ns() const { return int64_t(double(ticks) * block / rate * 1e9); }

  void tick(double seconds, bool running, bool silent = false)
  {
    std::fill(wire.begin(), wire.end(), 0.f);
    float* out[1]{wire.data()};
    ossia::audio_tick_state st;
    st.outputs = out;
    st.n_out = 1;
    st.frames = block;
    const tick_info info{now_ns(), block, rate};
    tx.audio_in(st, info);
    timeline_state tl;
    tl.running = running;
    tl.seconds = seconds;
    lead_tick(tx, lead, tl, info, 1.);
    tx.audio_out(st, info);

    for(int i = 0; i < block; i++)
      in[i] = silent ? 0. : wire[i];
    halp::tick_flicks tk{};
    tk.frames = block;
    tk.host_time_ns = now_ns();
    input(tk);
    ticks++;
  }

  double play(double from, double seconds)
  {
    const double dt = block / rate;
    double t = from;
    for(int i = 0, n = int(seconds / dt); i < n; i++)
    {
      t += dt;
      tick(t, true);
    }
    return t;
  }
};
}

TEST_CASE("LTC Input gives the real time of drop-frame LTC", "[ltc][input]")
{
  rig r{frame_rate::fps_29_97df};
  // Nine minutes in: 18 frames dropped, so the labels read as h:m:s + f/29.97
  // are 60 ms away from the real time
  const double start = 539.4;
  const double end = r.play(start, 2.);
  REQUIRE(r.input.outputs.valid.value);
  CHECK(r.input.outputs.drop_frame.value);
  CHECK(r.input.outputs.frame_rate.value == 29.97);
  // A frame or two behind the timeline: the frame being read is not over yet
  const double fps = exact_fps(frame_rate::fps_29_97df);
  CHECK(r.input.outputs.timecode.value <= end);
  CHECK(r.input.outputs.timecode.value > end - 3. / fps);
  CHECK(
      r.input.outputs.timecode.value
      == Catch::Approx(r.input.clock_out.position - 1. / fps).epsilon(0).margin(1e-9));
}

TEST_CASE("LTC Input's clock is where the LTC is", "[ltc][input]")
{
  rig r{frame_rate::fps_25};
  const double end = r.play(100., 2.);
  const auto& c = r.input.clock_out;
  REQUIRE(c.valid);
  CHECK(c.running);
  const double now = double(r.now_ns()) * 1e-9;
  const double at_end = c.position + (now - double(c.host_ns) * 1e-9) * c.speed;
  CHECK(std::abs(at_end - end) < 0.0005);

  // Silence: still valid half a second, not after
  const double dt = block / rate;
  for(double t = 0.; t < 0.4; t += dt)
    r.tick(end, true, true);
  CHECK(r.input.clock_out.valid);
  for(double t = 0.; t < 0.2; t += dt)
    r.tick(end, true, true);
  CHECK_FALSE(r.input.clock_out.valid);
  CHECK_FALSE(r.input.outputs.valid.value);
}
