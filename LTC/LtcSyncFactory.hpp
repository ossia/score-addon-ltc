#pragma once

/* SPDX-License-Identifier: GPL-3.0-or-later */

#include <Sync/EndpointFactory.hpp>

#include <score/plugins/Interface.hpp>

#include <vector>

namespace score
{
struct ApplicationContext;
}

namespace ao
{
//! LTC on a channel of an audio device: the main one, or one bridged to it
class LtcSyncFactory final : public Sync::EndpointFactory
{
  SCORE_CONCRETE("4a9e2c71-8f3b-4d6e-a15c-7b2d9e0f3c84")
public:
  QString kind() const override;
  QString prettyName() const override;
  QString shortName() const override;
  bool isClock() const override;
  bool supports(const UuidKey<Device::ProtocolFactory>& p) const override;
  std::vector<Sync::Option> options() const override;
  std::shared_ptr<ossia::sync::endpoint>
  make(Device::DeviceInterface& dev, const Device::SyncEndpointSettings& s) const override;
};

//! Control vinyl on two channels of an audio device, as a clock
class DvsSyncFactory final : public Sync::EndpointFactory
{
  SCORE_CONCRETE("5b0f3d82-9a4c-4e7f-b26d-8c3e0a1f4d95")
public:
  QString kind() const override;
  QString prettyName() const override;
  QString shortName() const override;
  bool isClock() const override;
  bool supports(const UuidKey<Device::ProtocolFactory>& p) const override;
  bool canSend(const UuidKey<Device::ProtocolFactory>& p) const override;
  std::vector<Sync::Option> options() const override;
  std::shared_ptr<ossia::sync::endpoint>
  make(Device::DeviceInterface& dev, const Device::SyncEndpointSettings& s) const override;
};

void ltc_sync_factories(
    std::vector<score::InterfaceBase*>& fx, const score::ApplicationContext& ctx,
    const score::InterfaceKey& key);
}
