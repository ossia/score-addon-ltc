// LTC from one endpoint, led by a timeline, into another through an audio
// buffer: the receiver's clock is where the timeline was.

#include <LTC/LtcEndpoint.hpp>

#include <ossia/audio/bridged_audio_parameter.hpp>
#include <ossia/network/generic/generic_device.hpp>

#include <catch2/catch_all.hpp>

#include <cmath>
#include <vector>

namespace
{
using namespace ossia::sync;

struct loopback
{
  static constexpr double rate = 48000.;
  static constexpr int block = 512;

  ao::ltc_endpoint tx;
  ao::ltc_endpoint rx;
  lead_state lead;
  std::vector<float> wire = std::vector<float>(block);
  int64_t ticks{};

  explicit loopback(frame_rate fps, double offset = 0.)
      : tx{{.receive = false, .send = true, .output_channel = 0, .rate = fps, .offset = offset}}
      , rx{{.receive = true, .send = false, .input_channel = 0, .rate = fps}}
  {
    tx.prepare(rate);
    rx.prepare(rate);
  }

  int64_t now_ns() const { return int64_t(double(ticks) * block / rate * 1e9); }

  //! One tick of a timeline at `seconds` (where it ends), running or not
  void tick(double seconds, bool running)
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

    float* in[1]{wire.data()};
    ossia::audio_tick_state rst;
    rst.inputs = in;
    rst.n_in = 1;
    rst.frames = block;
    rx.audio_in(rst, info);
    ticks++;
  }

  //! Plays from `from` for `seconds`
  double play(double from, double seconds)
  {
    const double dt = block / rate;
    double t = from;
    const int n = int(seconds / dt);
    for(int i = 0; i < n; i++)
    {
      t += dt;
      tick(t, true);
    }
    return t;
  }
};

//! The same through a device bridged to the engine: what the engine sends
//! comes back as what it reads the next tick
struct bridge_loopback
{
  static constexpr double rate = 48000.;
  static constexpr int block = 512;

  ossia::net::generic_device dev;
  std::shared_ptr<ossia::audio_bridge> out_bridge = make_bridge();
  std::shared_ptr<ossia::audio_bridge> in_bridge = make_bridge();
  ossia::bridged_audio_output_parameter out_param{
      ossia::net::create_node(dev.get_root_node(), "out"), out_bridge, block};
  ossia::bridged_audio_input_parameter in_param{
      ossia::net::create_node(dev.get_root_node(), "in"), in_bridge, block};
  ao::ltc_bridge_endpoint tx;
  ao::ltc_bridge_endpoint rx;
  lead_state lead;
  std::vector<float> l = std::vector<float>(block), r = std::vector<float>(block);
  int64_t ticks{1};

  static std::shared_ptr<ossia::audio_bridge> make_bridge()
  {
    auto b = std::make_shared<ossia::audio_bridge>();
    b->prepare(2, rate, rate, block, block, {.mode = ossia::audio_bridge_mode::back_pressure});
    return b;
  }

  explicit bridge_loopback(frame_rate fps, double offset = 0.)
      : tx{{.receive = false, .send = true, .output_channel = 1, .rate = fps, .offset = offset},
           nullptr, out_bridge}
      , rx{{.receive = true, .send = false, .input_channel = 1, .rate = fps}, in_bridge, nullptr}
  {
    tx.prepare(rate);
    rx.prepare(rate);
    tx.attach();
    rx.attach();
  }

  int64_t now_ns() const { return int64_t(double(ticks) * block / rate * 1e9); }

  //! The engine stopped on the receiving side: nothing reads its input bridge
  bool input_paused{};

  void tick(double seconds, bool running)
  {
    const tick_info info{now_ns(), block, rate};
    ossia::audio_tick_state st;
    st.frames = block;
    tick_info rx_info = info;
    rx_info.paused = input_paused;
    rx.audio_in(st, rx_info);
    tx.audio_in(st, info);

    if(!input_paused)
      in_param.pre_tick(block);
    out_param.post_tick(block);

    float* ptrs[2]{l.data(), r.data()};
    out_bridge->read(std::span<float* const>(ptrs, 2), block);
    in_bridge->write(
        std::span<const float* const>(const_cast<const float* const*>(ptrs), 2), block);

    timeline_state tl;
    tl.running = running;
    tl.seconds = seconds;
    lead_tick(tx, lead, tl, info, 1.);
    tx.audio_out(st, info);
    rx.audio_out(st, info);
    ticks++;
  }

