// Control vinyl as a clock: a Serato signal, made here as xwax reads it, is
// followed by the DVS endpoint.

#include <LTC/DvsEndpoint.hpp>

#include <ossia/audio/audio_bridge.hpp>

#include <timecoder.h>

#include <catch2/catch_all.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace
{
using bits_t = unsigned int;

bits_t lfsr(bits_t code, bits_t taps)
{
  bits_t taken = code & taps;
  int xrs = 0;
  while(taken)
  {
    xrs += taken & 1;
    taken >>= 1;
  }
  return xrs & 1;
}

//! Serato 2A from `seconds` on, played at `speed`: right is the primary tone,
//! whose amplitude at each positive peak is the next bit of the LFSR
struct serato
{
  static constexpr double rate = 48000.;
  timecode_def* def = timecoder_find_definition("serato_2a", nullptr);
  double phase{};
  double speed{1.};
  int64_t cycle{};
  bits_t code{};

  explicit serato(double seconds, double sp)
      : speed{sp}
  {
    code = def->seed;
    cycle = int64_t(seconds * def->resolution);
    for(int64_t i = 0; i < cycle; i++)
      code = next(code);
  }

  bits_t next(bits_t c) const
  {
    return (c >> 1) | (lfsr(c, def->taps | 1) << (def->bits - 1));
  }

  void fill(float* l, float* r, int frames)
  {
    const double step = 2. * std::numbers::pi * def->resolution * speed / rate;
    for(int i = 0; i < frames; i++)
    {
      const bool bit = (code >> (def->bits - 1)) & 1;
      const float a = bit ? 0.8f : 0.5f;
      r[i] = a * float(std::cos(phase));
      l[i] = a * float(std::sin(phase));
      phase += step;
      if(phase >= std::numbers::pi)
      {
        phase -= 2. * std::numbers::pi;
        code = next(code);
        cycle++;
      }
    }
  }
};

double play(ao::dvs_endpoint& ep, serato& vinyl, double seconds, int64_t& now)
{
  constexpr int block = 512;
  std::vector<float> l(block), r(block);
  float* chans[2]{l.data(), r.data()};
  ossia::audio_tick_state st;
  st.inputs = chans;
  st.n_in = 2;
  st.frames = block;
  const int n = int(seconds * serato::rate / block);
  for(int i = 0; i < n; i++)
  {
    vinyl.fill(l.data(), r.data(), block);
    ep.audio_in(st, {now, block, serato::rate});
    now += int64_t(block / serato::rate * 1e9);
  }
  return double(n) * block / serato::rate;
}
}

TEST_CASE("control vinyl gives the position on the record", "[dvs][sync]")
{
  for(double speed : {1., 1.05})
  {
    INFO("speed " << speed);
    ao::dvs_endpoint ep{{.input_channel = 0, .vinyl = "serato_2a", .leadin = 2.}};
    REQUIRE(ep.prepare(serato::rate));
    serato vinyl{10., speed};
    int64_t now = 1'000'000'000;
    const double played = play(ep, vinyl, 3., now);
    const auto s = ep.source();
    REQUIRE(s.valid);
    CHECK(s.running);
    CHECK(s.domain == ossia::sync::time_domain::seconds);
    const double expected = 10. + played * speed - 2.;
    CHECK(std::abs(s.position_at(now) - expected) < 0.01);
  }
}

TEST_CASE("a stopped record is not running", "[dvs][sync]")
{
  ao::dvs_endpoint ep{{.input_channel = 0, .vinyl = "serato_2a"}};
  REQUIRE(ep.prepare(serato::rate));
  serato vinyl{5., 1.};
  int64_t now = 1'000'000'000;
  play(ep, vinyl, 2., now);
  REQUIRE(ep.source().running);
  vinyl.speed = 0.;
  play(ep, vinyl, 1., now);
  CHECK_FALSE(ep.source().running);
}

TEST_CASE("a record played fast gives its speed with its position", "[dvs][sync]")
{
  ao::dvs_endpoint ep{{.input_channel = 0, .vinyl = "serato_2a"}};
  REQUIRE(ep.prepare(serato::rate));
  serato vinyl{10., 1.25};
  int64_t now = 1'000'000'000;
  const double played = play(ep, vinyl, 3., now);
  const auto s = ep.source();
  REQUIRE(s.valid);
  CHECK(s.speed == Catch::Approx(1.25).margin(0.01));
  CHECK(std::abs(s.position_at(now) - (10. + played * 1.25)) < 0.01);
}

TEST_CASE("a record played off its speed is read all along", "[dvs][sync]")
{
  for(double speed : {0.92, 1.08})
  {
    INFO("speed " << speed);
    ao::dvs_endpoint ep{{.input_channel = 0, .vinyl = "serato_2a"}};
    REQUIRE(ep.prepare(serato::rate));
    serato vinyl{10., speed};
    int64_t now = 1'000'000'000;
    double played = play(ep, vinyl, 0.5, now);
    for(int i = 0; i < 50; i++)
    {
      played += play(ep, vinyl, 0.1, now);
      const auto s = ep.source();
      INFO("after " << played << " s");
      REQUIRE(s.running);
      CHECK(s.speed == Catch::Approx(speed).margin(0.01));
      CHECK(std::abs(s.position_at(now) - (10. + played * speed)) < 0.01);
    }
  }
}

