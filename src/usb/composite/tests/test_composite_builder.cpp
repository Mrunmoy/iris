// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_composite_builder.cpp
/// @brief Composite IAD configuration builder and descriptor_provider (USB-IAD-001).

#include "iris/core/error.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/composite/builder.hpp"
#include "iris/usb/composite/provider.hpp"
#include "iris/usb/descriptors.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>

using iris::core::error;
using iris::pal::dcd_endpoint_config;
using iris::usb::configuration_descriptor;
using iris::usb::configuration_walker;
using iris::usb::device_descriptor;
using iris::usb::endpoint_address;
using iris::usb::endpoint_descriptor;
using iris::usb::interface_association_descriptor;
using iris::usb::interface_descriptor;
using iris::usb::speed;
using iris::usb::transfer_type;
using iris::usb::ch9::k_descriptor_configuration;
using iris::usb::ch9::k_descriptor_device;
using iris::usb::ch9::k_descriptor_interface_association;
using iris::usb::ch9::k_iad_device_class;
using iris::usb::ch9::k_iad_device_protocol;
using iris::usb::ch9::k_iad_device_sub_class;
using iris::usb::composite::apply_iad_device_codes;
using iris::usb::composite::composite_provider;
using iris::usb::composite::configuration_builder;
using iris::usb::composite::endpoint_binding;

namespace
{
[[nodiscard]] std::array<uint8_t, interface_descriptor::k_size>
make_interface(const uint8_t number, const uint8_t num_endpoints,
               const uint8_t iface_class) noexcept
{
    interface_descriptor iface{};
    iface.b_interface_number = number;
    iface.b_alternate_setting = 0U;
    iface.b_num_endpoints = num_endpoints;
    iface.b_interface_class = iface_class;
    iface.b_interface_sub_class = 0U;
    iface.b_interface_protocol = 0U;
    iface.i_interface = 0U;
    std::array<uint8_t, interface_descriptor::k_size> wire{};
    EXPECT_EQ(iface.encode(wire), error::ok);
    return wire;
}

[[nodiscard]] std::array<uint8_t, endpoint_descriptor::k_size>
make_bulk_endpoint(const uint8_t address) noexcept
{
    endpoint_descriptor ep{};
    ep.b_endpoint_address = address;
    ep.bm_attributes = 0x02U;
    ep.w_max_packet_size = 64U;
    ep.b_interval = 0U;
    std::array<uint8_t, endpoint_descriptor::k_size> wire{};
    EXPECT_EQ(ep.encode(wire), error::ok);
    return wire;
}
} // namespace

TEST(iad_device_codes, apply_multi_interface_function_codes)
{
    device_descriptor device{};
    device.b_device_class = 0U;
    apply_iad_device_codes(device);
    EXPECT_EQ(device.b_device_class, k_iad_device_class);
    EXPECT_EQ(device.b_device_sub_class, k_iad_device_sub_class);
    EXPECT_EQ(device.b_device_protocol, k_iad_device_protocol);
}

