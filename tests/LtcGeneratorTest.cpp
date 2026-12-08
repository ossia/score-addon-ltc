// The LTC Generator writes the timeline's position as LTC with the endpoints'
// encoder: it follows a jump of the timeline, goes silent when it stops, and
// takes a new frame rate while it plays.

#include <LTC/LTC.hpp>
#include <LTC/LtcDecoder.hpp>

#include <catch2/catch_all.hpp>

#include <algorithm>
#include <vector>

namespace
{
constexpr double rate = 48000.;
constexpr int block = 480;
constexpr double flicks = 705'600'000.;

struct rig
{
  ao::LTCGenerator gen;
  ao::ltc_decoder rx;
  std::vector<double> out = std::vector<double>(block);
  double last{-1.};
  int max_frame{-1};
  int frames_decoded{};

  rig()
  {
    gen.prepare({.input_channels = 0, .output_channels = 1, .frames = block, .rate = rate});
    gen.outputs.audio.channel = out.data();
    rx.prepare(rate, std::nullopt);
  }

  //! Plays from `from` seconds of the timeline for `seconds`
  void play(double from, double seconds, ossia::sync::frame_rate fr)
  {
    rx.set_rate(fr);
    max_frame = -1;
    for(int i = 0; i < int(seconds * rate / block); i++)
    {
      halp::tick_flicks tk{};
      tk.frames = block;
      tk.start_in_flicks = int64_t((from + i * block / rate) * flicks);
      tk.end_in_flicks = int64_t((from + (i + 1) * block / rate) * flicks);
      gen(tk);
      const bool settled = i * block >= rate / 2;
      rx.decode(out.data(), block, 0, [&](const ao::ltc_frame& f) {
        last = ossia::sync::to_seconds(f.time);
        if(settled)
          max_frame = std::max(max_frame, f.time.frames);
        frames_decoded++;
      });
    }
  }

  void pause(double seconds)
  {
    for(int i = 0; i < int(seconds * rate / block); i++)
    {
      halp::tick_flicks tk{};
      tk.frames = block;
      gen(tk);
      for(double v : out)
        REQUIRE(v == 0.);
    }
  }
};
}

TEST_CASE("the LTC Generator follows the timeline", "[ltc]")
{
  using ossia::sync::frame_rate;
  rig r;
  r.gen.inputs.rate.value = LTC_TV_625_50;
  r.play(10., 2., frame_rate::fps_25);
  CHECK(r.frames_decoded > 20);
  CHECK(r.max_frame == 24);
  CHECK(r.last == Catch::Approx(12.).epsilon(0).margin(0.1));

  // A jump of the timeline: the LTC jumps with it
  r.play(100., 1., frame_rate::fps_25);
  CHECK(r.last == Catch::Approx(101.).epsilon(0).margin(0.1));

  // Stopped: silence
  r.pause(0.5);

  // The offset moves it
  r.gen.inputs.offset.value = 3600;
  r.play(0., 1., frame_rate::fps_25);
  CHECK(r.last == Catch::Approx(3601.).epsilon(0).margin(0.1));

  // A new rate while it plays
  r.gen.inputs.rate.value = LTC_TV_FILM_24;
  r.play(1., 2., frame_rate::fps_24);
  CHECK(r.max_frame == 23);
  CHECK(r.last == Catch::Approx(3603.).epsilon(0).margin(0.1));
}