TEST_CASE("a record played backwards gives its speed and position", "[dvs][sync]")
{
  constexpr int block = 512;
  const int n = int(4. * serato::rate / block) * block;
  std::vector<float> l(n), r(n);
  serato vinyl{20., 1.};
  vinyl.fill(l.data(), r.data(), n);
  std::reverse(l.begin(), l.end());
  std::reverse(r.begin(), r.end());

  ao::dvs_endpoint ep{{.input_channel = 0, .vinyl = "serato_2a"}};
  REQUIRE(ep.prepare(serato::rate));
  int64_t now = 1'000'000'000;
  for(int i = 0; i < n; i += block)
  {
    const float* chans[2]{l.data() + i, r.data() + i};
    ossia::audio_tick_state st;
    st.inputs = const_cast<float**>(chans);
    st.n_in = 2;
    st.frames = block;
    ep.audio_in(st, {now, block, serato::rate});
    now += int64_t(block / serato::rate * 1e9);
    if(i >= n / 4)
    {
      const auto s = ep.source();
      const double played = double(i + block) / serato::rate;
      INFO("after " << played << " s");
      REQUIRE(s.running);
      CHECK(s.speed == Catch::Approx(-1.).margin(0.01));
      CHECK(std::abs(s.position_at(now) - (24. - played)) < 0.01);
    }
  }
}

TEST_CASE("control vinyl on another sound card is read all along", "[dvs][sync]")
{
  for(double speed : {1., 1.08})
    for(double drift : {-200e-6, 200e-6})
    {
      INFO("speed " << speed << " drift " << drift);
      constexpr int block = 512;
      auto bridge = std::make_shared<ossia::audio_bridge>();
      bridge->prepare(2, serato::rate, serato::rate, block, block, {});
      ao::dvs_endpoint ep{{.input_channel = 0, .vinyl = "serato_2a"}, bridge};
      REQUIRE(ep.prepare(serato::rate));
      ep.attach();

      serato vinyl{10., speed};
      std::vector<float> l(block), r(block);
      const float* chans[2]{l.data(), r.data()};
      const double writer_period = block / (serato::rate * (1. + drift));
      const double reader_period = block / serato::rate;
      double next_write = 0., next_read = 0.0013;
      uint32_t jitter = 1;
      int reads = 0, stopped = 0;
      while(next_read < 6.)
      {
        if(next_write <= next_read)
        {
          vinyl.fill(l.data(), r.data(), block);
          bridge->write(std::span<const float* const>(chans, 2), block);
          jitter = jitter * 1664525u + 1013904223u;
          next_write += writer_period + (int((jitter >> 8) % 2000) - 1000) * 1e-6;
        }
        else
        {
          const auto ns = int64_t(next_read * 1e9) + 1'000'000'000;
          ossia::audio_tick_state st;
          st.frames = block;
          ep.audio_in(st, {.host_ns = ns, .frames = block, .rate = serato::rate, .paused = true});
          next_read += reader_period;
          if(next_read > 1.)
          {
            reads++;
            if(!ep.source().running)
              stopped++;
          }
        }
      }
      CHECK(reads > 400);
      CHECK(stopped == 0);
    }
}

#include <LTC/XWax.hpp>

TEST_CASE("the XWax DVS process gives the record as a clock", "[dvs][sync]")
{
  ao::XWaxDVS x;
  x.inputs.vinyl_type.value = ao::XWaxDVS::Serato_2a;
  x.inputs.leadin.value = 2.f;
  constexpr int block = 512;
  x.prepare({.input_channels = 2, .output_channels = 0, .frames = block, .rate = serato::rate});
  std::vector<float> lf(block), rf(block);
  std::vector<double> l(block), r(block);
  double* chans[2]{l.data(), r.data()};
  x.inputs.audio.samples = chans;
  x.inputs.audio.channels = 2;

  serato vinyl{10., 1.05};
  int64_t now = 1'000'000'000;
  const int n = int(3. * serato::rate / block);
  for(int i = 0; i < n; i++)
  {
    vinyl.fill(lf.data(), rf.data(), block);
    std::copy(lf.begin(), lf.end(), l.begin());
    std::copy(rf.begin(), rf.end(), r.begin());
    halp::tick_flicks tk{};
    tk.frames = block;
    tk.host_time_ns = now;
    x(tk);
    now += int64_t(block / serato::rate * 1e9);
  }
  const auto& c = x.clock_out;
  REQUIRE(c.valid);
  CHECK(c.running);
  CHECK(c.speed == Catch::Approx(1.05).margin(0.01));
  const double played = double(n) * block / serato::rate;
  const double at_now = c.position + (double(now - c.host_ns) * 1e-9) * c.speed;
  CHECK(std::abs(at_now - (10. + played * 1.05 - 2.)) < 0.01);
}
