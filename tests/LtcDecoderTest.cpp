// The LTC decoder gives the frames it reads, and not a stray frame a glitch
// in the signal turned into another time.

#include <LTC/LtcDecoder.hpp>

#include <ltc.h>

#include <catch2/catch_all.hpp>

#include <vector>

namespace
{
constexpr double rate = 48000.;

struct encoder
{
  LTCEncoder* enc = ltc_encoder_create(rate, 25., LTC_TV_625_50, 0);
  ~encoder() { ltc_encoder_free(enc); }

  void frame(int h, int m, int s, int f, std::vector<float>& out)
  {
    SMPTETimecode tc{};
    tc.hours = h;
    tc.mins = m;
    tc.secs = s;
    tc.frame = f;
    ltc_encoder_set_timecode(enc, &tc);
    ltc_encoder_encode_frame(enc);
    ltcsnd_sample_t* buf{};
    const int n = ltc_encoder_get_bufferptr(enc, &buf, 1);
    for(int i = 0; i < n; i++)
      out.push_back((float(buf[i]) - 128.f) / 127.f);
  }
};

std::vector<int64_t> decode(const std::vector<float>& audio)
{
  ao::ltc_decoder dec;
  REQUIRE(dec.prepare(rate, ossia::sync::frame_rate::fps_25));
  std::vector<int64_t> frames;
  for(std::size_t i = 0; i < audio.size(); i += 512)
  {
    const int n = int(std::min<std::size_t>(512, audio.size() - i));
    dec.decode(audio.data() + i, n, 0, [&](const ao::ltc_frame& f) {
      frames.push_back(ossia::sync::to_frame_count(f.time));
    });
  }
  return frames;
}

int64_t at(int s, int f)
{
  return ossia::sync::to_frame_count(
      ossia::sync::smpte_time{10, 0, s, f, 0, ossia::sync::frame_rate::fps_25});
}
}

TEST_CASE("a stray LTC frame is not read as a jump", "[ltc][decoder]")
{
  encoder e;
  std::vector<float> audio;
  for(int f = 0; f < 50; f++)
    if(f == 20)
      e.frame(1, 0, 0, 20, audio);
    else
      e.frame(10, 0, f / 25, f % 25, audio);
  e.frame(10, 0, 2, 0, audio);

  const auto frames = decode(audio);
  REQUIRE(frames.size() >= 45);
  for(auto n : frames)
    CHECK(n >= at(0, 0));
  CHECK(std::find(frames.begin(), frames.end(), at(1, 24)) != frames.end());
}

TEST_CASE("an LTC jump is read from its second frame", "[ltc][decoder]")
{
  encoder e;
  std::vector<float> audio;
  for(int f = 0; f < 25; f++)
    e.frame(10, 0, 0, f, audio);
  for(int f = 0; f < 25; f++)
    e.frame(10, 0, 30, f, audio);
  e.frame(10, 0, 31, 0, audio);

  const auto frames = decode(audio);
  REQUIRE_FALSE(frames.empty());
  CHECK(std::find(frames.begin(), frames.end(), at(30, 24)) != frames.end());
  const auto first = std::find(frames.begin(), frames.end(), at(30, 1));
  CHECK(first != frames.end());
  CHECK(std::find(frames.begin(), frames.end(), at(30, 0)) == frames.end());
}
