// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
/// @file test_usblab_tcp_loopback.cpp
/// @brief LINUX-USBIP real TCP management and EP0 device-stack integration.
#include "iris/device/device_stack.hpp"
#include "iris/pal/mock/mock_device_controller.hpp"
#include "iris/usb/composite/provider.hpp"
#include "iris/usb/setup_packet.hpp"
#include "iris/usbip/usbip_server.hpp"

#include <arpa/inet.h>
#include <gtest/gtest.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <thread>
namespace
{
using namespace iris;
// ── socket ownership ─────────────────────────────────────────
class socket_owner
{
public:
    explicit socket_owner(int descriptor)
        : fd(descriptor)
    {
    }
    ~socket_owner()
    {
        if (fd >= 0)
        {
            const int result = ::close(fd);
            EXPECT_EQ(result, 0);
        }
    }
    socket_owner(const socket_owner&) = delete;
    socket_owner& operator=(const socket_owner&) = delete;
    int fd;
};
[[nodiscard]] bool send_all(int fd, std::span<const uint8_t> bytes)
{
    while (!bytes.empty())
    {
        const ssize_t count = ::send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL);
        if (count <= 0)
        {
            return false;
        }
        bytes = bytes.subspan(static_cast<size_t>(count));
    }
    return true;
}
[[nodiscard]] bool receive_all(int fd, std::span<uint8_t> bytes)
{
    while (!bytes.empty())
    {
        const ssize_t count = ::recv(fd, bytes.data(), bytes.size(), 0);
        if (count <= 0)
        {
            return false;
        }
        bytes = bytes.subspan(static_cast<size_t>(count));
    }
    return true;
}
[[nodiscard]] bool set_timeout(int fd)
{
    const timeval timeout{3, 0};
    return setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0 &&
           setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) == 0;
}
// ── device-stack executor ─────────────────────────────────────
class stack_executor final : public usbip::urb_executor
{
public:
    pal::mock::mock_device_controller<> controller;
    device::device_stack<> stack;
    explicit stack_executor(const device::descriptor_provider& provider)
        : stack(controller, provider)
    {
    }
    core::result<size_t> execute(const usbip::submit_header& cmd,
                                 std::span<uint8_t> data) noexcept override
    {
        if (cmd.basic.ep != 0U || cmd.basic.direction != 1U)
        {
            return core::error::unsupported;
        }
        const core::result<usb::setup_packet> setup = usb::decode_setup(cmd.setup);
        if (!setup)
        {
            return setup.err();
        }
        const core::error injected = controller.inject_setup(setup.value());
        if (injected != core::error::ok)
        {
            return injected;
        }
        const core::error polled = stack.poll();
        if (polled != core::error::ok)
        {
            return polled;
        }
        const usb::endpoint_address in{0U, usb::direction::in};
        const std::span<uint8_t> response = controller.pending_buffer(in);
        if (!controller.has_pending(in) || response.size() > data.size())
        {
            return core::error::stall;
        }
        const size_t count = response.size();
        std::copy(response.begin(), response.end(), data.begin());
        const core::error completed =
            controller.complete_transfer(in, static_cast<uint32_t>(count));
        if (completed != core::error::ok)
        {
            return completed;
        }
        const core::error status = stack.poll();
        if (status != core::error::ok)
        {
            return status;
        }
        const core::error out = controller.complete_out_transfer({0U, usb::direction::out}, {});
        if (out != core::error::ok)
        {
            return out;
        }
        const core::error finished = stack.poll();
        if (finished != core::error::ok)
        {
            return finished;
        }
        return count;
    }
};
} // namespace
// ── TCP integration ──────────────────────────────────────────
TEST(UsbLabTcp, DevlistImportAndRealDeviceDescriptor)
{
    using namespace iris;
    usb::composite::configuration_builder builder;
    const std::array<uint8_t, 9> interface{9, 4, 0, 0, 0, 0xFF, 0, 0, 0};
    ASSERT_EQ(builder.add_interface_group(interface, 1), core::error::ok);
    ASSERT_TRUE(builder.finish(1, 0, 0x80, 50));
    usb::composite::composite_provider provider;
    usb::device_descriptor descriptor;
    descriptor.bcd_usb = 0x0200;
    descriptor.b_max_packet_size0 = 64;
    descriptor.b_num_configurations = 1;
    descriptor.id_vendor = 0x1209;
    descriptor.id_product = 0x4567;
    ASSERT_EQ(provider.load(descriptor, builder), core::error::ok);
    stack_executor executor(provider);
    ASSERT_EQ(executor.stack.start(), core::error::ok);
    ASSERT_EQ(executor.controller.inject_bus_reset(usb::speed::full), core::error::ok);
    ASSERT_EQ(executor.stack.poll(), core::error::ok);
    usbip::server server;
    usbip::exported_device exported;
    exported.device.busid[0] = '1';
    exported.device.busid[1] = '-';
    exported.device.busid[2] = '1';
    exported.device.id_vendor = descriptor.id_vendor;
    exported.device.id_product = descriptor.id_product;
    ASSERT_EQ(server.export_device(exported), core::error::ok);
    server.set_executor(executor);
    socket_owner listener(::socket(AF_INET, SOCK_STREAM, 0));
    ASSERT_GE(listener.fd, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    ASSERT_EQ(::bind(listener.fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)), 0);
    ASSERT_EQ(::listen(listener.fd, 1), 0);
    socklen_t address_size = sizeof(address);
    ASSERT_EQ(::getsockname(listener.fd, reinterpret_cast<sockaddr*>(&address), &address_size), 0);
    ASSERT_NE(ntohs(address.sin_port), 0);
    socket_owner client(::socket(AF_INET, SOCK_STREAM, 0));
    ASSERT_GE(client.fd, 0);
    ASSERT_TRUE(set_timeout(client.fd));
    ASSERT_EQ(::connect(client.fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)),
              0);
    std::jthread worker(
        [&]
        {
            socket_owner peer(::accept(listener.fd, nullptr, nullptr));
            ASSERT_GE(peer.fd, 0);
            ASSERT_TRUE(set_timeout(peer.fd));
            std::array<uint8_t, 2048> reply{};
            std::array<uint8_t, 8> list_request{};
            ASSERT_TRUE(receive_all(peer.fd, list_request));
            const core::result<usbip::op_common> request = usbip::decode_op_common(list_request);
            ASSERT_TRUE(request);
            ASSERT_EQ(request.value().code, usbip::k_op_req_devlist);
            const core::result<size_t> listed = server.handle_devlist(reply);
            ASSERT_TRUE(listed);
            ASSERT_TRUE(send_all(peer.fd, std::span<const uint8_t>{reply}.first(listed.value())));
            std::array<uint8_t, 40> import_request{};
            ASSERT_TRUE(receive_all(peer.fd, import_request));
            const core::result<size_t> imported = server.handle_import(import_request, reply);
            ASSERT_TRUE(imported);
            ASSERT_TRUE(send_all(peer.fd, std::span<const uint8_t>{reply}.first(imported.value())));
            std::array<uint8_t, 48> submit_request{};
            ASSERT_TRUE(receive_all(peer.fd, submit_request));
            const core::result<usbip::submit_header> command =
                usbip::decode_submit_header(submit_request);
            ASSERT_TRUE(command);
            std::array<uint8_t, 64> payload{};
            const core::result<size_t> submitted =
                server.handle_cmd_submit(command.value(), payload, reply);
            ASSERT_TRUE(submitted);
            ASSERT_TRUE(
                send_all(peer.fd, std::span<const uint8_t>{reply}.first(submitted.value())));
            server.disconnect();
        });
    std::array<uint8_t, 8> list{};
    ASSERT_EQ(usbip::encode_op_req_devlist(list), core::error::ok);
    ASSERT_TRUE(send_all(client.fd, list));
    std::array<uint8_t, 324> list_reply{};
    ASSERT_TRUE(receive_all(client.fd, list_reply));
    const core::result<usbip::op_common> listed = usbip::decode_op_common(list_reply);
    ASSERT_TRUE(listed);
    EXPECT_EQ(listed.value().code, usbip::k_op_rep_devlist);
    EXPECT_EQ(listed.value().status, 0);
    std::array<uint8_t, 40> import{};
    ASSERT_EQ(usbip::encode_op_req_import(import, exported.device.busid), core::error::ok);
    ASSERT_TRUE(send_all(client.fd, import));
    std::array<uint8_t, 320> import_reply{};
    ASSERT_TRUE(receive_all(client.fd, import_reply));
    const core::result<usbip::op_common> imported = usbip::decode_op_common(import_reply);
    ASSERT_TRUE(imported);
    EXPECT_EQ(imported.value().code, usbip::k_op_rep_import);
    EXPECT_EQ(imported.value().status, 0);
    usbip::submit_header command;
    command.basic.command = usbip::k_cmd_submit;
    command.basic.seqnum = 42;
    command.basic.direction = 1;
    command.transfer_buffer_length = 18;
    ASSERT_EQ(usb::encode_setup({0x80, 6, 0x0100, 0, 18}, command.setup), core::error::ok);
    std::array<uint8_t, 48> wire{};
    ASSERT_EQ(usbip::encode_submit_header(wire, command), core::error::ok);
    ASSERT_TRUE(send_all(client.fd, wire));
    ASSERT_TRUE(receive_all(client.fd, wire));
    const core::result<usbip::submit_header> result = usbip::decode_submit_header(wire);
    ASSERT_TRUE(result);
    EXPECT_EQ(result.value().basic.command, usbip::k_ret_submit);
    EXPECT_EQ(result.value().basic.seqnum, 42);
    EXPECT_EQ(result.value().transfer_flags, 0);
    ASSERT_EQ(result.value().transfer_buffer_length, 18);
    std::array<uint8_t, 18> payload{};
    ASSERT_TRUE(receive_all(client.fd, payload));
    std::array<uint8_t, 18> expected{};
    ASSERT_EQ(descriptor.encode(expected), core::error::ok);
    EXPECT_EQ(payload, expected);
    worker.join();
    EXPECT_FALSE(server.is_imported());
    ASSERT_EQ(executor.stack.stop(), core::error::ok);
}

