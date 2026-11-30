// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/usb/ch9.hpp"
#include "iris/usb/descriptors.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <span>

using namespace iris::usb;
using iris::core::error;

// ── file-local ────────────────────────────────────────────────
namespace
{
void check_endpoint(speed bus_speed, uint8_t type, uint16_t packet, uint8_t interval, bool valid)
{
    const endpoint_descriptor ep{0x81, type, packet, interval};
    EXPECT_EQ(validate_endpoint(ep, bus_speed), valid ? error::ok : error::malformed)
        << "speed=" << static_cast<int>(bus_speed) << " type=" << +type << " packet=" << packet
        << " interval=" << +interval;
}
} // namespace

// ── descriptor tests ──────────────────────────────────────────
// USB-CH9-004/005, USB-IAD-001, USB-LPM-001: USB-2.0 Tables 9-8..16,
// PDF pp.290-302; IAD ECN pp.3-5; LPM ECN p.9, errata pp.2-3.
TEST(DescriptorCodec, device_round_trip)
{
    const device_descriptor original{512U, 239U, 2U, 1U, 64U, 4660U, 22136U, 256U, 1U, 2U, 3U, 1U};
    const std::array<uint8_t, 18> golden{18, 1,   0,  2, 239, 2, 1, 64, 52,
                                         18, 120, 86, 0, 1,   1, 2, 3,  1};
    std::array<uint8_t, 19> wire{};
    wire.back() = 0xa5;
    ASSERT_EQ(original.encode(wire), error::ok);
    EXPECT_TRUE(std::equal(golden.begin(), golden.end(), wire.begin()));
    EXPECT_EQ(wire.back(), 0xa5);
    const iris::core::result<device_descriptor> decoded = device_descriptor::decode(wire);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value(), original);
}
TEST(DescriptorCodec, device_malformed)
{
    std::array<uint8_t, 18> wire{18, 1, 0, 2, 239, 2, 1, 64, 52, 18, 120, 86, 0, 1, 1, 2, 3, 1};
    for (size_t size = 0; size < wire.size(); ++size)
    {
        EXPECT_EQ(device_descriptor::decode(std::span<const uint8_t>(wire).first(size)).err(),
                  error::invalid_length);
        EXPECT_EQ(device_descriptor{}.encode(std::span<uint8_t>(wire).first(size)),
                  error::invalid_length);
    }
    wire[0] = 17;
    EXPECT_EQ(device_descriptor::decode(wire).err(), error::malformed);
    wire[0] = 18;
    wire[1] = 0xff;
    EXPECT_EQ(device_descriptor::decode(wire).err(), error::malformed);
}
TEST(DescriptorCodec, device_qualifier_round_trip)
{
    const device_qualifier_descriptor original{512U, 0U, 0U, 0U, 64U, 1U, 0U};
    const std::array<uint8_t, 10> golden{10, 6, 0, 2, 0, 0, 0, 64, 1, 0};
    std::array<uint8_t, 11> wire{};
    wire.back() = 0xa5;
    ASSERT_EQ(original.encode(wire), error::ok);
    EXPECT_TRUE(std::equal(golden.begin(), golden.end(), wire.begin()));
    EXPECT_EQ(wire.back(), 0xa5);
    const iris::core::result<device_qualifier_descriptor> decoded =
        device_qualifier_descriptor::decode(wire);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value(), original);
}
TEST(DescriptorCodec, device_qualifier_malformed)
{
    std::array<uint8_t, 10> wire{10, 6, 0, 2, 0, 0, 0, 64, 1, 0};
    for (size_t size = 0; size < wire.size(); ++size)
    {
        EXPECT_EQ(
            device_qualifier_descriptor::decode(std::span<const uint8_t>(wire).first(size)).err(),
            error::invalid_length);
        EXPECT_EQ(device_qualifier_descriptor{}.encode(std::span<uint8_t>(wire).first(size)),
                  error::invalid_length);
    }
    wire[0] = 9;
    EXPECT_EQ(device_qualifier_descriptor::decode(wire).err(), error::malformed);
    wire[0] = 10;
    wire[1] = 0xff;
    EXPECT_EQ(device_qualifier_descriptor::decode(wire).err(), error::malformed);
}
TEST(DescriptorCodec, configuration_round_trip)
{
    const configuration_descriptor original{25U, 1U, 1U, 0U, 128U, 50U};
    const std::array<uint8_t, 9> golden{9, 2, 25, 0, 1, 1, 0, 128, 50};
    std::array<uint8_t, 10> wire{};
    wire.back() = 0xa5;
    ASSERT_EQ(original.encode(wire), error::ok);
    EXPECT_TRUE(std::equal(golden.begin(), golden.end(), wire.begin()));
    EXPECT_EQ(wire.back(), 0xa5);
    const iris::core::result<configuration_descriptor> decoded =
        configuration_descriptor::decode(wire);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value(), original);
}
TEST(DescriptorCodec, configuration_malformed)
{
    std::array<uint8_t, 9> wire{9, 2, 25, 0, 1, 1, 0, 128, 50};
    for (size_t size = 0; size < wire.size(); ++size)
    {
        EXPECT_EQ(
            configuration_descriptor::decode(std::span<const uint8_t>(wire).first(size)).err(),
            error::invalid_length);
        EXPECT_EQ(configuration_descriptor{}.encode(std::span<uint8_t>(wire).first(size)),
                  error::invalid_length);
    }
    wire[0] = 8;
    EXPECT_EQ(configuration_descriptor::decode(wire).err(), error::malformed);
    wire[0] = 9;
    wire[1] = 0xff;
    EXPECT_EQ(configuration_descriptor::decode(wire).err(), error::malformed);
}
TEST(DescriptorCodec, other_speed_configuration_round_trip)
{
    const other_speed_configuration_descriptor original{25U, 1U, 1U, 0U, 128U, 50U};
    const std::array<uint8_t, 9> golden{9, 7, 25, 0, 1, 1, 0, 128, 50};
    std::array<uint8_t, 10> wire{};
    wire.back() = 0xa5;
    ASSERT_EQ(original.encode(wire), error::ok);
    EXPECT_TRUE(std::equal(golden.begin(), golden.end(), wire.begin()));
    EXPECT_EQ(wire.back(), 0xa5);
    const iris::core::result<other_speed_configuration_descriptor> decoded =
        other_speed_configuration_descriptor::decode(wire);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value(), original);
}
TEST(DescriptorCodec, other_speed_configuration_malformed)
{
    std::array<uint8_t, 9> wire{9, 7, 25, 0, 1, 1, 0, 128, 50};
    for (size_t size = 0; size < wire.size(); ++size)
    {
        EXPECT_EQ(
            other_speed_configuration_descriptor::decode(std::span<const uint8_t>(wire).first(size))
                .err(),
            error::invalid_length);
        EXPECT_EQ(
            other_speed_configuration_descriptor{}.encode(std::span<uint8_t>(wire).first(size)),
            error::invalid_length);
    }
    wire[0] = 8;
    EXPECT_EQ(other_speed_configuration_descriptor::decode(wire).err(), error::malformed);
    wire[0] = 9;
    wire[1] = 0xff;
    EXPECT_EQ(other_speed_configuration_descriptor::decode(wire).err(), error::malformed);
}
TEST(DescriptorCodec, interface_round_trip)
{
    const interface_descriptor original{0U, 1U, 2U, 255U, 3U, 4U, 5U};
    const std::array<uint8_t, 9> golden{9, 4, 0, 1, 2, 255, 3, 4, 5};
    std::array<uint8_t, 10> wire{};
    wire.back() = 0xa5;
    ASSERT_EQ(original.encode(wire), error::ok);
    EXPECT_TRUE(std::equal(golden.begin(), golden.end(), wire.begin()));
    EXPECT_EQ(wire.back(), 0xa5);
    const iris::core::result<interface_descriptor> decoded = interface_descriptor::decode(wire);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value(), original);
}
TEST(DescriptorCodec, interface_malformed)
{
    std::array<uint8_t, 9> wire{9, 4, 0, 1, 2, 255, 3, 4, 5};
    for (size_t size = 0; size < wire.size(); ++size)
    {
        EXPECT_EQ(interface_descriptor::decode(std::span<const uint8_t>(wire).first(size)).err(),
                  error::invalid_length);
        EXPECT_EQ(interface_descriptor{}.encode(std::span<uint8_t>(wire).first(size)),
                  error::invalid_length);
    }
    wire[0] = 8;
    EXPECT_EQ(interface_descriptor::decode(wire).err(), error::malformed);
    wire[0] = 9;
    wire[1] = 0xff;
    EXPECT_EQ(interface_descriptor::decode(wire).err(), error::malformed);
}
TEST(DescriptorCodec, endpoint_round_trip)
{
    const endpoint_descriptor original{129U, 3U, 5120U, 1U};
    const std::array<uint8_t, 7> golden{7, 5, 129, 3, 0, 20, 1};
    std::array<uint8_t, 8> wire{};
    wire.back() = 0xa5;
    ASSERT_EQ(original.encode(wire), error::ok);
    EXPECT_TRUE(std::equal(golden.begin(), golden.end(), wire.begin()));
    EXPECT_EQ(wire.back(), 0xa5);
    const iris::core::result<endpoint_descriptor> decoded = endpoint_descriptor::decode(wire);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value(), original);
}
TEST(DescriptorCodec, endpoint_malformed)
{
    std::array<uint8_t, 7> wire{7, 5, 129, 3, 0, 20, 1};
    for (size_t size = 0; size < wire.size(); ++size)
    {
        EXPECT_EQ(endpoint_descriptor::decode(std::span<const uint8_t>(wire).first(size)).err(),
                  error::invalid_length);
        EXPECT_EQ(endpoint_descriptor{}.encode(std::span<uint8_t>(wire).first(size)),
                  error::invalid_length);
    }
    wire[0] = 6;
    EXPECT_EQ(endpoint_descriptor::decode(wire).err(), error::malformed);
    wire[0] = 7;
    wire[1] = 0xff;
    EXPECT_EQ(endpoint_descriptor::decode(wire).err(), error::malformed);
}
TEST(DescriptorCodec, interface_association_round_trip)
{
    const interface_association_descriptor original{0U, 2U, 2U, 2U, 1U, 4U};
    const std::array<uint8_t, 8> golden{8, 11, 0, 2, 2, 2, 1, 4};
    std::array<uint8_t, 9> wire{};
    wire.back() = 0xa5;
    ASSERT_EQ(original.encode(wire), error::ok);
    EXPECT_TRUE(std::equal(golden.begin(), golden.end(), wire.begin()));
    EXPECT_EQ(wire.back(), 0xa5);
    const iris::core::result<interface_association_descriptor> decoded =
        interface_association_descriptor::decode(wire);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value(), original);
}
TEST(DescriptorCodec, interface_association_malformed)
{
    std::array<uint8_t, 8> wire{8, 11, 0, 2, 2, 2, 1, 4};
    for (size_t size = 0; size < wire.size(); ++size)
    {
        EXPECT_EQ(
            interface_association_descriptor::decode(std::span<const uint8_t>(wire).first(size))
                .err(),
            error::invalid_length);
        EXPECT_EQ(interface_association_descriptor{}.encode(std::span<uint8_t>(wire).first(size)),
                  error::invalid_length);
    }
    wire[0] = 7;
    EXPECT_EQ(interface_association_descriptor::decode(wire).err(), error::malformed);
    wire[0] = 8;
    wire[1] = 0xff;
    EXPECT_EQ(interface_association_descriptor::decode(wire).err(), error::malformed);
}
TEST(DescriptorCodec, bos_round_trip)
{
    const bos_descriptor original{12U, 1U};
    const std::array<uint8_t, 5> golden{5, 15, 12, 0, 1};
    std::array<uint8_t, 6> wire{};
    wire.back() = 0xa5;
    ASSERT_EQ(original.encode(wire), error::ok);
    EXPECT_TRUE(std::equal(golden.begin(), golden.end(), wire.begin()));
    EXPECT_EQ(wire.back(), 0xa5);
    const iris::core::result<bos_descriptor> decoded = bos_descriptor::decode(wire);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value(), original);
}
TEST(DescriptorCodec, bos_malformed)
{
    std::array<uint8_t, 5> wire{5, 15, 12, 0, 1};
    for (size_t size = 0; size < wire.size(); ++size)
    {
        EXPECT_EQ(bos_descriptor::decode(std::span<const uint8_t>(wire).first(size)).err(),
                  error::invalid_length);
        EXPECT_EQ(bos_descriptor{}.encode(std::span<uint8_t>(wire).first(size)),
                  error::invalid_length);
    }
    wire[0] = 4;
    EXPECT_EQ(bos_descriptor::decode(wire).err(), error::malformed);
    wire[0] = 5;
    wire[1] = 0xff;
    EXPECT_EQ(bos_descriptor::decode(wire).err(), error::malformed);
}
TEST(DescriptorCodec, usb20_extension_round_trip)
{
    const usb20_extension_descriptor original{2U, 43806U};
    const std::array<uint8_t, 7> golden{7, 16, 2, 30, 171, 0, 0};
    std::array<uint8_t, 8> wire{};
    wire.back() = 0xa5;
    ASSERT_EQ(original.encode(wire), error::ok);
    EXPECT_TRUE(std::equal(golden.begin(), golden.end(), wire.begin()));
    EXPECT_EQ(wire.back(), 0xa5);
    const iris::core::result<usb20_extension_descriptor> decoded =
        usb20_extension_descriptor::decode(wire);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value(), original);
}
TEST(DescriptorCodec, usb20_extension_malformed)
{
    std::array<uint8_t, 7> wire{7, 16, 2, 30, 171, 0, 0};
    for (size_t size = 0; size < wire.size(); ++size)
    {
        EXPECT_EQ(
            usb20_extension_descriptor::decode(std::span<const uint8_t>(wire).first(size)).err(),
            error::invalid_length);
        EXPECT_EQ(usb20_extension_descriptor{}.encode(std::span<uint8_t>(wire).first(size)),
                  error::invalid_length);
    }
    wire[0] = 6;
    EXPECT_EQ(usb20_extension_descriptor::decode(wire).err(), error::malformed);
    wire[0] = 7;
    wire[1] = 0xff;
    EXPECT_EQ(usb20_extension_descriptor::decode(wire).err(), error::malformed);
}

