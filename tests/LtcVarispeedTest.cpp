// LTC that a timeline writes while it plays slower, faster, backwards or at a
// changing speed is read back at that speed and position, and an interval that
// follows it stays with the timeline that wrote it.

#include <LTC/LTC.hpp>
#include <LTC/LTCInput.hpp>

#include <ossia/dataflow/token_request.hpp>
#include <ossia/detail/flicks.hpp>
#include <ossia/editor/expression/expression.hpp>
#include <ossia/editor/scenario/time_event.hpp>
#include <ossia/editor/scenario/time_interval.hpp>
#include <ossia/editor/scenario/time_sync.hpp>
#include <ossia/sync/follower.hpp>

#include <catch2/catch_all.hpp>

#include <cmath>
#include <functional>
#include <vector>

namespace
{
constexpr double rate = 48000.;
constexpr int block = 256;
constexpr double flicks = 705'600'000.;
constexpr double fps = 25.;

struct interval_rig
{
  std::shared_ptr<ossia::time_sync> s0 = std::make_shared<ossia::time_sync>();
  std::shared_ptr<ossia::time_sync> s1 = std::make_shared<ossia::time_sync>();
  std::shared_ptr<ossia::time_event> e0, e1;
  std::shared_ptr<ossia::time_interval> itv;
  interval_rig()
  {
    e0 = std::make_shared<ossia::time_event>(
        ossia::time_event::exec_callback{}, *s0, ossia::expressions::make_expression_true());
    s0->insert(s0->get_time_events().end(), e0);
    e1 = std::make_shared<ossia::time_event>(
        ossia::time_event::exec_callback{}, *s1, ossia::expressions::make_expression_true());
    s1->insert(s1->get_time_events().end(), e1);
    itv = ossia::time_interval::create(
        [](auto&&...) {}, *e0, *e1, ossia::Infinite, ossia::Zero, ossia::Infinite);
    itv->start();
  }
  double seconds() const { return double(itv->get_date().impl) / flicks; }
};

//! A generator on a timeline played at `speed(t)`, read by an LTC Input, and
//! an interval following the input's clock
struct rig
{
  ao::LTCGenerator gen;
  ao::LTCInput input;
  std::vector<double> wire = std::vector<double>(block);
  double timeline{};
  int64_t frame{};

  interval_rig follower_itv;
  ossia::sync::follower follow;
  bool following{};
  bool attached{};

  explicit rig(double start, ao::LTCInput::FrameRate fr = ao::LTCInput::FrameRate::Auto)
      : timeline{start}
  {
    gen.inputs.rate.value = LTC_TV_625_50;
    gen.prepare({.input_channels = 0, .output_channels = 1, .frames = block, .rate = rate});
    gen.outputs.audio.channel = wire.data();
    input.inputs.framerate.value = fr;
    input.prepare({.input_channels = 1, .output_channels = 0, .frames = block, .rate = rate});
    input.inputs.audio.channel = wire.data();
  }

  int64_t now_ns() const { return int64_t(double(frame) / rate * 1e9); }

  //! One block at `speed`, the timeline moving speed × block / rate seconds
  void step(double speed)
  {
    const double dt = block / rate;
    halp::tick_flicks tk{};
    tk.frames = block;
    tk.start_in_flicks = int64_t(std::llround(timeline * flicks));
    timeline += speed * dt;
    tk.end_in_flicks = int64_t(std::llround(timeline * flicks));
    tk.host_time_ns = now_ns();
    gen(tk);

    halp::tick_flicks in{};
    in.frames = block;
    in.host_time_ns = now_ns();
    input(in);
    frame += block;

    if(following)
    {
      if(!attached)
      {
        follow.attach(*follower_itv.itv);
        attached = true;
      }
      const auto& c = input.clock_out;
      ossia::sync::source_sample s;
      s.valid = c.valid;
      s.running = c.running;
      s.position = c.position;
      s.speed = c.speed;
      s.host_ns = c.host_ns;
      follow.update(*follower_itv.itv, s, {now_ns(), block, rate});
      follower_itv.itv->tick(ossia::time_value{int64_t(dt * flicks)}, {});
    }
  }

  //! Where the LTC Input says the timeline is now
  double read_position() const
  {
    const auto& c = input.clock_out;
    const double dt = double(now_ns() - c.host_ns) * 1e-9;
    return c.position + (c.running ? c.speed * dt : 0.);
  }
};
}

TEST_CASE("LTC at a constant speed is read back at that speed", "[ltc][varispeed]")
{
  const double speed = GENERATE(0.25, 0.5, 0.8, 1.0, 1.25, 2.0, 4.0);
  CAPTURE(speed);
  rig r{100.};
  // Auto frame rate: known once a whole second of timecode went by
  for(int i = 0; i < int(std::max(2., 1.2 / speed) * rate / block); i++)
    r.step(speed);

  double worst = 0.;
  for(int i = 0; i < int(2. * rate / block); i++)
  {
    r.step(speed);
    REQUIRE(r.input.clock_out.valid);
    worst = std::max(worst, std::abs(r.read_position() - r.timeline));
    CHECK(r.input.clock_out.speed == Catch::Approx(speed).epsilon(0).margin(0.01 * speed));
  }
  CAPTURE(worst);
  CHECK(worst < 1. / fps);
}