// ── executor integration without transport ────────────────────
TEST(UsbLabExecutor, RealDeviceStackDescriptor)
{
    using namespace iris;
    usb::composite::configuration_builder builder;
    const std::array<uint8_t, 9> interface{9, 4, 0, 0, 0, 0xFF, 0, 0, 0};
    ASSERT_EQ(builder.add_interface_group(interface, 1), core::error::ok);
    ASSERT_TRUE(builder.finish(1, 0, 0x80, 50));
    usb::composite::composite_provider provider;
    usb::device_descriptor descriptor;
    descriptor.bcd_usb = 0x0200;
    descriptor.b_max_packet_size0 = 64;
    descriptor.b_num_configurations = 1;
    descriptor.id_vendor = 0x1209;
    descriptor.id_product = 0x4567;
    ASSERT_EQ(provider.load(descriptor, builder), core::error::ok);
    stack_executor executor(provider);
    ASSERT_EQ(executor.stack.start(), core::error::ok);
    ASSERT_EQ(executor.controller.inject_bus_reset(usb::speed::full), core::error::ok);
    ASSERT_EQ(executor.stack.poll(), core::error::ok);
    usbip::server server;
    usbip::exported_device exported;
    exported.device.busid = {'1', '-', '1', 0};
    ASSERT_EQ(server.export_device(exported), core::error::ok);
    server.set_executor(executor);
    std::array<uint8_t, 40> import{};
    std::array<uint8_t, 400> reply{};
    ASSERT_EQ(usbip::encode_op_req_import(import, exported.device.busid), core::error::ok);
    ASSERT_TRUE(server.handle_import(import, reply));
    usbip::submit_header command;
    command.basic.command = usbip::k_cmd_submit;
    command.basic.seqnum = 42;
    command.basic.direction = 1;
    command.transfer_buffer_length = 18;
    ASSERT_EQ(usb::encode_setup({0x80, 6, 0x0100, 0, 18}, command.setup), core::error::ok);
    std::array<uint8_t, 64> data{};
    const core::result<size_t> size = server.handle_cmd_submit(command, data, reply);
    ASSERT_TRUE(size);
    EXPECT_EQ(size.value(), 66);
    const core::result<usbip::submit_header> returned = usbip::decode_submit_header(reply);
    ASSERT_TRUE(returned);
    EXPECT_EQ(returned.value().transfer_flags, 0);
    EXPECT_EQ(returned.value().transfer_buffer_length, 18);
    std::array<uint8_t, 18> expected{};
    ASSERT_EQ(descriptor.encode(expected), core::error::ok);
    EXPECT_TRUE(std::equal(expected.begin(), expected.end(), reply.begin() + 48));
    ASSERT_EQ(executor.stack.stop(), core::error::ok);
}