// USB-CH9-004: USB-2.0 Tables 9-15/16, PDF pp.301-302; Unicode ECN p.2.
TEST(DescriptorCodec, strings_round_trip)
{
    string_zero_descriptor languages{};
    languages.count = 2;
    languages.langids[0] = 0x0409;
    languages.langids[1] = 0x0411;
    std::array<uint8_t, 254> wire{};
    ASSERT_EQ(languages.encode(wire), error::ok);
    EXPECT_EQ(wire[2], 9);
    EXPECT_EQ(wire[3], 4);
    const iris::core::result<string_zero_descriptor> decoded = string_zero_descriptor::decode(wire);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value().count, 2U);
    EXPECT_EQ(decoded.value().langids[1], 0x0411);
    string_descriptor text{};
    text.count = 3;
    text.code_units[0] = 0x0041;
    text.code_units[1] = 0xd83d;
    text.code_units[2] = 0xde00;
    ASSERT_EQ(text.encode(wire), error::ok);
    EXPECT_EQ(wire[4], 0x3d);
    EXPECT_EQ(wire[5], 0xd8);
    const iris::core::result<string_descriptor> parsed = string_descriptor::decode(wire);
    ASSERT_TRUE(parsed);
    EXPECT_EQ(parsed.value().count, 3U);
    EXPECT_EQ(parsed.value().code_units[2], 0xde00);
    ASSERT_EQ(string_descriptor::encode_ascii("USB", wire), error::ok);
    EXPECT_EQ(wire[0], 8);
    EXPECT_EQ(wire[2], 'U');
    EXPECT_EQ(wire[3], 0);
    ASSERT_EQ(
        string_descriptor::encode_utf16(std::span<const uint16_t>(text.code_units).first(3), wire),
        error::ok);
    EXPECT_EQ(wire[6], 0);
    EXPECT_EQ(wire[7], 0xde);
}