TEST_CASE("LTC played backwards is read back backwards", "[ltc][varispeed]")
{
  rig r{100.};
  for(int i = 0; i < int(1. * rate / block); i++)
    r.step(1.);
  for(int i = 0; i < int(3. * rate / block); i++)
    r.step(-1.);
  double worst = 0.;
  for(int i = 0; i < int(1. * rate / block); i++)
  {
    r.step(-1.);
    REQUIRE(r.input.clock_out.valid);
    CHECK(r.input.clock_out.speed == Catch::Approx(-1.).epsilon(0).margin(0.01));
    worst = std::max(worst, std::abs(r.read_position() - r.timeline));
  }
  CAPTURE(worst);
  CHECK(worst < 1. / fps);
}

TEST_CASE("LTC whose speed changes is followed through the change", "[ltc][varispeed]")
{
  rig r{100., ao::LTCInput::FrameRate::FPS_25};
  auto speed_at = [](double t) {
    if(t < 1.)
      return 1.;
    if(t < 3.)
      return 1. + 0.5 * (t - 1.) / 2.;
    if(t < 4.)
      return 1.5;
    if(t < 6.)
      return 1.5 - 0.9 * (t - 4.) / 2.;
    return 0.6;
  };
  r.following = true;
  double worst_read = 0., worst_follow = 0.;
  const double dt = block / rate;
  for(double t = 0.; t < 9.; t += dt)
  {
    r.step(speed_at(t));
    if(t > 1.)
    {
      worst_read = std::max(worst_read, std::abs(r.read_position() - r.timeline));
      worst_follow = std::max(worst_follow, std::abs(r.follower_itv.seconds() - r.timeline));
    }
  }
  const double settled = std::abs(r.follower_itv.seconds() - r.timeline);
  CAPTURE(worst_read, worst_follow, settled);
  CHECK(worst_read < 1. / fps);
  CHECK(worst_follow < 2. / fps);
  // Settled on the timeline once the speed holds
  CHECK(settled < 0.01);
  CHECK(r.follow.speed() == Catch::Approx(0.6).epsilon(0).margin(0.006));
}

TEST_CASE("an interval follows LTC at any constant speed without jumping", "[ltc][varispeed]")
{
  const double speed = GENERATE(0.5, 1.0, 2.0);
  CAPTURE(speed);
  rig r{100., ao::LTCInput::FrameRate::FPS_25};
  r.following = true;
  const double dt = block / rate;
  for(double t = 0.; t < 2.; t += dt)
    r.step(speed);
  const auto relocations = r.follower_itv.itv->relocations();
  double worst = 0.;
  for(double t = 0.; t < 4.; t += dt)
  {
    r.step(speed);
    worst = std::max(worst, std::abs(r.follower_itv.seconds() - r.timeline));
  }
  CAPTURE(worst);
  CHECK(r.follower_itv.itv->relocations() == relocations);
  CHECK(worst < 2. / fps);
  CHECK(r.follow.speed() == Catch::Approx(speed).epsilon(0).margin(0.01 * speed));
}

TEST_CASE("an interval follows LTC through a jump, a stop and a restart", "[ltc][varispeed]")
{
  rig r{100., ao::LTCInput::FrameRate::FPS_25};
  r.following = true;
  const double dt = block / rate;
  for(double t = 0.; t < 2.; t += dt)
    r.step(1.);

  // A jump of 10 s while playing: one relocation, then on the timeline
  const auto before_jump = r.follower_itv.itv->relocations();
  r.timeline += 10.;
  for(double t = 0.; t < 1.; t += dt)
    r.step(1.);
  CHECK(r.follower_itv.itv->relocations() == before_jump + 1);
  CHECK(std::abs(r.follower_itv.seconds() - r.timeline) < 1. / fps);

  // Stopped: no more LTC; the interval stops within the dead reckoning time
  for(double t = 0.; t < 3.; t += dt)
    r.step(0.);
  const double stopped_at = r.follower_itv.seconds();
  for(double t = 0.; t < 0.5; t += dt)
    r.step(0.);
  CHECK(r.follower_itv.seconds() == Catch::Approx(stopped_at).epsilon(0).margin(1e-6));
  CHECK(r.follow.speed() == 0.);

  // Restarted somewhere else: it joins the timeline again
  r.timeline = 50.;
  for(double t = 0.; t < 3.; t += dt)
    r.step(1.);
  CHECK(std::abs(r.follower_itv.seconds() - r.timeline) < 1. / fps);
  CHECK(r.follow.speed() == Catch::Approx(1.).epsilon(0).margin(0.01));
}

TEST_CASE("an interval follows LTC that stops and comes back backwards elsewhere", "[ltc][varispeed]")
{
  rig r{3600., ao::LTCInput::FrameRate::FPS_25};
  r.following = true;
  const double dt = block / rate;
  for(double t = 0.; t < 3.; t += dt)
    r.step(0.5);
  for(double t = 0.; t < 3.; t += dt)
    r.step(0.);

  // Backwards from 19 s further on
  r.timeline += 19.;
  const auto before = r.follower_itv.itv->relocations();
  double worst = 0.;
  double t = 0.;
  for(; t < 3.; t += dt)
  {
    r.step(-1.);
    if(t > 0.5)
      worst = std::max(worst, std::abs(r.follower_itv.seconds() - r.timeline));
  }
  CAPTURE(worst, r.follower_itv.itv->relocations() - before);
  CHECK(worst < 2. / fps);
  CHECK(r.follower_itv.itv->relocations() - before <= 2);
  CHECK(r.follow.speed() == Catch::Approx(-1.).epsilon(0).margin(0.02));
}