  double play(double from, double seconds)
  {
    const double dt = block / rate;
    double t = from;
    const int n = int(seconds / dt);
    for(int i = 0; i < n; i++)
    {
      t += dt;
      tick(t, true);
    }
    return t;
  }
};

template <typename Loopback>
void check_locked(Loopback& l, double timeline, double offset, frame_rate fps)
{
  const auto s = l.rx.source();
  REQUIRE(s.valid);
  CHECK(s.running);
  CHECK(s.rate == fps);
  const double heard = s.position_at(l.now_ns());
  // Where the timeline was: the frames are where it played them
  CHECK(std::abs(heard - (timeline + offset)) < 0.0005);
}
}

TEST_CASE("LTC sent by a timeline is read back where the timeline is", "[ltc][sync]")
{
  for(auto fps : {frame_rate::fps_25, frame_rate::fps_24, frame_rate::fps_30,
                  frame_rate::fps_29_97df})
  {
    INFO("fps " << exact_fps(fps));
    loopback l{fps};
    const double end = l.play(10., 2.);
    check_locked(l, end, 0., fps);
  }
}

TEST_CASE("LTC carries the offset, a locate and a stop", "[ltc][sync]")
{
  loopback l{frame_rate::fps_25, 3600.};
  double end = l.play(0., 1.5);
  check_locked(l, end, 3600., frame_rate::fps_25);
  // 01:00:01:xx
  CHECK(int(l.rx.source().position) == 3601);

  // A jump: the timeline goes from 1.5 s to 600 s
  end = l.play(600., 1.);
  check_locked(l, end, 3600., frame_rate::fps_25);

  // Stopped: no more frames, the last one is not running on
  for(int i = 0; i < 50; i++)
    l.tick(end, false);
  const auto s = l.rx.source();
  CHECK(l.now_ns() - s.host_ns > int64_t(400'000'000));
}

TEST_CASE("drop-frame LTC crosses the dropped labels", "[ltc][sync]")
{
  // 00:00:59;28 .. 00:01:00;04: frames ;00 and ;01 of minute 1 do not exist
  loopback l{frame_rate::fps_29_97df};
  const double start = to_seconds(smpte_time{0, 0, 59, 20, 0, frame_rate::fps_29_97df});
  const double end = l.play(start, 1.);
  check_locked(l, end, 0., frame_rate::fps_29_97df);
  const auto label = from_seconds(l.rx.source().position, frame_rate::fps_29_97df);
  CHECK(label.minutes == 1);
  CHECK(label.frames >= 2);
}

TEST_CASE("LTC through a bridged device is read back where the timeline is", "[ltc][sync]")
{
  for(auto fps : {frame_rate::fps_25, frame_rate::fps_30, frame_rate::fps_29_97df})
  {
    INFO("fps " << exact_fps(fps));
    bridge_loopback l{fps};
    double end = l.play(10., 2.);
    check_locked(l, end, 0., fps);
    // Only on its channel
    CHECK(l.l[100] == 0.f);

    end = l.play(300., 1.);
    check_locked(l, end, 0., fps);
  }
}

TEST_CASE("LTC through a bridged device is read while the engine is stopped", "[ltc][sync]")
{
  // A timeline waiting to chase it: the engine does not run the device
  bridge_loopback l{frame_rate::fps_25};
  l.input_paused = true;
  const double end = l.play(10., 2.);
  check_locked(l, end, 0., frame_rate::fps_25);
}

TEST_CASE("a bridged LTC endpoint lets go of its bridges", "[ltc][sync]")
{
  auto in = bridge_loopback::make_bridge();
  auto out = bridge_loopback::make_bridge();
  {
    ao::ltc_bridge_endpoint ep{
        {.receive = true, .send = true, .rate = frame_rate::fps_25}, in, out};
    CHECK(in->tap() == nullptr);
    ep.attach();
    CHECK(in->tap() == &ep);
    CHECK(out->tap() == &ep);
    ep.detach();
    CHECK(in->tap() == nullptr);
    CHECK(out->tap() == nullptr);
  }
  {
    ao::ltc_bridge_endpoint ep{
        {.receive = true, .send = false, .rate = frame_rate::fps_25}, in, out};
    ep.attach();
    CHECK(in->tap() == &ep);
    CHECK(out->tap() == nullptr);
  }
  CHECK(in->tap() == nullptr);
}