TEST(DescriptorCodec, strings_malformed_and_limits)
{
    std::array<uint8_t, 254> wire{};
    string_descriptor text{};
    string_zero_descriptor languages{};
    EXPECT_EQ(text.encode({}), error::invalid_length);
    EXPECT_EQ(languages.encode({}), error::invalid_length);
    for (size_t size = 0; size < 2; ++size)
    {
        EXPECT_EQ(string_descriptor::decode(std::span<const uint8_t>(wire).first(size)).err(),
                  error::invalid_length);
        EXPECT_EQ(string_zero_descriptor::decode(std::span<const uint8_t>(wire).first(size)).err(),
                  error::invalid_length);
    }
    for (const uint8_t length : std::array<uint8_t, 4>{0, 1, 3, 255})
    {
        wire[0] = length;
        wire[1] = 3;
        EXPECT_FALSE(string_descriptor::decode(wire));
        EXPECT_FALSE(string_zero_descriptor::decode(wire));
    }
    wire[0] = 4;
    wire[1] = 3;
    EXPECT_EQ(string_descriptor::decode(std::span<const uint8_t>(wire).first(3)).err(),
              error::invalid_length);
    EXPECT_EQ(string_zero_descriptor::decode(std::span<const uint8_t>(wire).first(3)).err(),
              error::invalid_length);
    wire[1] = 4;
    EXPECT_EQ(string_descriptor::decode(wire).err(), error::malformed);
    EXPECT_EQ(string_zero_descriptor::decode(wire).err(), error::malformed);
    text.count = 127;
    languages.count = 127;
    EXPECT_EQ(text.encode(wire), error::invalid_length);
    EXPECT_EQ(languages.encode(wire), error::invalid_length);
    text.count = 126;
    languages.count = 126;
    EXPECT_EQ(text.encode(wire), error::ok);
    EXPECT_EQ(languages.encode(wire), error::ok);
    EXPECT_TRUE(string_zero_descriptor::decode(wire));
    EXPECT_TRUE(string_descriptor::decode(wire));
    EXPECT_EQ(string_descriptor::encode_ascii("\x80", wire), error::invalid_argument);
    EXPECT_EQ(string_descriptor::encode_ascii("a", {}), error::invalid_length);
    EXPECT_EQ(string_descriptor::encode_ascii("", wire), error::ok);
    EXPECT_EQ(string_descriptor::encode_utf16({}, wire), error::ok);
    const std::array<uint16_t, 127> too_long{};
    EXPECT_EQ(string_descriptor::encode_utf16(too_long, wire), error::invalid_length);
    const std::array<char, 127> too_long_ascii{};
    EXPECT_EQ(string_descriptor::encode_ascii(
                  std::string_view(too_long_ascii.data(), too_long_ascii.size()), wire),
              error::invalid_length);
    for (const uint16_t unit : std::array<uint16_t, 2>{0xd800, 0xdc00})
    {
        text.count = 1;
        text.code_units[0] = unit;
        EXPECT_EQ(text.encode(wire), error::malformed);
        wire[0] = 4;
        wire[1] = 3;
        wire[2] = static_cast<uint8_t>(unit);
        wire[3] = static_cast<uint8_t>(unit >> 8U);
        EXPECT_EQ(string_descriptor::decode(wire).err(), error::malformed);
    }
    text.count = 2;
    text.code_units[0] = 0xd800;
    text.code_units[1] = 'A';
    EXPECT_EQ(text.encode(wire), error::malformed);
}

