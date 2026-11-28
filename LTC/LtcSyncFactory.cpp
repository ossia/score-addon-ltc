/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "LtcSyncFactory.hpp"

#include <Device/Protocol/DeviceInterface.hpp>

#include <Audio/AudioTick.hpp>
#include <LTC/DvsEndpoint.hpp>
#include <LTC/LtcEndpoint.hpp>
#include <Sync/BuiltinEndpoints.hpp>

#include <score/plugins/FactorySetup.hpp>

#include <ossia/audio/audio_protocol.hpp>
#include <ossia/audio/bridged_audio_parameter.hpp>
#include <ossia/audio/bridged_audio_protocol.hpp>
#include <ossia/network/base/device.hpp>
#include <ossia/network/base/node.hpp>

#include <QObject>

#include <typeinfo>

namespace ao
{
namespace
{
using Key = UuidKey<Device::ProtocolFactory>;
using namespace std::literals;

const Key& mainAudio()
{
  static const auto k = Key::fromString("2835e6da-9b55-4029-9802-e1c817acbdc1"s);
  return k;
}

//! Devices whose audio reaches the engine through bridges
bool bridgedAudio(const Key& p)
{
  static const Key keys[]{
      Key::fromString("4f3b6a3e-6c1d-4a7e-9b0f-2d6a8c1e5f37"s),  // Sound card
      Key::fromString("2c644357-16a4-4c25-9e27-8e5c4a9a647d"s),  // GStreamer
      Key::fromString("8b3e4f2a-1d5c-4e7b-a9f3-6c2d8e4b1a7f"s),  // libav
      Key::fromString("ae78b7c6-6400-483e-b45b-fd6ff87ec700"s),  // NDI input
      Key::fromString("07651c13-83de-48b8-a450-abe2891051e8"s),  // NDI output
      Key::fromString("8f2b6c4d-1a3e-4f5b-9c7d-0e1f2a3b4c5d"s)}; // Ableton Link
  for(const auto& k : keys)
    if(k == p)
      return true;
  return false;
}

struct BridgeChannel
{
  std::shared_ptr<ossia::audio_bridge> bridge;
  int channel{-1};
};

//! The bridge carrying the device's channel `ch`, counted over its audio
//! parameters in tree order
template <typename Param>
BridgeChannel findChannel(ossia::net::node_base& root, int ch)
{
  BridgeChannel res;
  auto visit = [&](auto& self, ossia::net::node_base& n) -> void {
    if(res.bridge)
      return;
    if(auto p = dynamic_cast<Param*>(n.get_parameter()))
    {
      const int nch = p->bridge().channels();
      if(ch < nch)
      {
        res = {p->shared_bridge(), ch};
        return;
      }
      ch -= nch;
    }
    for(auto& c : n.children())
      self(self, *c);
  };
  if(ch >= 0)
    visit(visit, root);
  return res;
}
}
QString LtcSyncFactory::kind() const
{
  return QStringLiteral("ltc");
}
QString LtcSyncFactory::prettyName() const
{
  return QObject::tr("Linear Time Code");
}
QString LtcSyncFactory::shortName() const
{
  return QStringLiteral("LTC");
}
bool LtcSyncFactory::isClock() const
{
  return true;
}
bool LtcSyncFactory::supports(const UuidKey<Device::ProtocolFactory>& p) const
{
  return p == mainAudio() || bridgedAudio(p);
}

std::vector<Sync::Option> LtcSyncFactory::options() const
{
  Sync::Option in{"in", QObject::tr("Input"), Sync::Option::Int, "1", {}, {}, 1, 256};
  in.receiveOnly = true;
  Sync::Option out{"out", QObject::tr("Output"), Sync::Option::Int, "1", {}, {}, 1, 256};
  out.sendOnly = true;
  Sync::Option offset{
      "offset", QObject::tr("Offset"), Sync::Option::Double, "0", {}, {}, -86400, 86400};
  offset.suffix = QStringLiteral(" s");
  offset.sendOnly = true;
  return {in, out, Sync::timecodeRateOption(), offset};
}

std::shared_ptr<ossia::sync::endpoint>
LtcSyncFactory::make(Device::DeviceInterface& dev, const Device::SyncEndpointSettings& s) const
{
  auto d = dev.getDevice();
  if(!d)
    return {};

  ltc_endpoint_options o;
  o.receive = s.receive;
  o.send = s.send;
  o.input_channel = option(s, "in").toInt() - 1;
  o.output_channel = option(s, "out").toInt() - 1;
  o.rate = Sync::timecodeRate(option(s, "fps"));
  o.offset = option(s, "offset").toDouble();
  const double rate = Audio::execution_sample_rate.load();

  auto& proto = d->get_protocol();
  if(typeid(proto) == typeid(ossia::audio_protocol))
  {
    auto ep = std::make_shared<ltc_endpoint>(o);
    ep->prepare(rate);
    return ep;
  }

  BridgeChannel in, out;
  if(auto card = dynamic_cast<ossia::bridged_audio_protocol*>(&proto))
  {
    if(o.input_channel >= 0 && o.input_channel < card->inputs())
      in = {card->input_bridge(), o.input_channel};
    if(o.output_channel >= 0 && o.output_channel < card->outputs())
      out = {card->output_bridge(), o.output_channel};
  }
  else
  {
    in = findChannel<ossia::bridged_audio_input_parameter>(
        d->get_root_node(), o.input_channel);
    out = findChannel<ossia::bridged_audio_output_parameter>(
        d->get_root_node(), o.output_channel);
  }
  o.receive = o.receive && in.bridge;
  o.send = o.send && out.bridge;
  if(!o.receive && !o.send)
    return {};
  o.input_channel = in.channel;
  o.output_channel = out.channel;
  auto ep = std::make_shared<ltc_bridge_endpoint>(o, in.bridge, out.bridge);
  ep->prepare(rate);
  ep->attach();
  return ep;
}

QString DvsSyncFactory::kind() const
{
  return QStringLiteral("dvs");
}
QString DvsSyncFactory::prettyName() const
{
  return QObject::tr("Control vinyl");
}
QString DvsSyncFactory::shortName() const
{
  return QStringLiteral("DVS");
}
bool DvsSyncFactory::isClock() const
{
  return true;
}
bool DvsSyncFactory::supports(const UuidKey<Device::ProtocolFactory>& p) const
{
  return p == mainAudio() || bridgedAudio(p);
}
bool DvsSyncFactory::canSend(const UuidKey<Device::ProtocolFactory>&) const
{
  return false;
}

std::vector<Sync::Option> DvsSyncFactory::options() const
{
  Sync::Option in{"in", QObject::tr("Input"), Sync::Option::Int, "1", {}, {}, 1, 255};
  Sync::Option vinyl{
      "vinyl",
      QObject::tr("Vinyl"),
      Sync::Option::Choice,
      "serato_2a",
      {"serato_2a", "serato_2b", "serato_cd", "traktor_a", "traktor_b", "mixvibes_v2",
       "mixvibes_7inch", "pioneer_a", "pioneer_b"},
      {QStringLiteral("Serato A"), QStringLiteral("Serato B"), QStringLiteral("Serato CD"),
       QStringLiteral("Traktor A"), QStringLiteral("Traktor B"),
       QStringLiteral("MixVibes V2"), QStringLiteral("MixVibes 7\""),
       QStringLiteral("Pioneer A"), QStringLiteral("Pioneer B")}};
  Sync::Option speed{
      "rpm", QObject::tr("Speed"), Sync::Option::Choice, "33", {"33", "45"},
      {QStringLiteral("33 rpm"), QStringLiteral("45 rpm")}};
  Sync::Option leadin{
      "leadin", QObject::tr("Lead-in"), Sync::Option::Double, "0", {}, {}, 0, 60};
  leadin.suffix = QStringLiteral(" s");
  return {in, vinyl, speed, leadin};
}

std::shared_ptr<ossia::sync::endpoint>
DvsSyncFactory::make(Device::DeviceInterface& dev, const Device::SyncEndpointSettings& s) const
{
  auto d = dev.getDevice();
  if(!d || !s.receive)
    return {};
  dvs_endpoint_options o;
  o.input_channel = option(s, "in").toInt() - 1;
  o.vinyl = option(s, "vinyl").toStdString();
  o.rpm_45 = option(s, "rpm") == "45";
  o.leadin = option(s, "leadin").toDouble();
  const double rate = Audio::execution_sample_rate.load();

  auto& proto = d->get_protocol();
  std::shared_ptr<dvs_endpoint> ep;
  if(typeid(proto) == typeid(ossia::audio_protocol))
  {
    ep = std::make_shared<dvs_endpoint>(o);
  }
  else
  {
    BridgeChannel in;
    if(auto card = dynamic_cast<ossia::bridged_audio_protocol*>(&proto))
    {
      if(o.input_channel >= 0 && o.input_channel + 1 < card->inputs())
        in = {card->input_bridge(), o.input_channel};
    }
    else
    {
      in = findChannel<ossia::bridged_audio_input_parameter>(
          d->get_root_node(), o.input_channel);
    }
    if(!in.bridge || in.channel + 1 >= in.bridge->channels())
      return {};
    o.input_channel = in.channel;
    ep = std::make_shared<dvs_endpoint>(o, in.bridge);
  }
  if(!ep->prepare(rate))
    return {};
  ep->attach();
  return ep;
}

void ltc_sync_factories(
    std::vector<score::InterfaceBase*>& fx, const score::ApplicationContext& ctx,
    const score::InterfaceKey& key)
{
  if(key == Sync::EndpointFactory::static_interfaceKey())
  {
    fx.push_back(new LtcSyncFactory);
    fx.push_back(new DvsSyncFactory);
  }
}
}