TEST(composite_builder, iad_groups_contiguous_interfaces)
{
    // CDC-like function: IAD + IF0 + IF1 with one bulk EP on IF1.
    const std::array<uint8_t, interface_descriptor::k_size> if0 = make_interface(0U, 0U, 0x02U);
    const std::array<uint8_t, interface_descriptor::k_size> if1 = make_interface(1U, 1U, 0x0AU);
    const std::array<uint8_t, endpoint_descriptor::k_size> ep = make_bulk_endpoint(0x81U);
    std::array<uint8_t, if0.size() + if1.size() + ep.size()> body{};
    size_t off = 0U;
    for (const uint8_t b : if0)
    {
        body[off++] = b;
    }
    for (const uint8_t b : if1)
    {
        body[off++] = b;
    }
    for (const uint8_t b : ep)
    {
        body[off++] = b;
    }

    interface_association_descriptor iad{};
    iad.b_first_interface = 0U;
    iad.b_interface_count = 2U;
    iad.b_function_class = 0x02U;
    iad.b_function_sub_class = 0x02U;
    iad.b_function_protocol = 0x01U;
    iad.i_function = 0U;

    configuration_builder builder{};
    ASSERT_EQ(builder.add_associated_function(iad, body), error::ok);
    EXPECT_TRUE(builder.uses_iad());
    EXPECT_EQ(builder.interface_count(), 2U);
    EXPECT_EQ(builder.next_interface_number(), 2U);

    // Second single-interface function without IAD (vendor).
    const std::array<uint8_t, interface_descriptor::k_size> if2 = make_interface(2U, 0U, 0xFFU);
    ASSERT_EQ(builder.add_interface_group(if2, 1U), error::ok);
    EXPECT_EQ(builder.interface_count(), 3U);

    static constexpr dcd_endpoint_config k_ep{endpoint_address{1U, iris::usb::direction::in},
                                              transfer_type::bulk, 64U, 1U, 0U};
    ASSERT_EQ(builder.bind_endpoints(endpoint_binding{1U, 0U, std::span{&k_ep, 1U}}), error::ok);

    const iris::core::result<std::span<const uint8_t>> config = builder.finish(1U, 0U, 0x80U, 50U);
    ASSERT_TRUE(config.has_value());
    EXPECT_EQ(config.value().size(), configuration_descriptor::k_size +
                                         interface_association_descriptor::k_size + body.size() +
                                         if2.size());

    const iris::core::result<configuration_descriptor> header =
        configuration_descriptor::decode(config.value());
    ASSERT_TRUE(header.has_value());
    EXPECT_EQ(header.value().w_total_length, config.value().size());
    EXPECT_EQ(header.value().b_num_interfaces, 3U);
    EXPECT_EQ(header.value().b_configuration_value, 1U);

    iris::core::result<configuration_walker> walker_result =
        configuration_walker::create(config.value());
    ASSERT_TRUE(walker_result.has_value());
    configuration_walker& walker = walker_result.value();
    ASSERT_TRUE(walker.next().has_value()); // configuration
    const iris::core::result<std::span<const uint8_t>> iad_bytes = walker.next();
    ASSERT_TRUE(iad_bytes.has_value());
    ASSERT_GE(iad_bytes.value().size(), 2U);
    EXPECT_EQ(iad_bytes.value()[1], k_descriptor_interface_association);
    const iris::core::result<interface_association_descriptor> decoded_iad =
        interface_association_descriptor::decode(iad_bytes.value());
    ASSERT_TRUE(decoded_iad.has_value());
    EXPECT_EQ(decoded_iad.value().b_first_interface, 0U);
    EXPECT_EQ(decoded_iad.value().b_interface_count, 2U);
}

TEST(composite_builder, rejects_non_contiguous_iad)
{
    configuration_builder builder{};
    interface_association_descriptor iad{};
    iad.b_first_interface = 1U; // should be 0
    iad.b_interface_count = 1U;
    const std::array<uint8_t, interface_descriptor::k_size> if0 = make_interface(1U, 0U, 0x03U);
    EXPECT_EQ(builder.add_associated_function(iad, if0), error::invalid_argument);
}

TEST(composite_provider, serves_iad_device_and_configuration)
{
    const std::array<uint8_t, interface_descriptor::k_size> if0 = make_interface(0U, 0U, 0x02U);
    const std::array<uint8_t, interface_descriptor::k_size> if1 = make_interface(1U, 0U, 0x0AU);
    std::array<uint8_t, if0.size() + if1.size()> body{};
    for (size_t i = 0U; i < if0.size(); ++i)
    {
        body[i] = if0[i];
    }
    for (size_t i = 0U; i < if1.size(); ++i)
    {
        body[if0.size() + i] = if1[i];
    }

    interface_association_descriptor iad{0U, 2U, 0x02U, 0x02U, 0x01U, 0U};
    configuration_builder builder{};
    ASSERT_EQ(builder.add_associated_function(iad, body), error::ok);
    ASSERT_TRUE(builder.finish(1U, 0U, 0xC0U, 0U).has_value());

    device_descriptor device{};
    device.bcd_usb = 0x0200U;
    device.b_max_packet_size0 = 64U;
    device.id_vendor = 0x1209U;
    device.id_product = 0x0001U;
    device.b_num_configurations = 0U; // provider forces 1

    composite_provider provider{};
    ASSERT_EQ(provider.load(device, builder), error::ok);
    EXPECT_TRUE(provider.uses_iad());
    EXPECT_EQ(provider.device().b_device_class, k_iad_device_class);
    EXPECT_EQ(provider.device().b_device_sub_class, k_iad_device_sub_class);
    EXPECT_EQ(provider.device().b_device_protocol, k_iad_device_protocol);
    EXPECT_EQ(provider.device().b_num_configurations, 1U);

    const iris::core::result<std::span<const uint8_t>> device_bytes =
        provider.descriptor(k_descriptor_device, 0U, 0U, speed::full);
    ASSERT_TRUE(device_bytes.has_value());
    EXPECT_EQ(device_bytes.value().size(), device_descriptor::k_size);
    EXPECT_EQ(device_bytes.value()[4], k_iad_device_class);
    EXPECT_EQ(device_bytes.value()[5], k_iad_device_sub_class);
    EXPECT_EQ(device_bytes.value()[6], k_iad_device_protocol);

    const iris::core::result<std::span<const uint8_t>> config_bytes =
        provider.descriptor(k_descriptor_configuration, 0U, 0U, speed::full);
    ASSERT_TRUE(config_bytes.has_value());
    EXPECT_EQ(config_bytes.value()[1], k_descriptor_configuration);

    const iris::core::result<uint8_t> iface_count = provider.interface_count(1U);
    ASSERT_TRUE(iface_count.has_value());
    EXPECT_EQ(iface_count.value(), 2U);
    EXPECT_TRUE(provider.self_powered(1U));
    EXPECT_FALSE(provider.remote_wakeup_supported(1U));
}