// USB-CH9-004: USB-2.0 §9.6.3, Table 9-10, PDF pp.293-294.
TEST(ConfigurationWalker, ordered_and_bounded)
{
    const std::array<uint8_t, 20> blob{9, 2, 20, 0, 1,   1, 0, 128, 50, 9,
                                       4, 0, 0,  0, 255, 0, 0, 0,   2,  255};
    iris::core::result<configuration_walker> walker = configuration_walker::create(blob);
    ASSERT_TRUE(walker);
    for (const uint8_t type : std::array<uint8_t, 3>{2, 4, 255})
    {
        const iris::core::result<std::span<const uint8_t>> entry = walker.value().next();
        ASSERT_TRUE(entry);
        EXPECT_EQ(entry.value()[1], type);
    }
    EXPECT_EQ(walker.value().next().err(), error::not_found);
    EXPECT_EQ(walker.value().next().err(), error::not_found);
}
TEST(ConfigurationWalker, malformed)
{
    std::array<uint8_t, 11> blob{9, 2, 11, 0, 0, 1, 0, 128, 0, 2, 255};
    for (size_t size = 0; size < blob.size(); ++size)
    {
        EXPECT_FALSE(configuration_walker::create(std::span<const uint8_t>(blob).first(size)));
    }
    for (const uint8_t length : std::array<uint8_t, 4>{0, 1, 3, 255})
    {
        blob[9] = length;
        EXPECT_FALSE(configuration_walker::create(blob));
    }
    blob[9] = 2;
    for (const uint8_t total : std::array<uint8_t, 4>{0, 8, 10, 12})
    {
        blob[2] = total;
        EXPECT_FALSE(configuration_walker::create(blob));
    }
    blob[2] = 11;
    blob[1] = 7;
    EXPECT_TRUE(configuration_walker::create(blob));
    blob[1] = 4;
    EXPECT_FALSE(configuration_walker::create(blob));
    blob[1] = 2;
    blob[0] = 8;
    EXPECT_FALSE(configuration_walker::create(blob));
}