// ── USB-IAD-001 atomicity and validation ───────────────────────
TEST(CompositeRemediation, AtomicBodiesAndAttributes)
{
    configuration_builder builder;
    interface_association_descriptor iad;
    iad.b_interface_count = 1;
    iad.b_function_class = 1;
    std::array<uint8_t, configuration_builder::k_max_config_bytes> huge{};
    EXPECT_EQ(builder.add_associated_function(iad, huge), error::no_buffer);
    EXPECT_EQ(builder.interface_count(), 0);
    EXPECT_FALSE(builder.uses_iad());
    const std::array<uint8_t, 9> valid = make_interface(0, 0, 1);
    iad.b_function_class = 0;
    EXPECT_EQ(builder.add_associated_function(iad, valid), error::invalid_argument);
    iad.b_function_class = 1;
    std::array<uint8_t, 9> bad = valid;
    bad[0] = 0;
    EXPECT_FALSE(builder.add_interface_group(bad, 1) == error::ok);
    bad = valid;
    bad[0] = 10;
    EXPECT_FALSE(builder.add_interface_group(bad, 1) == error::ok);
    bad = valid;
    bad[2] = 1;
    EXPECT_FALSE(builder.add_interface_group(bad, 1) == error::ok);
    bad = valid;
    bad[3] = 1;
    EXPECT_FALSE(builder.add_interface_group(bad, 1) == error::ok);
    ASSERT_EQ(builder.add_associated_function(iad, valid), error::ok);
    EXPECT_EQ(builder.finish(1, 0, 0, 50).err(), error::invalid_argument);
    EXPECT_EQ(builder.finish(1, 0, 0x81, 50).err(), error::invalid_argument);
    const iris::core::result<std::span<const uint8_t>> finished = builder.finish(1, 0, 0x80, 50);
    ASSERT_TRUE(finished);
    EXPECT_EQ(finished.value().size(), 26);
    EXPECT_EQ(finished.value()[9], 8);
    EXPECT_EQ(finished.value()[17], 9);
}
TEST(CompositeRemediation, IndependentStringsAndEmptyLayout)
{
    configuration_builder builder;
    const std::array<uint8_t, 9> body = make_interface(0, 0, 1);
    ASSERT_EQ(builder.add_interface_group(body, 1), error::ok);
    ASSERT_TRUE(builder.finish(1, 0, 0x80, 50));
    composite_provider provider;
    ASSERT_EQ(provider.load(device_descriptor{}, builder), error::ok);
    for (uint8_t id = 1; id <= 3; ++id)
    {
        const std::array<uint8_t, 4> text{4, 3, id, 0};
        ASSERT_EQ(provider.set_string(id, text), error::ok);
    }
    for (uint8_t id = 1; id <= 3; ++id)
    {
        const iris::core::result<std::span<const uint8_t>> text =
            provider.descriptor(3, id, 0x0409, speed::full);
        ASSERT_TRUE(text);
        EXPECT_EQ(text.value()[2], id);
    }
    std::array<uint8_t, 4> bad{3, 3, 1, 0};
    EXPECT_NE(provider.set_string(1, bad), error::ok);
    bad = {4, 2, 1, 0};
    EXPECT_NE(provider.set_string(1, bad), error::ok);
    EXPECT_NE(provider.set_string_zero(bad), error::ok);
    bad = {4, 3, 1, 0};
    EXPECT_NE(provider.set_string(17, bad), error::ok);
    const iris::core::result<std::span<const dcd_endpoint_config>> layout =
        provider.endpoints(1, 0, 0, speed::full);
    ASSERT_TRUE(layout);
    EXPECT_TRUE(layout.value().empty());
    EXPECT_FALSE(provider.endpoints(1, 0, 1, speed::full));
}