// USB-XFER-001: USB-2.0 §5.5.3, PDF p.67 (printed p.39).
TEST(EndpointValidation, control_packet_sizes)
{
    for (const uint16_t size : std::array<uint16_t, 9>{0, 7, 8, 9, 16, 32, 64, 65, 512})
    {
        check_endpoint(speed::low, 0, size, 0, size == 8);
        check_endpoint(speed::full, 0, size, 0,
                       size == 8 || size == 16 || size == 32 || size == 64);
        check_endpoint(speed::high, 0, size, 0, size == 64);
    }
}
// USB-XFER-004: USB-2.0 §5.8.3, PDF p.81 (printed p.53).
TEST(EndpointValidation, bulk_packet_sizes_and_low_speed_prohibition)
{
    for (const uint16_t size : std::array<uint16_t, 11>{0, 7, 8, 9, 16, 32, 64, 65, 511, 512, 513})
    {
        check_endpoint(speed::low, 2, size, 0, false);
        check_endpoint(speed::full, 2, size, 0,
                       size == 8 || size == 16 || size == 32 || size == 64);
        check_endpoint(speed::high, 2, size, 0, size == 512);
    }
}
// USB-XFER-005: USB-2.0 §5.7.3, PDF p.76 (printed p.48), explicitly includes zero.
TEST(EndpointValidation, interrupt_packet_limits)
{
    for (const uint16_t size : std::array<uint16_t, 8>{0, 1, 8, 9, 64, 65, 1024, 1025})
    {
        check_endpoint(speed::low, 3, size, 1, size <= 8);
        check_endpoint(speed::full, 3, size, 1, size <= 64);
        check_endpoint(speed::high, 3, size, 1, size <= 1024);
    }
}
// USB-XFER-006: USB-2.0 §5.6.3/4, PDF pp.72,75 (printed pp.44,47).
TEST(EndpointValidation, isochronous_packet_limits_and_low_speed_prohibition)
{
    for (const uint16_t size : std::array<uint16_t, 5>{0, 1, 1023, 1024, 1025})
    {
        check_endpoint(speed::low, 1, size, 1, false);
        check_endpoint(speed::full, 1, size, 1, size <= 1023);
        check_endpoint(speed::high, 1, size, 1, size <= 1024);
    }
}
// USB-XFER-005/006: USB-2.0 Table 9-14, PDF p.301; §5.6.4/5.7.4 pp.75,80.
TEST(EndpointValidation, high_bandwidth_transaction_limits)
{
    for (const uint8_t type : std::array<uint8_t, 2>{1, 3})
    {
        for (const uint16_t extra : std::array<uint16_t, 4>{0, 1, 2, 3})
        {
            for (const uint16_t size :
                 std::array<uint16_t, 8>{0, 1, 512, 513, 682, 683, 1024, 1025})
            {
                const uint16_t packet = static_cast<uint16_t>(size | (extra << 11U));
                const bool valid = extra < 3 && size <= 1024 &&
                                   (extra == 0 || (extra == 1 ? size >= 513 : size >= 683));
                check_endpoint(speed::high, type, packet, 1, valid);
                if (extra != 0)
                {
                    check_endpoint(speed::full, type, packet, 1, false);
                    check_endpoint(speed::low, type, packet, 1, false);
                    check_endpoint(speed::high, type, packet, 2, false);
                }
            }
        }
    }
    for (const uint8_t type : std::array<uint8_t, 2>{0, 2})
    {
        check_endpoint(speed::high, type, static_cast<uint16_t>((type == 0 ? 64 : 512) | 0x800), 0,
                       false);
    }
}
// USB-XFER-005/006: USB-2.0 Table 9-13, PDF p.299 (printed p.271).
TEST(EndpointValidation, interval_ranges)
{
    for (const uint8_t interval : std::array<uint8_t, 5>{0, 1, 16, 17, 255})
    {
        check_endpoint(speed::low, 3, 8, interval, interval >= 1);
        check_endpoint(speed::full, 3, 64, interval, interval >= 1);
        check_endpoint(speed::high, 3, 1024, interval, interval >= 1 && interval <= 16);
        check_endpoint(speed::full, 1, 1023, interval, interval >= 1 && interval <= 16);
        check_endpoint(speed::high, 1, 1024, interval, interval >= 1 && interval <= 16);
        check_endpoint(speed::high, 0, 64, interval, true);
        check_endpoint(speed::high, 2, 512, interval, true);
    }
}
// USB-CH9-004: USB-2.0 Table 9-13, PDF pp.297-299.
TEST(EndpointValidation, reserved_bits_and_invalid_speed)
{
    endpoint_descriptor ep{0x81, 3, 64, 1};
    ep.w_max_packet_size = 0x2040;
    EXPECT_EQ(validate_endpoint(ep, speed::full), error::malformed);
    ep.w_max_packet_size = 64;
    ep.b_endpoint_address = 0x91;
    EXPECT_EQ(validate_endpoint(ep, speed::full), error::malformed);
    ep.b_endpoint_address = 0x81;
    EXPECT_EQ(validate_endpoint(ep, static_cast<speed>(255)), error::invalid_argument);
    // bmAttributes reserved bits must be ignored by the host (Table 9-13).
    ep.bm_attributes = 0xc3;
    EXPECT_EQ(validate_endpoint(ep, speed::full), error::ok);
}

// USB-CH9-003/004/006: USB-2.0 Tables 9-4/5/6, PDF pp.279-280;
// §9.4.5 Figures 9-4..6 pp.283-284; Table 9-10 p.294;
// TEST_MODE ECN replacement Table 9-7 p.3.
TEST(Chapter9Constants, standard_requests_descriptors_features_and_status)
{
    const std::array<uint8_t, 11> requests{
        ch9::k_request_get_status,        ch9::k_request_clear_feature,
        ch9::k_request_set_feature,       ch9::k_request_set_address,
        ch9::k_request_get_descriptor,    ch9::k_request_set_descriptor,
        ch9::k_request_get_configuration, ch9::k_request_set_configuration,
        ch9::k_request_get_interface,     ch9::k_request_set_interface,
        ch9::k_request_synch_frame};
    const std::array<uint8_t, 11> expected_requests{0, 1, 3, 5, 6, 7, 8, 9, 10, 11, 12};
    EXPECT_EQ(requests, expected_requests);
    const std::array<uint8_t, 8> descriptors{ch9::k_descriptor_device,
                                             ch9::k_descriptor_configuration,
                                             ch9::k_descriptor_string,
                                             ch9::k_descriptor_interface,
                                             ch9::k_descriptor_endpoint,
                                             ch9::k_descriptor_device_qualifier,
                                             ch9::k_descriptor_other_speed_configuration,
                                             ch9::k_descriptor_interface_power};
    const std::array<uint8_t, 8> expected_descriptors{1, 2, 3, 4, 5, 6, 7, 8};
    EXPECT_EQ(descriptors, expected_descriptors);
    EXPECT_EQ(ch9::k_feature_endpoint_halt, 0);
    EXPECT_EQ(ch9::k_feature_device_remote_wakeup, 1);
    EXPECT_EQ(ch9::k_feature_test_mode, 2);
    const std::array<uint8_t, 7> selectors{ch9::k_test_j,
                                           ch9::k_test_k,
                                           ch9::k_test_se0_nak,
                                           ch9::k_test_packet,
                                           ch9::k_test_force_enable,
                                           ch9::k_test_otg_eh_06,
                                           ch9::k_test_otg_eh_07};
    const std::array<uint8_t, 7> expected_selectors{1, 2, 3, 4, 5, 6, 7};
    EXPECT_EQ(selectors, expected_selectors);
    EXPECT_EQ(ch9::k_configuration_required, 0x80);
    EXPECT_EQ(ch9::k_configuration_self_powered, 0x40);
    EXPECT_EQ(ch9::k_configuration_remote_wakeup, 0x20);
    EXPECT_EQ(ch9::k_status_device_self_powered, 1);
    EXPECT_EQ(ch9::k_status_device_remote_wakeup, 2);
    EXPECT_EQ(ch9::k_status_endpoint_halt, 1);
    EXPECT_EQ(ch9::k_status_interface, 0);
}
// USB-IAD-001/USB-LPM-001: IAD ECN p.3; USB-IAD-CLASS-1.0 Table 1-1 p.5;
// LPM ECN Table 3-1 p.9. Numeric BOS/capability codes: local USB-3.2 Rev 1.1
// Table 9-6 (PDF p.363, printed p.332); the LPM ECN delegates these to Wireless USB.
TEST(Chapter9Constants, extension_codes)
{
    EXPECT_EQ(ch9::k_descriptor_otg, 9);
    EXPECT_EQ(ch9::k_descriptor_debug, 10);
    EXPECT_EQ(ch9::k_descriptor_interface_association, 11);
    EXPECT_EQ(ch9::k_descriptor_bos, 15);
    EXPECT_EQ(ch9::k_descriptor_device_capability, 16);
    EXPECT_EQ(ch9::k_capability_usb20_extension, 2);
    EXPECT_EQ(ch9::k_iad_device_class, 0xef);
    EXPECT_EQ(ch9::k_iad_device_sub_class, 2);
    EXPECT_EQ(ch9::k_iad_device_protocol, 1);
}
// USB-LPM-001: USB-2.0 LPM ECN Table 3-1 p.9, errata pp.2-3.
TEST(DescriptorCodec, extension_rejects_wrong_capability_subtype)
{
    std::array<uint8_t, 7> wire{7, 16, 1, 2, 0, 0, 0};
    EXPECT_EQ(usb20_extension_descriptor::decode(wire).err(), error::malformed);
    usb20_extension_descriptor extension{};
    extension.b_dev_capability_type = 1;
    EXPECT_EQ(extension.encode(wire), error::malformed);
}
// USB-CH9-004: USB-2.0 Table 9-16 PDF p.302, Unicode ECN p.2.
TEST(DescriptorCodec, string_exact_capacity_and_short_buffers)
{
    std::array<uint8_t, 254> wire{};
    string_descriptor text{};
    text.count = 126;
    text.code_units.fill('A');
    string_zero_descriptor languages{};
    languages.count = 126;
    languages.langids.fill(0x0409);
    for (size_t size = 0; size < wire.size(); ++size)
    {
        const std::span<uint8_t> short_buffer = std::span<uint8_t>(wire).first(size);
        EXPECT_EQ(text.encode(short_buffer), error::invalid_length);
        EXPECT_EQ(languages.encode(short_buffer), error::invalid_length);
    }
    EXPECT_EQ(text.encode(wire), error::ok);
    const iris::core::result<string_descriptor> parsed = string_descriptor::decode(wire);
    ASSERT_TRUE(parsed);
    EXPECT_EQ(parsed.value().count, 126U);
    EXPECT_EQ(parsed.value().code_units, text.code_units);
    for (size_t size = 0; size < wire.size(); ++size)
    {
        EXPECT_FALSE(string_descriptor::decode(std::span<const uint8_t>(wire).first(size)));
        EXPECT_FALSE(string_zero_descriptor::decode(std::span<const uint8_t>(wire).first(size)));
    }
    const std::array<char, 126> ascii{};
    EXPECT_EQ(string_descriptor::encode_ascii(std::string_view(ascii.data(), ascii.size()), wire),
              error::ok);
    EXPECT_EQ(wire[0], 254);
    wire[0] = 2;
    wire[1] = 3;
    const iris::core::result<string_descriptor> empty = string_descriptor::decode(wire);
    ASSERT_TRUE(empty);
    EXPECT_EQ(empty.value().count, 0U);
    const iris::core::result<string_zero_descriptor> empty_languages =
        string_zero_descriptor::decode(wire);
    ASSERT_TRUE(empty_languages);
    EXPECT_EQ(empty_languages.value().count, 0U);
}
