// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file usblab_server.cpp
/// @brief Standalone TCP USB/IP server exposing real Iris USB device profiles (MSC BOT flash
///        drive, CDC ACM serial loopback, CDC ECM / NCM / RNDIS Ethernet, HID Boot Keyboard,
///        DFU 1.1, and Composite IAD) to Linux vhci-hcd over port 3240.

#include "iris/bridge/network_interface.hpp"
#include "iris/class/cdc/acm.hpp"
#include "iris/class/cdc/descriptors.hpp"
#include "iris/class/cdc/ecm.hpp"
#include "iris/class/cdc/ncm.hpp"
#include "iris/class/dfu/dfu.hpp"
#include "iris/class/hid/boot_protocol.hpp"
#include "iris/class/hid/hid.hpp"
#include "iris/class/msc/bot.hpp"
#include "iris/class/msc/scsi_block.hpp"
#include "iris/class/rndis/rndis.hpp"
#include "iris/core/ring_buffer.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/descriptors.hpp"
#include "iris/usb/setup_packet.hpp"
#include "iris/usbip/usbip_codec.hpp"
#include "iris/usbip/usbip_server.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace
{

volatile std::sig_atomic_t g_stop = 0;

void handle_signal(int) noexcept
{
    g_stop = 1;
}

[[nodiscard]] bool send_all(int fd, std::span<const uint8_t> bytes) noexcept
{
    while (!bytes.empty())
    {
        const ssize_t n = ::send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL);
        if (n <= 0)
        {
            return false;
        }
        bytes = bytes.subspan(static_cast<size_t>(n));
    }
    return true;
}

[[nodiscard]] bool recv_all(int fd, std::span<uint8_t> bytes) noexcept
{
    while (!bytes.empty())
    {
        const ssize_t n = ::recv(fd, bytes.data(), bytes.size(), 0);
        if (n <= 0)
        {
            return false;
        }
        bytes = bytes.subspan(static_cast<size_t>(n));
    }
    return true;
}

[[nodiscard]] std::vector<uint8_t> make_utf16le_string_descriptor(std::string_view ascii)
{
    std::vector<uint8_t> out(2U + ascii.size() * 2U, 0U);
    out[0] = static_cast<uint8_t>(out.size());
    out[1] = iris::usb::ch9::k_descriptor_string;
    for (size_t i = 0U; i < ascii.size(); ++i)
    {
        out[2U + i * 2U] = static_cast<uint8_t>(ascii[i]);
    }
    return out;
}

// ── USB/IP Virtual Device Controller (PAL DCD) ───────────────

class usbip_dcd final : public iris::pal::device_controller
{
public:
    struct ep_state
    {
        iris::pal::dcd_endpoint_config config{};
        bool open{false};
        bool halted{false};
        bool pending{false};
        std::span<uint8_t> buffer{};
    };

    [[nodiscard]] iris::core::error init() noexcept override
    {
        m_events.clear();
        for (ep_state& ep : m_endpoints)
        {
            ep = {};
        }
        m_endpoints[ep_idx(iris::usb::endpoint_address{0x00U})].open = true;
        m_endpoints[ep_idx(iris::usb::endpoint_address{0x00U})].config = {
            iris::usb::endpoint_address{0x00U}, iris::usb::transfer_type::control, 64U};
        m_endpoints[ep_idx(iris::usb::endpoint_address{0x80U})].open = true;
        m_endpoints[ep_idx(iris::usb::endpoint_address{0x80U})].config = {
            iris::usb::endpoint_address{0x80U}, iris::usb::transfer_type::control, 64U};
        m_address = 0U;
        m_initialized = true;
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error connect() noexcept override
    {
        return m_initialized ? iris::core::error::ok : iris::core::error::invalid_state;
    }

    [[nodiscard]] iris::core::error disconnect() noexcept override
    {
        return m_initialized ? iris::core::error::ok : iris::core::error::invalid_state;
    }

    [[nodiscard]] iris::pal::dcd_capabilities capabilities() const noexcept override
    {
        return {iris::usb::speed::high, 16U, false, false};
    }

    [[nodiscard]] iris::core::error set_address(uint8_t address) noexcept override
    {
        m_address = address;
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error
    open_endpoint(const iris::pal::dcd_endpoint_config& config) noexcept override
    {
        if (!config.address.is_valid())
        {
            return iris::core::error::invalid_argument;
        }
        ep_state& ep = m_endpoints[ep_idx(config.address)];
        ep.config = config;
        ep.open = true;
        ep.halted = false;
        ep.pending = false;
        ep.buffer = {};
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error
    close_endpoint(iris::usb::endpoint_address address) noexcept override
    {
        ep_state& ep = m_endpoints[ep_idx(address)];
        if (ep.pending)
        {
            ep.pending = false;
            push_transfer_complete(address, iris::pal::transfer_status::cancelled, 0U);
        }
        ep.open = false;
        ep.halted = false;
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error submit_transfer(iris::usb::endpoint_address address,
                                                    std::span<uint8_t> buffer) noexcept override
    {
        ep_state& ep = m_endpoints[ep_idx(address)];
        if (!ep.open)
        {
            return iris::core::error::not_found;
        }
        if (ep.pending)
        {
            return iris::core::error::busy;
        }
        ep.pending = true;
        ep.buffer = buffer;
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error
    stall_endpoint(iris::usb::endpoint_address address) noexcept override
    {
        ep_state& ep = m_endpoints[ep_idx(address)];
        ep.halted = true;
        if (ep.pending)
        {
            ep.pending = false;
            push_transfer_complete(address, iris::pal::transfer_status::stalled, 0U);
        }
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error
    clear_stall(iris::usb::endpoint_address address) noexcept override
    {
        m_endpoints[ep_idx(address)].halted = false;
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error remote_wakeup() noexcept override
    {
        return iris::core::error::unsupported;
    }

    [[nodiscard]] iris::core::error enter_test_mode(uint8_t) noexcept override
    {
        return iris::core::error::unsupported;
    }

    [[nodiscard]] bool poll_event(iris::pal::dcd_event& event) noexcept override
    {
        return m_events.pop(event);
    }

    // ── Bridge helpers ───────────────────────────────────────

    void inject_bus_reset(iris::usb::speed bus_speed) noexcept
    {
        for (size_t i = 0U; i < m_endpoints.size(); ++i)
        {
            if (m_endpoints[i].pending)
            {
                m_endpoints[i].pending = false;
                push_transfer_complete(idx_ep(i), iris::pal::transfer_status::cancelled, 0U);
            }
            m_endpoints[i].halted = false;
        }
        m_address = 0U;
        iris::pal::dcd_event ev{};
        ev.type = iris::pal::dcd_event_type::bus_reset;
        ev.bus_speed = bus_speed;
        const iris::core::error pushed = m_events.push(ev);
        if (pushed != iris::core::error::ok)
        {
            std::fprintf(stderr, "[usblab] event queue overflow on bus_reset\n");
        }
    }

    void inject_setup(const iris::usb::setup_packet& setup) noexcept
    {
        m_endpoints[ep_idx(iris::usb::endpoint_address{0x00U})].halted = false;
        m_endpoints[ep_idx(iris::usb::endpoint_address{0x80U})].halted = false;
        m_endpoints[ep_idx(iris::usb::endpoint_address{0x00U})].pending = false;
        m_endpoints[ep_idx(iris::usb::endpoint_address{0x80U})].pending = false;
        iris::pal::dcd_event ev{};
        ev.type = iris::pal::dcd_event_type::setup_received;
        ev.setup = setup;
        const iris::core::error pushed = m_events.push(ev);
        if (pushed != iris::core::error::ok)
        {
            std::fprintf(stderr, "[usblab] event queue overflow on setup\n");
        }
    }

    void complete_ep(iris::usb::endpoint_address address, uint32_t actual) noexcept
    {
        m_endpoints[ep_idx(address)].pending = false;
        push_transfer_complete(address, iris::pal::transfer_status::completed, actual);
    }

    [[nodiscard]] const ep_state& state(iris::usb::endpoint_address address) const noexcept
    {
        return m_endpoints[ep_idx(address)];
    }

    [[nodiscard]] ep_state& state(iris::usb::endpoint_address address) noexcept
    {
        return m_endpoints[ep_idx(address)];
    }

private:
    static constexpr size_t ep_idx(iris::usb::endpoint_address addr) noexcept
    {
        return static_cast<size_t>(addr.number()) +
               (addr.dir() == iris::usb::direction::in ? 16U : 0U);
    }

    static constexpr iris::usb::endpoint_address idx_ep(size_t idx) noexcept
    {
        return iris::usb::endpoint_address{static_cast<uint8_t>(idx & 15U),
                                           idx >= 16U ? iris::usb::direction::in
                                                      : iris::usb::direction::out};
    }

    void push_transfer_complete(iris::usb::endpoint_address addr, iris::pal::transfer_status status,
                                uint32_t actual) noexcept
    {
        iris::pal::dcd_event ev{};
        ev.type = iris::pal::dcd_event_type::transfer_complete;
        ev.endpoint = addr;
        ev.status = status;
        ev.actual_length = actual;
        const iris::core::error pushed = m_events.push(ev);
        if (pushed != iris::core::error::ok)
        {
            std::fprintf(stderr, "[usblab] event queue overflow on transfer_complete\n");
        }
    }

    std::array<ep_state, 32U> m_endpoints{};
    iris::core::ring_buffer<iris::pal::dcd_event, 128U> m_events{};
    uint8_t m_address{0U};
    bool m_initialized{false};
};

// ── Profile Base ─────────────────────────────────────────────

class device_profile
{
public:
    virtual ~device_profile() = default;
    [[nodiscard]] virtual iris::usbip::exported_device export_info() const noexcept = 0;
    virtual void attach(usbip_dcd& dcd, iris::device::device_stack_core& stack) noexcept = 0;
    virtual void pump(usbip_dcd& dcd, iris::device::device_stack_core& stack) noexcept = 0;
    [[nodiscard]] virtual const iris::device::descriptor_provider& descriptors() const noexcept = 0;
};

// ── Profile 1: MSC BOT Flash Drive (2 MiB RAM Disk) ──────────

class ram_block_store final : public iris::msc::block_store
{
public:
    static constexpr uint32_t k_block_size = 512U;
    static constexpr uint32_t k_block_count = 4096U; // 2 MiB FAT-friendly RAM disk

    ram_block_store()
        : m_storage(static_cast<size_t>(k_block_size) * k_block_count, 0U)
    {
    }

    [[nodiscard]] uint32_t block_count() const noexcept override
    {
        return k_block_count;
    }

    [[nodiscard]] uint32_t block_size() const noexcept override
    {
        return k_block_size;
    }

    [[nodiscard]] iris::core::error read_blocks(uint32_t lba, uint32_t count,
                                                std::span<uint8_t> out) noexcept override
    {
        if (lba > k_block_count || count > k_block_count - lba ||
            out.size() != static_cast<size_t>(count) * k_block_size)
        {
            return iris::core::error::invalid_argument;
        }
        const size_t offset = static_cast<size_t>(lba) * k_block_size;
        std::copy_n(m_storage.begin() + static_cast<std::ptrdiff_t>(offset), out.size(),
                    out.begin());
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error write_blocks(uint32_t lba, uint32_t count,
                                                 std::span<const uint8_t> in) noexcept override
    {
        if (lba > k_block_count || count > k_block_count - lba ||
            in.size() != static_cast<size_t>(count) * k_block_size)
        {
            return iris::core::error::invalid_argument;
        }
        const size_t offset = static_cast<size_t>(lba) * k_block_size;
        std::copy(in.begin(), in.end(), m_storage.begin() + static_cast<std::ptrdiff_t>(offset));
        return iris::core::error::ok;
    }

private:
    std::vector<uint8_t> m_storage;
};

class msc_profile final : public device_profile,
                          public iris::device::descriptor_provider,
                          public iris::device::control_handler,
                          public iris::msc::bot_endpoint_control
{
public:
    static constexpr iris::usb::endpoint_address k_bulk_out{0x01U};
    static constexpr iris::usb::endpoint_address k_bulk_in{0x82U};

    msc_profile()
        : m_scsi(m_store)
        , m_bot(m_scsi, *this)
        , m_str_lang({4U, 3U, 0x09U, 0x04U})
        , m_str_mfr(make_utf16le_string_descriptor("Iris"))
        , m_str_prod(make_utf16le_string_descriptor("Iris USB Flash Drive"))
        , m_str_serial(make_utf16le_string_descriptor("000000000001"))
    {
    }

    [[nodiscard]] iris::usbip::exported_device export_info() const noexcept override
    {
        iris::usbip::exported_device ex{};
        std::strncpy(ex.device.path.data(), "/sys/devices/iris/1-1", ex.device.path.size() - 1U);
        std::strncpy(ex.device.busid.data(), "1-1", ex.device.busid.size() - 1U);
        ex.device.busnum = 1U;
        ex.device.devnum = 2U;
        ex.device.speed = 3U; // USB_SPEED_HIGH
        ex.device.id_vendor = 0x1209U;
        ex.device.id_product = 0x4901U;
        ex.device.bcd_device = 0x0100U;
        ex.device.b_configuration_value = 1U;
        ex.device.b_num_configurations = 1U;
        ex.device.b_num_interfaces = 1U;
        ex.interfaces[0] = {0x08U, 0x06U, 0x50U, 0U};
        return ex;
    }

    void attach(usbip_dcd& dcd, iris::device::device_stack_core& stack) noexcept override
    {
        m_dcd = &dcd;
        m_stack = &stack;
        const iris::core::error reg = stack.register_interface_handler(0U, *this);
        if (reg != iris::core::error::ok)
        {
            std::fprintf(stderr, "[msc] register_interface_handler failed\n");
        }
    }

    void pump(usbip_dcd& dcd, iris::device::device_stack_core&) noexcept override
    {
        if (!m_configured)
        {
            return;
        }
        // Prime Bulk-OUT whenever BOT expects a CBW or Data-Out stage.
        if (!dcd.state(k_bulk_out).pending && !dcd.state(k_bulk_out).halted &&
            (m_bot.state() == iris::msc::bot_device::bot_state::idle ||
             m_bot.state() == iris::msc::bot_device::bot_state::data_out))
        {
            const iris::core::error sub = dcd.submit_transfer(k_bulk_out, m_out_buf);
            if (sub != iris::core::error::ok && sub != iris::core::error::busy)
            {
                std::fprintf(stderr, "[msc] prime OUT failed\n");
            }
        }
        // Prime Bulk-IN whenever BOT has Data-In or CSW ready.
        if (!dcd.state(k_bulk_in).pending && !dcd.state(k_bulk_in).halted)
        {
            const iris::core::result<size_t> n = m_bot.pull_bulk_in(m_in_buf);
            if (n.has_value() && n.value() > 0U)
            {
                const iris::core::error sub =
                    dcd.submit_transfer(k_bulk_in, std::span<uint8_t>{m_in_buf}.first(n.value()));
                if (sub != iris::core::error::ok)
                {
                    std::fprintf(stderr, "[msc] prime IN failed\n");
                }
            }
        }
    }

    [[nodiscard]] const iris::device::descriptor_provider& descriptors() const noexcept override
    {
        return *this;
    }

    // descriptor_provider
    [[nodiscard]] iris::core::result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (type == iris::usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_string)
        {
            if (index == 0U)
            {
                return std::span<const uint8_t>{m_str_lang};
            }
            if (index == 1U)
            {
                return std::span<const uint8_t>{m_str_mfr};
            }
            if (index == 2U)
            {
                return std::span<const uint8_t>{m_str_prod};
            }
            if (index == 3U)
            {
                return std::span<const uint8_t>{m_str_serial};
            }
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] iris::core::result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? iris::core::result<uint8_t>{uint8_t{1U}}
                         : iris::core::result<uint8_t>{iris::core::error::not_found};
    }

    [[nodiscard]] iris::core::result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_eps};
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }

    // control_handler
    [[nodiscard]] iris::core::result<size_t>
    handle_request(const iris::usb::setup_packet& setup, std::span<uint8_t> data) noexcept override
    {
        return m_bot.handle_request(setup, data);
    }

    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_bot.on_configuration_changed(cfg);
        m_configured = cfg != 0U;
    }

    void on_transfer_complete(const iris::pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_bulk_out && ev.status == iris::pal::transfer_status::completed)
        {
            const iris::core::error err =
                m_bot.feed_bulk_out(std::span<const uint8_t>{m_out_buf}.first(ev.actual_length));
            if (err != iris::core::error::ok)
            {
                std::fprintf(stderr, "[msc] feed_bulk_out err=%u\n", static_cast<unsigned>(err));
            }
        }
        if (ev.endpoint == k_bulk_in && ev.status == iris::pal::transfer_status::completed)
        {
            m_bot.on_transfer_complete(ev);
        }
    }

    void on_endpoint_halt_cleared(iris::usb::endpoint_address ep) noexcept override
    {
        m_bot.on_endpoint_halt_cleared(ep);
    }

    // bot_endpoint_control
    [[nodiscard]] iris::core::error halt_bulk_in() noexcept override
    {
        return m_stack->halt_endpoint(k_bulk_in);
    }
    [[nodiscard]] iris::core::error halt_bulk_out() noexcept override
    {
        return m_stack->halt_endpoint(k_bulk_out);
    }
    [[nodiscard]] iris::core::error clear_bulk_in() noexcept override
    {
        return m_stack->clear_endpoint_halt(k_bulk_in);
    }
    [[nodiscard]] iris::core::error clear_bulk_out() noexcept override
    {
        return m_stack->clear_endpoint_halt(k_bulk_out);
    }

private:
    ram_block_store m_store;
    iris::msc::scsi_block_device m_scsi;
    iris::msc::bot_device m_bot;
    usbip_dcd* m_dcd{nullptr};
    iris::device::device_stack_core* m_stack{nullptr};
    bool m_configured{false};
    std::array<uint8_t, 512U> m_out_buf{};
    std::array<uint8_t, 512U> m_in_buf{};

    std::array<uint8_t, 18U> m_dev_desc{18U,   0x01U, 0x00U, 0x02U, 0x00U, 0x00U, 0x00U, 64U, 0x09U,
                                        0x12U, 0x01U, 0x49U, 0x00U, 0x01U, 1U,    2U,    3U,  1U};
    std::array<uint8_t, 32U> m_cfg_desc{9U,    0x02U, 32U,   0U,    1U,    1U,    0U,    0x80U,
                                        50U,   9U,    0x04U, 0U,    0U,    2U,    0x08U, 0x06U,
                                        0x50U, 0U,    7U,    0x05U, 0x01U, 0x02U, 0x00U, 0x02U,
                                        0U,    7U,    0x05U, 0x82U, 0x02U, 0x00U, 0x02U, 0U};
    std::array<iris::pal::dcd_endpoint_config, 2U> m_eps{
        iris::pal::dcd_endpoint_config{k_bulk_out, iris::usb::transfer_type::bulk, 512U, 1U, 0U},
        iris::pal::dcd_endpoint_config{k_bulk_in, iris::usb::transfer_type::bulk, 512U, 1U, 0U}};
    std::vector<uint8_t> m_str_lang;
    std::vector<uint8_t> m_str_mfr;
    std::vector<uint8_t> m_str_prod;
    std::vector<uint8_t> m_str_serial;
};

// ── Profile 2: CDC ACM Virtual Serial Loopback ───────────────

class acm_profile final : public device_profile,
                          public iris::device::descriptor_provider,
                          public iris::device::control_handler
{
public:
    static constexpr iris::usb::endpoint_address k_int_in{0x82U};
    static constexpr iris::usb::endpoint_address k_bulk_out{0x01U};
    static constexpr iris::usb::endpoint_address k_bulk_in{0x81U};

    acm_profile()
        : m_str_lang({4U, 3U, 0x09U, 0x04U})
        , m_str_mfr(make_utf16le_string_descriptor("Iris"))
        , m_str_prod(make_utf16le_string_descriptor("Iris CDC ACM Serial"))
    {
    }

    [[nodiscard]] iris::usbip::exported_device export_info() const noexcept override
    {
        iris::usbip::exported_device ex{};
        std::strncpy(ex.device.path.data(), "/sys/devices/iris/1-1", ex.device.path.size() - 1U);
        std::strncpy(ex.device.busid.data(), "1-1", ex.device.busid.size() - 1U);
        ex.device.busnum = 1U;
        ex.device.devnum = 2U;
        ex.device.speed = 3U;
        ex.device.id_vendor = 0x1209U;
        ex.device.id_product = 0x4902U;
        ex.device.bcd_device = 0x0100U;
        ex.device.b_device_class = 0x02U;
        ex.device.b_configuration_value = 1U;
        ex.device.b_num_configurations = 1U;
        ex.device.b_num_interfaces = 2U;
        ex.interfaces[0] = {0x02U, 0x02U, 0x01U, 0U};
        ex.interfaces[1] = {0x0AU, 0x00U, 0x00U, 0U};
        return ex;
    }

    void attach(usbip_dcd&, iris::device::device_stack_core& stack) noexcept override
    {
        const iris::core::error r0 = stack.register_interface_handler(0U, *this);
        const iris::core::error r1 = stack.register_interface_handler(1U, *this);
        if (r0 != iris::core::error::ok || r1 != iris::core::error::ok)
        {
            std::fprintf(stderr, "[acm] register_interface_handler failed\n");
        }
    }

    void pump(usbip_dcd& dcd, iris::device::device_stack_core&) noexcept override
    {
        if (!m_configured)
        {
            return;
        }
        if (!dcd.state(k_bulk_out).pending && !dcd.state(k_bulk_out).halted)
        {
            const iris::core::error sub = dcd.submit_transfer(k_bulk_out, m_rx_buf);
            if (sub != iris::core::error::ok && sub != iris::core::error::busy)
            {
                std::fprintf(stderr, "[acm] prime OUT failed\n");
            }
        }
        if (!dcd.state(k_bulk_in).pending && !dcd.state(k_bulk_in).halted && !m_echo_queue.empty())
        {
            m_tx_active = std::move(m_echo_queue.front());
            m_echo_queue.pop_front();
            const iris::core::error sub = dcd.submit_transfer(k_bulk_in, m_tx_active);
            if (sub != iris::core::error::ok)
            {
                std::fprintf(stderr, "[acm] prime IN failed\n");
            }
        }
    }

    [[nodiscard]] const iris::device::descriptor_provider& descriptors() const noexcept override
    {
        return *this;
    }

    [[nodiscard]] iris::core::result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (type == iris::usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_string)
        {
            if (index == 0U)
            {
                return std::span<const uint8_t>{m_str_lang};
            }
            if (index == 1U)
            {
                return std::span<const uint8_t>{m_str_mfr};
            }
            if (index == 2U)
            {
                return std::span<const uint8_t>{m_str_prod};
            }
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] iris::core::result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? iris::core::result<uint8_t>{uint8_t{2U}}
                         : iris::core::result<uint8_t>{iris::core::error::not_found};
    }

    [[nodiscard]] iris::core::result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_comm_eps};
        }
        if (cfg == 1U && iface == 1U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_data_eps};
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] iris::core::result<size_t>
    handle_request(const iris::usb::setup_packet& setup, std::span<uint8_t> data) noexcept override
    {
        return m_acm.handle_request(setup, data);
    }

    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_acm.on_configuration_changed(cfg);
        m_configured = cfg != 0U;
    }

    void on_transfer_complete(const iris::pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_bulk_out && ev.status == iris::pal::transfer_status::completed &&
            ev.actual_length > 0U)
        {
            // Loop received serial data right back on Bulk IN.
            m_echo_queue.emplace_back(
                m_rx_buf.begin(), m_rx_buf.begin() + static_cast<std::ptrdiff_t>(ev.actual_length));
        }
    }

private:
    iris::cdc::acm_device m_acm{};
    bool m_configured{false};
    std::array<uint8_t, 512U> m_rx_buf{};
    std::deque<std::vector<uint8_t>> m_echo_queue;
    std::vector<uint8_t> m_tx_active;

    std::array<uint8_t, 18U> m_dev_desc{18U,   0x01U, 0x00U, 0x02U, 0x02U, 0x00U, 0x00U, 64U, 0x09U,
                                        0x12U, 0x02U, 0x49U, 0x00U, 0x01U, 1U,    2U,    0U,  1U};
    // Config(9) + IF0 Comm(9) + Header(5) + CallMgmt(5) + ACM(4) + Union(5) + EP0x82(7)
    //           + IF1 Data(9) + EP0x01(7) + EP0x81(7) = 67 bytes
    std::array<uint8_t, 67U> m_cfg_desc{
        9U, 0x02U, 67U, 0U, 2U, 1U, 0U, 0x80U, 50U, 9U, 0x04U, 0U, 0U, 1U, 0x02U, 0x02U, 0x01U, 0U,
        5U, 0x24U, 0x00U, 0x20U, 0x01U, // CDC
                                        // Header 1.20
        5U, 0x24U, 0x01U, 0x00U, 0x01U, // Call Management
        4U, 0x24U, 0x02U, 0x02U,        // ACM capabilities: Line Coding + Control Line State
        5U, 0x24U, 0x06U, 0x00U, 0x01U, // Union (master 0, slave 1)
        7U, 0x05U, 0x82U, 0x03U, 16U, 0U, 8U, 9U, 0x04U, 1U, 0U, 2U, 0x0AU, 0x00U, 0x00U, 0U, 7U,
        0x05U, 0x01U, 0x02U, 0x00U, 0x02U, 0U, 7U, 0x05U, 0x81U, 0x02U, 0x00U, 0x02U, 0U};
    std::array<iris::pal::dcd_endpoint_config, 1U> m_comm_eps{
        iris::pal::dcd_endpoint_config{k_int_in, iris::usb::transfer_type::interrupt, 16U, 1U, 8U}};
    std::array<iris::pal::dcd_endpoint_config, 2U> m_data_eps{
        iris::pal::dcd_endpoint_config{k_bulk_out, iris::usb::transfer_type::bulk, 512U, 1U, 0U},
        iris::pal::dcd_endpoint_config{k_bulk_in, iris::usb::transfer_type::bulk, 512U, 1U, 0U}};
    std::vector<uint8_t> m_str_lang;
    std::vector<uint8_t> m_str_mfr;
    std::vector<uint8_t> m_str_prod;
};

// ── Echo Network Interface for ECM / NCM / RNDIS ─────────────

class echo_net final : public iris::bridge::network_interface
{
public:
    [[nodiscard]] iris::core::error link_up() noexcept override
    {
        m_up = true;
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error link_down() noexcept override
    {
        m_up = false;
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::error send_frame(std::span<const uint8_t> frame) noexcept override
    {
        ++m_rx_count;
        // Echo non-empty Ethernet frames with swapped dst/src MAC for real link verification.
        if (frame.size() >= 14U && m_tx_queue.size() < 8U)
        {
            std::vector<uint8_t> reply(frame.begin(), frame.end());
            for (size_t i = 0U; i < 6U; ++i)
            {
                std::swap(reply[i], reply[6U + i]);
            }
            m_tx_queue.push_back(std::move(reply));
        }
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::result<size_t> poll_rx(std::span<uint8_t> buffer) noexcept override
    {
        if (m_tx_queue.empty())
        {
            return iris::core::error::would_block;
        }
        const std::vector<uint8_t>& front = m_tx_queue.front();
        if (front.size() > buffer.size())
        {
            return iris::core::error::invalid_length;
        }
        std::copy(front.begin(), front.end(), buffer.begin());
        const size_t n = front.size();
        m_tx_queue.pop_front();
        return n;
    }

    [[nodiscard]] const std::array<uint8_t, 6U>& mac_address() const noexcept override
    {
        return m_mac;
    }

    [[nodiscard]] bool is_up() const noexcept
    {
        return m_up;
    }

    [[nodiscard]] uint32_t rx_count() const noexcept
    {
        return m_rx_count;
    }

private:
    std::array<uint8_t, 6U> m_mac{0x02U, 0x12U, 0x34U, 0x56U, 0x78U, 0x9AU};
    bool m_up{false};
    uint32_t m_rx_count{0U};
    std::deque<std::vector<uint8_t>> m_tx_queue;
};

// ── Profile 3: CDC ECM USB Ethernet ──────────────────────────

class ecm_profile final : public device_profile,
                          public iris::device::descriptor_provider,
                          public iris::device::control_handler
{
public:
    static constexpr iris::usb::endpoint_address k_int_in{0x82U};
    static constexpr iris::usb::endpoint_address k_bulk_out{0x01U};
    static constexpr iris::usb::endpoint_address k_bulk_in{0x81U};

    ecm_profile()
        : m_ecm(m_net)
        , m_str_lang({4U, 3U, 0x09U, 0x04U})
        , m_str_mfr(make_utf16le_string_descriptor("Iris"))
        , m_str_prod(make_utf16le_string_descriptor("Iris CDC ECM Ethernet"))
        , m_str_mac(make_utf16le_string_descriptor("02123456789A"))
    {
    }

    [[nodiscard]] iris::usbip::exported_device export_info() const noexcept override
    {
        iris::usbip::exported_device ex{};
        std::strncpy(ex.device.path.data(), "/sys/devices/iris/1-1", ex.device.path.size() - 1U);
        std::strncpy(ex.device.busid.data(), "1-1", ex.device.busid.size() - 1U);
        ex.device.busnum = 1U;
        ex.device.devnum = 2U;
        ex.device.speed = 3U;
        ex.device.id_vendor = 0x1209U;
        ex.device.id_product = 0x4903U;
        ex.device.bcd_device = 0x0100U;
        ex.device.b_device_class = 0x02U;
        ex.device.b_configuration_value = 1U;
        ex.device.b_num_configurations = 1U;
        ex.device.b_num_interfaces = 2U;
        ex.interfaces[0] = {0x02U, 0x06U, 0x00U, 0U};
        ex.interfaces[1] = {0x0AU, 0x00U, 0x00U, 0U};
        return ex;
    }

    void attach(usbip_dcd&, iris::device::device_stack_core& stack) noexcept override
    {
        const iris::core::error r0 = stack.register_interface_handler(0U, *this);
        const iris::core::error r1 = stack.register_interface_handler(1U, *this);
        if (r0 != iris::core::error::ok || r1 != iris::core::error::ok)
        {
            std::fprintf(stderr, "[ecm] register_interface_handler failed\n");
        }
    }

    void pump(usbip_dcd& dcd, iris::device::device_stack_core&) noexcept override
    {
        if (!m_configured)
        {
            return;
        }
        if (!dcd.state(k_int_in).pending && !dcd.state(k_int_in).halted)
        {
            const iris::core::result<size_t> n = m_ecm.pop_notification(m_notif_buf);
            if (n.has_value() && n.value() > 0U)
            {
                const iris::core::error sub =
                    dcd.submit_transfer(k_int_in, std::span<uint8_t>{m_notif_buf}.first(n.value()));
                if (sub != iris::core::error::ok)
                {
                    std::fprintf(stderr, "[ecm] prime INT failed\n");
                }
            }
        }
        if (m_alt == 1U)
        {
            if (!dcd.state(k_bulk_out).pending && !dcd.state(k_bulk_out).halted)
            {
                const iris::core::error sub = dcd.submit_transfer(k_bulk_out, m_out_buf);
                if (sub != iris::core::error::ok && sub != iris::core::error::busy)
                {
                    std::fprintf(stderr, "[ecm] prime OUT failed\n");
                }
            }
            if (!dcd.state(k_bulk_in).pending && !dcd.state(k_bulk_in).halted)
            {
                const iris::core::result<size_t> n = m_ecm.pull_bulk_in(m_in_buf);
                if (n.has_value() && n.value() > 0U)
                {
                    const iris::core::error sub = dcd.submit_transfer(
                        k_bulk_in, std::span<uint8_t>{m_in_buf}.first(n.value()));
                    if (sub != iris::core::error::ok)
                    {
                        std::fprintf(stderr, "[ecm] prime IN failed\n");
                    }
                }
            }
        }
    }

    [[nodiscard]] const iris::device::descriptor_provider& descriptors() const noexcept override
    {
        return *this;
    }

    [[nodiscard]] iris::core::result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (type == iris::usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_string)
        {
            if (index == 0U)
            {
                return std::span<const uint8_t>{m_str_lang};
            }
            if (index == 1U)
            {
                return std::span<const uint8_t>{m_str_mfr};
            }
            if (index == 2U)
            {
                return std::span<const uint8_t>{m_str_prod};
            }
            if (index == 3U)
            {
                return std::span<const uint8_t>{m_str_mac};
            }
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] iris::core::result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? iris::core::result<uint8_t>{uint8_t{2U}}
                         : iris::core::result<uint8_t>{iris::core::error::not_found};
    }

    [[nodiscard]] iris::core::result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_comm_eps};
        }
        if (cfg == 1U && iface == 1U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{};
        }
        if (cfg == 1U && iface == 1U && alt == 1U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_data_eps};
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] iris::core::result<size_t>
    handle_request(const iris::usb::setup_packet& setup, std::span<uint8_t> data) noexcept override
    {
        return m_ecm.handle_request(setup, data);
    }

    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_ecm.on_configuration_changed(cfg);
        m_configured = cfg != 0U;
        m_alt = 0U;
    }

    [[nodiscard]] iris::core::error on_interface_changed(uint8_t iface,
                                                         uint8_t alt) noexcept override
    {
        const iris::core::error err = m_ecm.on_interface_changed(iface, alt);
        if (err == iris::core::error::ok && iface == 1U)
        {
            m_alt = alt;
        }
        return err;
    }

    void on_transfer_complete(const iris::pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_bulk_out && ev.status == iris::pal::transfer_status::completed &&
            ev.actual_length > 0U)
        {
            const iris::core::error err =
                m_ecm.feed_bulk_out(std::span<const uint8_t>{m_out_buf}.first(ev.actual_length));
            if (err != iris::core::error::ok)
            {
                std::fprintf(stderr, "[ecm] feed_bulk_out err=%u\n", static_cast<unsigned>(err));
            }
        }
    }

private:
    echo_net m_net;
    iris::cdc::ecm_device m_ecm;
    bool m_configured{false};
    uint8_t m_alt{0U};
    std::array<uint8_t, 16U> m_notif_buf{};
    std::array<uint8_t, 1600U> m_out_buf{};
    std::array<uint8_t, 1600U> m_in_buf{};

    std::array<uint8_t, 18U> m_dev_desc{18U,   0x01U, 0x00U, 0x02U, 0x02U, 0x00U, 0x00U, 64U, 0x09U,
                                        0x12U, 0x03U, 0x49U, 0x00U, 0x01U, 1U,    2U,    0U,  1U};
    // Config(9) + IF0 Comm(9) + Header(5) + Union(5) + Ethernet(13) + EP0x82(7)
    //           + IF1 Alt0(9) + IF1 Alt1(9) + EP0x01(7) + EP0x81(7) = 80 bytes
    std::array<uint8_t, 80U> m_cfg_desc{
        9U,    0x02U, 80U,   0U,    2U,    1U, 0U,    0x80U, 50U,   9U,    0x04U, 0U,    0U,
        1U,    0x02U, 0x06U, 0x00U, 0U,    5U, 0x24U, 0x00U, 0x20U, 0x01U, 5U,    0x24U, 0x06U,
        0x00U, 0x01U, 13U,   0x24U, 0x0FU, 3U, 0U,    0U,    0U,    0U,    0xEAU, 0x05U, 0U,
        0U,    0U, // iMAC=3, 1514
        7U,    0x05U, 0x82U, 0x03U, 16U,   0U, 8U,    9U,    0x04U, 1U,    0U,    0U,    0x0AU,
        0x00U, 0x00U, 0U,    9U,    0x04U, 1U, 1U,    2U,    0x0AU, 0x00U, 0x00U, 0U,    7U,
        0x05U, 0x01U, 0x02U, 0x00U, 0x02U, 0U, 7U,    0x05U, 0x81U, 0x02U, 0x00U, 0x02U, 0U};
    std::array<iris::pal::dcd_endpoint_config, 1U> m_comm_eps{
        iris::pal::dcd_endpoint_config{k_int_in, iris::usb::transfer_type::interrupt, 16U, 1U, 8U}};
    std::array<iris::pal::dcd_endpoint_config, 2U> m_data_eps{
        iris::pal::dcd_endpoint_config{k_bulk_out, iris::usb::transfer_type::bulk, 512U, 1U, 0U},
        iris::pal::dcd_endpoint_config{k_bulk_in, iris::usb::transfer_type::bulk, 512U, 1U, 0U}};
    std::vector<uint8_t> m_str_lang;
    std::vector<uint8_t> m_str_mfr;
    std::vector<uint8_t> m_str_prod;
    std::vector<uint8_t> m_str_mac;
};

// ── Profile 4: HID Boot Keyboard ─────────────────────────────

class hid_profile final : public device_profile,
                          public iris::device::descriptor_provider,
                          public iris::device::control_handler
{
public:
    static constexpr iris::usb::endpoint_address k_int_in{0x81U};

    hid_profile()
        : m_hid(0U, true)
        , m_str_lang({4U, 3U, 0x09U, 0x04U})
        , m_str_mfr(make_utf16le_string_descriptor("Iris"))
        , m_str_prod(make_utf16le_string_descriptor("Iris Boot Keyboard"))
    {
        const iris::core::error err =
            m_hid.set_report_descriptor(iris::hid::boot_keyboard_report_descriptor());
        if (err != iris::core::error::ok)
        {
            std::fprintf(stderr, "[hid] set_report_descriptor failed\n");
        }
        const uint16_t rlen =
            static_cast<uint16_t>(iris::hid::boot_keyboard_report_descriptor().size());
        m_cfg_desc[25] = static_cast<uint8_t>(rlen & 0xFFU);
        m_cfg_desc[26] = static_cast<uint8_t>(rlen >> 8U);
    }

    [[nodiscard]] iris::usbip::exported_device export_info() const noexcept override
    {
        iris::usbip::exported_device ex{};
        std::strncpy(ex.device.path.data(), "/sys/devices/iris/1-1", ex.device.path.size() - 1U);
        std::strncpy(ex.device.busid.data(), "1-1", ex.device.busid.size() - 1U);
        ex.device.busnum = 1U;
        ex.device.devnum = 2U;
        ex.device.speed = 3U;
        ex.device.id_vendor = 0x1209U;
        ex.device.id_product = 0x4906U;
        ex.device.bcd_device = 0x0100U;
        ex.device.b_configuration_value = 1U;
        ex.device.b_num_configurations = 1U;
        ex.device.b_num_interfaces = 1U;
        ex.interfaces[0] = {0x03U, 0x01U, 0x01U, 0U};
        return ex;
    }

    void attach(usbip_dcd&, iris::device::device_stack_core& stack) noexcept override
    {
        const iris::core::error r = stack.register_interface_handler(0U, *this);
        if (r != iris::core::error::ok)
        {
            std::fprintf(stderr, "[hid] register_interface_handler failed\n");
        }
    }

    void pump(usbip_dcd& dcd, iris::device::device_stack_core&) noexcept override
    {
        if (!m_configured || m_reports_sent >= 2U || dcd.state(k_int_in).pending)
        {
            return;
        }
        // Emit one synthetic key-down ('a' = 0x04) then key-up report once Linux opens HID.
        m_report.fill(0U);
        if (m_reports_sent == 0U)
        {
            m_report[2] = 0x04U;
        }
        ++m_reports_sent;
        const iris::core::error sub = dcd.submit_transfer(k_int_in, m_report);
        if (sub != iris::core::error::ok)
        {
            std::fprintf(stderr, "[hid] prime INT IN failed\n");
        }
    }

    [[nodiscard]] const iris::device::descriptor_provider& descriptors() const noexcept override
    {
        return *this;
    }

    [[nodiscard]] iris::core::result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (type == iris::usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_string)
        {
            if (index == 0U)
            {
                return std::span<const uint8_t>{m_str_lang};
            }
            if (index == 1U)
            {
                return std::span<const uint8_t>{m_str_mfr};
            }
            if (index == 2U)
            {
                return std::span<const uint8_t>{m_str_prod};
            }
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] iris::core::result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? iris::core::result<uint8_t>{uint8_t{1U}}
                         : iris::core::result<uint8_t>{iris::core::error::not_found};
    }

    [[nodiscard]] iris::core::result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_eps};
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] iris::core::result<size_t>
    handle_request(const iris::usb::setup_packet& setup, std::span<uint8_t> data) noexcept override
    {
        return m_hid.handle_request(setup, data);
    }

    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_hid.on_configuration_changed(cfg);
        m_configured = cfg != 0U;
        m_reports_sent = 0U;
    }

private:
    iris::hid::hid_device m_hid;
    bool m_configured{false};
    uint32_t m_reports_sent{0U};
    std::array<uint8_t, 8U> m_report{};

    std::array<uint8_t, 18U> m_dev_desc{18U,   0x01U, 0x00U, 0x02U, 0x00U, 0x00U, 0x00U, 64U, 0x09U,
                                        0x12U, 0x06U, 0x49U, 0x00U, 0x01U, 1U,    2U,    0U,  1U};
    // Config(9) + IF0 HID(9) + HID Desc(9) + EP0x81(7) = 34 bytes
    std::array<uint8_t, 34U> m_cfg_desc{9U, 0x02U, 34U,   0U,    1U, 1U,    0U,    0x80U, 50U,
                                        9U, 0x04U, 0U,    0U,    1U, 0x03U, 0x01U, 0x01U, 0U,
                                        9U, 0x21U, 0x11U, 0x01U, 0U, 1U,    0x22U, 0U,    0U,
                                        7U, 0x05U, 0x81U, 0x03U, 8U, 0U,    8U};
    std::array<iris::pal::dcd_endpoint_config, 1U> m_eps{
        iris::pal::dcd_endpoint_config{k_int_in, iris::usb::transfer_type::interrupt, 8U, 1U, 8U}};
    std::vector<uint8_t> m_str_lang;
    std::vector<uint8_t> m_str_mfr;
    std::vector<uint8_t> m_str_prod;
};

// ── Profile 5: CDC NCM USB Ethernet ──────────────────────────

class ncm_profile final : public device_profile,
                          public iris::device::descriptor_provider,
                          public iris::device::control_handler
{
public:
    static constexpr iris::usb::endpoint_address k_int_in{0x82U};
    static constexpr iris::usb::endpoint_address k_bulk_out{0x01U};
    static constexpr iris::usb::endpoint_address k_bulk_in{0x81U};

    ncm_profile()
        : m_ncm(m_net)
        , m_str_lang({4U, 3U, 0x09U, 0x04U})
        , m_str_mfr(make_utf16le_string_descriptor("Iris"))
        , m_str_prod(make_utf16le_string_descriptor("Iris CDC NCM Ethernet"))
        , m_str_mac(make_utf16le_string_descriptor("02123456789B"))
    {
    }

    [[nodiscard]] iris::usbip::exported_device export_info() const noexcept override
    {
        iris::usbip::exported_device ex{};
        std::strncpy(ex.device.path.data(), "/sys/devices/iris/1-1", ex.device.path.size() - 1U);
        std::strncpy(ex.device.busid.data(), "1-1", ex.device.busid.size() - 1U);
        ex.device.busnum = 1U;
        ex.device.devnum = 2U;
        ex.device.speed = 3U;
        ex.device.id_vendor = 0x1209U;
        ex.device.id_product = 0x4904U;
        ex.device.bcd_device = 0x0100U;
        ex.device.b_device_class = 0x02U;
        ex.device.b_configuration_value = 1U;
        ex.device.b_num_configurations = 1U;
        ex.device.b_num_interfaces = 2U;
        ex.interfaces[0] = {0x02U, 0x0DU, 0x00U, 0U};
        ex.interfaces[1] = {0x0AU, 0x00U, 0x01U, 0U};
        return ex;
    }

    void attach(usbip_dcd&, iris::device::device_stack_core& stack) noexcept override
    {
        const iris::core::error r0 = stack.register_interface_handler(0U, *this);
        const iris::core::error r1 = stack.register_interface_handler(1U, *this);
        if (r0 != iris::core::error::ok || r1 != iris::core::error::ok)
        {
            std::fprintf(stderr, "[ncm] register_interface_handler failed\n");
        }
    }

    void pump(usbip_dcd& dcd, iris::device::device_stack_core&) noexcept override
    {
        if (!m_configured)
        {
            return;
        }
        if (!dcd.state(k_int_in).pending && !dcd.state(k_int_in).halted)
        {
            const iris::core::result<size_t> n = m_ncm.pop_notification(m_notif_buf);
            if (n.has_value() && n.value() > 0U)
            {
                const iris::core::error sub =
                    dcd.submit_transfer(k_int_in, std::span<uint8_t>{m_notif_buf}.first(n.value()));
                if (sub != iris::core::error::ok)
                {
                    std::fprintf(stderr, "[ncm] prime INT failed\n");
                }
            }
        }
        if (m_alt == 1U)
        {
            if (!dcd.state(k_bulk_out).pending && !dcd.state(k_bulk_out).halted)
            {
                const iris::core::error sub = dcd.submit_transfer(k_bulk_out, m_out_buf);
                if (sub != iris::core::error::ok && sub != iris::core::error::busy)
                {
                    std::fprintf(stderr, "[ncm] prime OUT failed\n");
                }
            }
            if (!dcd.state(k_bulk_in).pending && !dcd.state(k_bulk_in).halted)
            {
                const iris::core::result<size_t> n = m_ncm.pull_bulk_in(m_in_buf);
                if (n.has_value() && n.value() > 0U)
                {
                    const iris::core::error sub = dcd.submit_transfer(
                        k_bulk_in, std::span<uint8_t>{m_in_buf}.first(n.value()));
                    if (sub != iris::core::error::ok)
                    {
                        std::fprintf(stderr, "[ncm] prime IN failed\n");
                    }
                }
            }
        }
    }

    [[nodiscard]] const iris::device::descriptor_provider& descriptors() const noexcept override
    {
        return *this;
    }

    [[nodiscard]] iris::core::result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (type == iris::usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_string)
        {
            if (index == 0U)
            {
                return std::span<const uint8_t>{m_str_lang};
            }
            if (index == 1U)
            {
                return std::span<const uint8_t>{m_str_mfr};
            }
            if (index == 2U)
            {
                return std::span<const uint8_t>{m_str_prod};
            }
            if (index == 3U)
            {
                return std::span<const uint8_t>{m_str_mac};
            }
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] iris::core::result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? iris::core::result<uint8_t>{uint8_t{2U}}
                         : iris::core::result<uint8_t>{iris::core::error::not_found};
    }

    [[nodiscard]] iris::core::result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_comm_eps};
        }
        if (cfg == 1U && iface == 1U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{};
        }
        if (cfg == 1U && iface == 1U && alt == 1U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_data_eps};
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] iris::core::result<size_t>
    handle_request(const iris::usb::setup_packet& setup, std::span<uint8_t> data) noexcept override
    {
        return m_ncm.handle_request(setup, data);
    }

    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_ncm.on_configuration_changed(cfg);
        m_configured = cfg != 0U;
        m_alt = 0U;
    }

    [[nodiscard]] iris::core::error on_interface_changed(uint8_t iface,
                                                         uint8_t alt) noexcept override
    {
        const iris::core::error err = m_ncm.on_interface_changed(iface, alt);
        if (err == iris::core::error::ok && iface == 1U)
        {
            m_alt = alt;
        }
        return err;
    }

    void on_transfer_complete(const iris::pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_bulk_out && ev.status == iris::pal::transfer_status::completed &&
            ev.actual_length > 0U)
        {
            const iris::core::result<size_t> fed =
                m_ncm.feed_bulk_out(std::span<const uint8_t>{m_out_buf}.first(ev.actual_length));
            if (!fed.has_value())
            {
                std::fprintf(stderr, "[ncm] feed_bulk_out err=%u\n",
                             static_cast<unsigned>(fed.err()));
            }
        }
    }

private:
    echo_net m_net;
    iris::cdc::ncm_device m_ncm;
    bool m_configured{false};
    uint8_t m_alt{0U};
    std::array<uint8_t, 16U> m_notif_buf{};
    std::array<uint8_t, 4096U> m_out_buf{};
    std::array<uint8_t, 4096U> m_in_buf{};

    std::array<uint8_t, 18U> m_dev_desc{18U,   0x01U, 0x00U, 0x02U, 0x02U, 0x00U, 0x00U, 64U, 0x09U,
                                        0x12U, 0x04U, 0x49U, 0x00U, 0x01U, 1U,    2U,    0U,  1U};
    // Config(9) + IF0(9) + Header(5) + Union(5) + Ethernet(13) + NCM(6) + EP0x82(7)
    //           + IF1 Alt0(9) + IF1 Alt1(9) + EP0x01(7) + EP0x81(7) = 86 bytes
    std::array<uint8_t, 86U> m_cfg_desc{
        9U,    0x02U, 86U,   0U,    2U,    1U,    0U,    0x80U, 50U,   9U,    0x04U, 0U,    0U,
        1U,    0x02U, 0x0DU, 0x00U, 0U,    5U,    0x24U, 0x00U, 0x20U, 0x01U, 5U,    0x24U, 0x06U,
        0x00U, 0x01U, 13U,   0x24U, 0x0FU, 3U,    0U,    0U,    0U,    0U,    0xEAU, 0x05U, 0U,
        0U,    0U,    6U,    0x24U, 0x1AU, 0x00U, 0x01U, 0x00U, // NCM Functional 1.00
        7U,    0x05U, 0x82U, 0x03U, 16U,   0U,    8U,    9U,    0x04U, 1U,    0U,    0U,    0x0AU,
        0x00U, 0x01U, 0U,    9U,    0x04U, 1U,    1U,    2U,    0x0AU, 0x00U, 0x01U, 0U,    7U,
        0x05U, 0x01U, 0x02U, 0x00U, 0x02U, 0U,    7U,    0x05U, 0x81U, 0x02U, 0x00U, 0x02U, 0U};
    std::array<iris::pal::dcd_endpoint_config, 1U> m_comm_eps{
        iris::pal::dcd_endpoint_config{k_int_in, iris::usb::transfer_type::interrupt, 16U, 1U, 8U}};
    std::array<iris::pal::dcd_endpoint_config, 2U> m_data_eps{
        iris::pal::dcd_endpoint_config{k_bulk_out, iris::usb::transfer_type::bulk, 512U, 1U, 0U},
        iris::pal::dcd_endpoint_config{k_bulk_in, iris::usb::transfer_type::bulk, 512U, 1U, 0U}};
    std::vector<uint8_t> m_str_lang;
    std::vector<uint8_t> m_str_mfr;
    std::vector<uint8_t> m_str_prod;
    std::vector<uint8_t> m_str_mac;
};

// ── Profile 6: RNDIS USB Ethernet ────────────────────────────

class rndis_profile final : public device_profile,
                            public iris::device::descriptor_provider,
                            public iris::device::control_handler
{
public:
    static constexpr iris::usb::endpoint_address k_int_in{0x82U};
    static constexpr iris::usb::endpoint_address k_bulk_out{0x01U};
    static constexpr iris::usb::endpoint_address k_bulk_in{0x81U};

    rndis_profile()
        : m_rndis(m_net)
        , m_str_lang({4U, 3U, 0x09U, 0x04U})
        , m_str_mfr(make_utf16le_string_descriptor("Iris"))
        , m_str_prod(make_utf16le_string_descriptor("Iris RNDIS Ethernet"))
    {
    }

    [[nodiscard]] iris::usbip::exported_device export_info() const noexcept override
    {
        iris::usbip::exported_device ex{};
        std::strncpy(ex.device.path.data(), "/sys/devices/iris/1-1", ex.device.path.size() - 1U);
        std::strncpy(ex.device.busid.data(), "1-1", ex.device.busid.size() - 1U);
        ex.device.busnum = 1U;
        ex.device.devnum = 2U;
        ex.device.speed = 3U;
        ex.device.id_vendor = 0x1209U;
        ex.device.id_product = 0x4905U;
        ex.device.bcd_device = 0x0100U;
        ex.device.b_device_class = 0x02U;
        ex.device.b_configuration_value = 1U;
        ex.device.b_num_configurations = 1U;
        ex.device.b_num_interfaces = 2U;
        ex.interfaces[0] = {0x02U, 0x02U, 0xFFU, 0U};
        ex.interfaces[1] = {0x0AU, 0x00U, 0x00U, 0U};
        return ex;
    }

    void attach(usbip_dcd&, iris::device::device_stack_core& stack) noexcept override
    {
        const iris::core::error r0 = stack.register_interface_handler(0U, *this);
        const iris::core::error r1 = stack.register_interface_handler(1U, *this);
        if (r0 != iris::core::error::ok || r1 != iris::core::error::ok)
        {
            std::fprintf(stderr, "[rndis] register_interface_handler failed\n");
        }
    }

    void pump(usbip_dcd& dcd, iris::device::device_stack_core&) noexcept override
    {
        if (!m_configured)
        {
            return;
        }
        if (!dcd.state(k_int_in).pending && !dcd.state(k_int_in).halted)
        {
            const iris::core::result<size_t> n = m_rndis.pop_response_available(m_notif_buf);
            if (n.has_value() && n.value() > 0U)
            {
                const iris::core::error sub =
                    dcd.submit_transfer(k_int_in, std::span<uint8_t>{m_notif_buf}.first(n.value()));
                if (sub != iris::core::error::ok)
                {
                    std::fprintf(stderr, "[rndis] prime INT failed\n");
                }
            }
        }
        if (!dcd.state(k_bulk_out).pending && !dcd.state(k_bulk_out).halted)
        {
            const iris::core::error sub = dcd.submit_transfer(k_bulk_out, m_out_buf);
            if (sub != iris::core::error::ok && sub != iris::core::error::busy)
            {
                std::fprintf(stderr, "[rndis] prime OUT failed\n");
            }
        }
        if (!dcd.state(k_bulk_in).pending && !dcd.state(k_bulk_in).halted)
        {
            const iris::core::result<size_t> n = m_rndis.pull_bulk_in(m_in_buf);
            if (n.has_value() && n.value() > 0U)
            {
                const iris::core::error sub =
                    dcd.submit_transfer(k_bulk_in, std::span<uint8_t>{m_in_buf}.first(n.value()));
                if (sub != iris::core::error::ok)
                {
                    std::fprintf(stderr, "[rndis] prime IN failed\n");
                }
            }
        }
    }

    [[nodiscard]] const iris::device::descriptor_provider& descriptors() const noexcept override
    {
        return *this;
    }

    [[nodiscard]] iris::core::result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (type == iris::usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_string)
        {
            if (index == 0U)
            {
                return std::span<const uint8_t>{m_str_lang};
            }
            if (index == 1U)
            {
                return std::span<const uint8_t>{m_str_mfr};
            }
            if (index == 2U)
            {
                return std::span<const uint8_t>{m_str_prod};
            }
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] iris::core::result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? iris::core::result<uint8_t>{uint8_t{2U}}
                         : iris::core::result<uint8_t>{iris::core::error::not_found};
    }

    [[nodiscard]] iris::core::result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_comm_eps};
        }
        if (cfg == 1U && iface == 1U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_data_eps};
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] iris::core::result<size_t>
    handle_request(const iris::usb::setup_packet& setup, std::span<uint8_t> data) noexcept override
    {
        return m_rndis.handle_request(setup, data);
    }

    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_rndis.on_configuration_changed(cfg);
        m_configured = cfg != 0U;
    }

    void on_transfer_complete(const iris::pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_bulk_out && ev.status == iris::pal::transfer_status::completed &&
            ev.actual_length > 0U)
        {
            const iris::core::error err =
                m_rndis.feed_bulk_out(std::span<const uint8_t>{m_out_buf}.first(ev.actual_length));
            if (err != iris::core::error::ok)
            {
                std::fprintf(stderr, "[rndis] feed_bulk_out err=%u\n", static_cast<unsigned>(err));
            }
        }
    }

private:
    echo_net m_net;
    iris::rndis::rndis_device m_rndis;
    bool m_configured{false};
    std::array<uint8_t, 8U> m_notif_buf{};
    std::array<uint8_t, 2048U> m_out_buf{};
    std::array<uint8_t, 2048U> m_in_buf{};

    std::array<uint8_t, 18U> m_dev_desc{18U,   0x01U, 0x00U, 0x02U, 0x02U, 0x00U, 0x00U, 64U, 0x09U,
                                        0x12U, 0x05U, 0x49U, 0x00U, 0x01U, 1U,    2U,    0U,  1U};
    std::array<uint8_t, 67U> m_cfg_desc{
        9U,    0x02U, 67U,   0U,    2U,    1U,    0U,    0x80U, 50U,   9U,    0x04U, 0U,
        0U,    1U,    0x02U, 0x02U, 0xFFU, 0U,    5U,    0x24U, 0x00U, 0x10U, 0x01U, 5U,
        0x24U, 0x01U, 0x00U, 0x01U, 4U,    0x24U, 0x02U, 0x00U, 5U,    0x24U, 0x06U, 0x00U,
        0x01U, 7U,    0x05U, 0x82U, 0x03U, 8U,    0U,    8U,    9U,    0x04U, 1U,    0U,
        2U,    0x0AU, 0x00U, 0x00U, 0U,    7U,    0x05U, 0x01U, 0x02U, 0x00U, 0x02U, 0U,
        7U,    0x05U, 0x81U, 0x02U, 0x00U, 0x02U, 0U};
    std::array<iris::pal::dcd_endpoint_config, 1U> m_comm_eps{
        iris::pal::dcd_endpoint_config{k_int_in, iris::usb::transfer_type::interrupt, 8U, 1U, 8U}};
    std::array<iris::pal::dcd_endpoint_config, 2U> m_data_eps{
        iris::pal::dcd_endpoint_config{k_bulk_out, iris::usb::transfer_type::bulk, 512U, 1U, 0U},
        iris::pal::dcd_endpoint_config{k_bulk_in, iris::usb::transfer_type::bulk, 512U, 1U, 0U}};
    std::vector<uint8_t> m_str_lang;
    std::vector<uint8_t> m_str_mfr;
    std::vector<uint8_t> m_str_prod;
};

// ── Profile 7: Composite IAD (CDC ACM + HID Boot Keyboard) ───

class composite_profile final : public device_profile,
                                public iris::device::descriptor_provider,
                                public iris::device::control_handler
{
public:
    static constexpr iris::usb::endpoint_address k_acm_int_in{0x82U};
    static constexpr iris::usb::endpoint_address k_acm_bulk_out{0x01U};
    static constexpr iris::usb::endpoint_address k_acm_bulk_in{0x81U};
    static constexpr iris::usb::endpoint_address k_hid_int_in{0x83U};

    composite_profile()
        : m_hid(2U, true)
        , m_str_lang({4U, 3U, 0x09U, 0x04U})
        , m_str_mfr(make_utf16le_string_descriptor("Iris"))
        , m_str_prod(make_utf16le_string_descriptor("Iris Composite ACM+HID"))
    {
        const iris::core::error err =
            m_hid.set_report_descriptor(iris::hid::boot_keyboard_report_descriptor());
        if (err != iris::core::error::ok)
        {
            std::fprintf(stderr, "[composite] set_report_descriptor failed\n");
        }
        const uint16_t rlen =
            static_cast<uint16_t>(iris::hid::boot_keyboard_report_descriptor().size());
        m_cfg_desc[91] = static_cast<uint8_t>(rlen & 0xFFU);
        m_cfg_desc[92] = static_cast<uint8_t>(rlen >> 8U);
    }

    [[nodiscard]] iris::usbip::exported_device export_info() const noexcept override
    {
        iris::usbip::exported_device ex{};
        std::strncpy(ex.device.path.data(), "/sys/devices/iris/1-1", ex.device.path.size() - 1U);
        std::strncpy(ex.device.busid.data(), "1-1", ex.device.busid.size() - 1U);
        ex.device.busnum = 1U;
        ex.device.devnum = 2U;
        ex.device.speed = 3U;
        ex.device.id_vendor = 0x1209U;
        ex.device.id_product = 0x4907U;
        ex.device.bcd_device = 0x0100U;
        ex.device.b_device_class = 0xEFU;
        ex.device.b_device_sub_class = 0x02U;
        ex.device.b_device_protocol = 0x01U;
        ex.device.b_configuration_value = 1U;
        ex.device.b_num_configurations = 1U;
        ex.device.b_num_interfaces = 3U;
        ex.interfaces[0] = {0x02U, 0x02U, 0x01U, 0U};
        ex.interfaces[1] = {0x0AU, 0x00U, 0x00U, 0U};
        ex.interfaces[2] = {0x03U, 0x01U, 0x01U, 0U};
        return ex;
    }

    void attach(usbip_dcd&, iris::device::device_stack_core& stack) noexcept override
    {
        const iris::core::error r0 = stack.register_interface_handler(0U, *this);
        const iris::core::error r1 = stack.register_interface_handler(1U, *this);
        const iris::core::error r2 = stack.register_interface_handler(2U, *this);
        if (r0 != iris::core::error::ok || r1 != iris::core::error::ok ||
            r2 != iris::core::error::ok)
        {
            std::fprintf(stderr, "[composite] register_interface_handler failed\n");
        }
    }

    void pump(usbip_dcd& dcd, iris::device::device_stack_core&) noexcept override
    {
        if (!m_configured)
        {
            return;
        }
        if (!dcd.state(k_acm_bulk_out).pending && !dcd.state(k_acm_bulk_out).halted)
        {
            const iris::core::error sub = dcd.submit_transfer(k_acm_bulk_out, m_rx_buf);
            if (sub != iris::core::error::ok && sub != iris::core::error::busy)
            {
                std::fprintf(stderr, "[composite] prime ACM OUT failed\n");
            }
        }
        if (!dcd.state(k_acm_bulk_in).pending && !dcd.state(k_acm_bulk_in).halted &&
            !m_echo_queue.empty())
        {
            m_tx_active = std::move(m_echo_queue.front());
            m_echo_queue.pop_front();
            const iris::core::error sub = dcd.submit_transfer(k_acm_bulk_in, m_tx_active);
            if (sub != iris::core::error::ok)
            {
                std::fprintf(stderr, "[composite] prime ACM IN failed\n");
            }
        }
    }

    [[nodiscard]] const iris::device::descriptor_provider& descriptors() const noexcept override
    {
        return *this;
    }

    [[nodiscard]] iris::core::result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (type == iris::usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_string)
        {
            if (index == 0U)
            {
                return std::span<const uint8_t>{m_str_lang};
            }
            if (index == 1U)
            {
                return std::span<const uint8_t>{m_str_mfr};
            }
            if (index == 2U)
            {
                return std::span<const uint8_t>{m_str_prod};
            }
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] iris::core::result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? iris::core::result<uint8_t>{uint8_t{3U}}
                         : iris::core::result<uint8_t>{iris::core::error::not_found};
    }

    [[nodiscard]] iris::core::result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_acm_comm_eps};
        }
        if (cfg == 1U && iface == 1U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_acm_data_eps};
        }
        if (cfg == 1U && iface == 2U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_hid_eps};
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] iris::core::result<size_t>
    handle_request(const iris::usb::setup_packet& setup, std::span<uint8_t> data) noexcept override
    {
        const uint8_t iface = static_cast<uint8_t>(setup.w_index & 0xFFU);
        if (iface == 2U)
        {
            return m_hid.handle_request(setup, data);
        }
        return m_acm.handle_request(setup, data);
    }

    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_acm.on_configuration_changed(cfg);
        m_hid.on_configuration_changed(cfg);
        m_configured = cfg != 0U;
    }

    void on_transfer_complete(const iris::pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_acm_bulk_out && ev.status == iris::pal::transfer_status::completed &&
            ev.actual_length > 0U)
        {
            m_echo_queue.emplace_back(
                m_rx_buf.begin(), m_rx_buf.begin() + static_cast<std::ptrdiff_t>(ev.actual_length));
        }
    }

private:
    iris::cdc::acm_device m_acm{};
    iris::hid::hid_device m_hid;
    bool m_configured{false};
    std::array<uint8_t, 512U> m_rx_buf{};
    std::deque<std::vector<uint8_t>> m_echo_queue;
    std::vector<uint8_t> m_tx_active;

    std::array<uint8_t, 18U> m_dev_desc{18U,   0x01U, 0x00U, 0x02U, 0xEFU, 0x02U, 0x01U, 64U, 0x09U,
                                        0x12U, 0x07U, 0x49U, 0x00U, 0x01U, 1U,    2U,    0U,  1U};
    // Config(9) + IAD(8) + IF0(9) + Header(5) + CallMgmt(5) + ACM(4) + Union(5) + EP0x82(7)
    //           + IF1(9) + EP0x01(7) + EP0x81(7)
    //           + IF2 HID(9) + HID Desc(9) + EP0x83(7) = 100 bytes
    std::array<uint8_t, 100U> m_cfg_desc{
        9U,    0x02U, 100U,  0U,    3U,    1U,    0U,    0x80U, 50U,   8U,    0x0BU, 0U,
        2U,    0x02U, 0x02U, 0x01U, 0U, // IAD for IF0+IF1
        9U,    0x04U, 0U,    0U,    1U,    0x02U, 0x02U, 0x01U, 0U,    5U,    0x24U, 0x00U,
        0x20U, 0x01U, 5U,    0x24U, 0x01U, 0x00U, 0x01U, 4U,    0x24U, 0x02U, 0x02U, 5U,
        0x24U, 0x06U, 0x00U, 0x01U, 7U,    0x05U, 0x82U, 0x03U, 16U,   0U,    8U,    9U,
        0x04U, 1U,    0U,    2U,    0x0AU, 0x00U, 0x00U, 0U,    7U,    0x05U, 0x01U, 0x02U,
        0x00U, 0x02U, 0U,    7U,    0x05U, 0x81U, 0x02U, 0x00U, 0x02U, 0U,    9U,    0x04U,
        2U,    0U,    1U,    0x03U, 0x01U, 0x01U, 0U,    9U,    0x21U, 0x11U, 0x01U, 0U,
        1U,    0x22U, 0U,    0U,    7U,    0x05U, 0x83U, 0x03U, 8U,    0U,    8U};
    std::array<iris::pal::dcd_endpoint_config, 1U> m_acm_comm_eps{iris::pal::dcd_endpoint_config{
        k_acm_int_in, iris::usb::transfer_type::interrupt, 16U, 1U, 8U}};
    std::array<iris::pal::dcd_endpoint_config, 2U> m_acm_data_eps{
        iris::pal::dcd_endpoint_config{k_acm_bulk_out, iris::usb::transfer_type::bulk, 512U, 1U,
                                       0U},
        iris::pal::dcd_endpoint_config{k_acm_bulk_in, iris::usb::transfer_type::bulk, 512U, 1U,
                                       0U}};
    std::array<iris::pal::dcd_endpoint_config, 1U> m_hid_eps{iris::pal::dcd_endpoint_config{
        k_hid_int_in, iris::usb::transfer_type::interrupt, 8U, 1U, 8U}};
    std::vector<uint8_t> m_str_lang;
    std::vector<uint8_t> m_str_mfr;
    std::vector<uint8_t> m_str_prod;
};

// ── Profile 8: DFU 1.1 Firmware Upgrade ──────────────────────

class ram_firmware_store final : public iris::dfu::firmware_store
{
public:
    static constexpr size_t k_block_size = 256U;
    static constexpr size_t k_capacity = 65536U;

    ram_firmware_store()
        : m_image(k_capacity, 0U)
    {
    }

    [[nodiscard]] iris::core::error write_block(uint16_t block_num,
                                                std::span<const uint8_t> data) noexcept override
    {
        const size_t offset = static_cast<size_t>(block_num) * k_block_size;
        if (offset > k_capacity || data.size() > k_capacity - offset)
        {
            return iris::core::error::invalid_argument;
        }
        if (block_num == 0U)
        {
            m_written_size = 0U;
        }
        std::copy(data.begin(), data.end(), m_image.begin() + static_cast<std::ptrdiff_t>(offset));
        const size_t end = offset + data.size();
        if (end > m_written_size)
        {
            m_written_size = end;
        }
        return iris::core::error::ok;
    }

    [[nodiscard]] iris::core::result<size_t> read_block(uint16_t block_num,
                                                        std::span<uint8_t> out) noexcept override
    {
        const size_t offset = static_cast<size_t>(block_num) * out.size();
        if (offset >= m_written_size)
        {
            return size_t{0U};
        }
        const size_t n = std::min(out.size(), m_written_size - offset);
        std::copy_n(m_image.begin() + static_cast<std::ptrdiff_t>(offset), n, out.begin());
        return n;
    }

    [[nodiscard]] size_t image_size() const noexcept override
    {
        return m_written_size;
    }

private:
    std::vector<uint8_t> m_image;
    size_t m_written_size{0U};
};

class dfu_profile final : public device_profile,
                          public iris::device::descriptor_provider,
                          public iris::device::control_handler
{
public:
    dfu_profile()
        : m_dfu_desc{iris::dfu::k_attr_can_dnload | iris::dfu::k_attr_can_upload |
                         iris::dfu::k_attr_manifestation_tolerant,
                     1000U, 256U, iris::dfu::k_bcd_dfu_version}
        , m_dfu(0U, m_dfu_desc, true, &m_store)
        , m_str_lang({4U, 3U, 0x09U, 0x04U})
        , m_str_mfr(make_utf16le_string_descriptor("Iris"))
        , m_str_prod(make_utf16le_string_descriptor("Iris DFU Bootloader"))
        , m_str_alt(make_utf16le_string_descriptor("Iris Internal Flash"))
    {
        const iris::core::error enc =
            m_dfu_desc.encode(std::span<uint8_t>{m_cfg_desc}.subspan(18U, 9U));
        if (enc != iris::core::error::ok)
        {
            std::fprintf(stderr, "[dfu] functional descriptor encode failed\n");
        }
    }

    [[nodiscard]] iris::usbip::exported_device export_info() const noexcept override
    {
        iris::usbip::exported_device ex{};
        std::strncpy(ex.device.path.data(), "/sys/devices/iris/1-1", ex.device.path.size() - 1U);
        std::strncpy(ex.device.busid.data(), "1-1", ex.device.busid.size() - 1U);
        ex.device.busnum = 1U;
        ex.device.devnum = 2U;
        ex.device.speed = 3U;
        ex.device.id_vendor = 0x1209U;
        ex.device.id_product = 0x4908U;
        ex.device.bcd_device = 0x0100U;
        ex.device.b_configuration_value = 1U;
        ex.device.b_num_configurations = 1U;
        ex.device.b_num_interfaces = 1U;
        ex.interfaces[0] = {0xFEU, 0x01U, 0x02U, 0U};
        return ex;
    }

    void attach(usbip_dcd&, iris::device::device_stack_core& stack) noexcept override
    {
        const iris::core::error r = stack.register_interface_handler(0U, *this);
        if (r != iris::core::error::ok)
        {
            std::fprintf(stderr, "[dfu] register_interface_handler failed\n");
        }
    }

    void pump(usbip_dcd&, iris::device::device_stack_core&) noexcept override
    {
        m_dfu.tick(elapsed_ms());
    }

    [[nodiscard]] const iris::device::descriptor_provider& descriptors() const noexcept override
    {
        return *this;
    }

    [[nodiscard]] iris::core::result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (type == iris::usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_dev_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_cfg_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_string)
        {
            if (index == 0U)
            {
                return std::span<const uint8_t>{m_str_lang};
            }
            if (index == 1U)
            {
                return std::span<const uint8_t>{m_str_mfr};
            }
            if (index == 2U)
            {
                return std::span<const uint8_t>{m_str_prod};
            }
            if (index == 3U)
            {
                return std::span<const uint8_t>{m_str_alt};
            }
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] iris::core::result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? iris::core::result<uint8_t>{uint8_t{1U}}
                         : iris::core::result<uint8_t>{iris::core::error::not_found};
    }

    [[nodiscard]] iris::core::result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{};
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] iris::core::result<size_t>
    handle_request(const iris::usb::setup_packet& setup, std::span<uint8_t> data) noexcept override
    {
        m_dfu.tick(elapsed_ms());
        return m_dfu.handle_request(setup, data);
    }

private:
    [[nodiscard]] uint32_t elapsed_ms() const noexcept
    {
        const auto dt = std::chrono::steady_clock::now() - m_start;
        return static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(dt).count());
    }

    std::chrono::steady_clock::time_point m_start{std::chrono::steady_clock::now()};
    ram_firmware_store m_store;
    iris::dfu::functional_descriptor m_dfu_desc;
    iris::dfu::dfu_device m_dfu;

    std::array<uint8_t, 18U> m_dev_desc{18U,   0x01U, 0x00U, 0x02U, 0x00U, 0x00U, 0x00U, 64U, 0x09U,
                                        0x12U, 0x08U, 0x49U, 0x00U, 0x01U, 1U,    2U,    0U,  1U};
    // Config(9) + IF0 DFU Mode(9) + DFU Functional(9) = 27 bytes
    std::array<uint8_t, 27U> m_cfg_desc{9U, 0x02U, 27U, 0U, 1U, 1U,    0U,    0x80U, 50U,
                                        9U, 0x04U, 0U,  0U, 0U, 0xFEU, 0x01U, 0x02U, 3U,
                                        9U, 0x21U, 0U,  0U, 0U, 0U,    0U,    0U,    0U};
    std::vector<uint8_t> m_str_lang;
    std::vector<uint8_t> m_str_mfr;
    std::vector<uint8_t> m_str_prod;
    std::vector<uint8_t> m_str_alt;
};

// ── Pending Host URB Queue & Session Engine ──────────────────

struct pending_urb
{
    iris::usbip::submit_header cmd{};
    std::vector<uint8_t> out_data;
    size_t offset{0U};
};

[[nodiscard]] bool send_ret_submit(int fd, const iris::usbip::submit_header& cmd, int32_t status,
                                   uint32_t actual_length, std::span<const uint8_t> in_payload)
{
    iris::usbip::submit_header ret{};
    ret.basic.command = iris::usbip::k_ret_submit;
    ret.basic.seqnum = cmd.basic.seqnum;
    ret.transfer_flags = static_cast<uint32_t>(status);
    ret.transfer_buffer_length = actual_length;
    ret.start_frame = cmd.start_frame;
    ret.number_of_packets = cmd.number_of_packets;
    std::array<uint8_t, iris::usbip::k_header_size> wire{};
    if (iris::usbip::encode_submit_header(wire, ret) != iris::core::error::ok)
    {
        return false;
    }
    if (!send_all(fd, wire))
    {
        return false;
    }
    if (cmd.basic.direction == 1U && actual_length > 0U)
    {
        return send_all(fd, in_payload.first(actual_length));
    }
    return true;
}

[[nodiscard]] bool send_ret_unlink(int fd, const iris::usbip::unlink_header& cmd, bool unlinked)
{
    iris::usbip::unlink_header ret{};
    ret.basic.command = iris::usbip::k_ret_unlink;
    ret.basic.seqnum = cmd.basic.seqnum;
    ret.unlink_seqnum = unlinked ? static_cast<uint32_t>(-104) : 0U;
    std::array<uint8_t, iris::usbip::k_header_size> wire{};
    if (iris::usbip::encode_unlink_header(wire, ret) != iris::core::error::ok)
    {
        return false;
    }
    return send_all(fd, wire);
}

void run_virtual_set_address(usbip_dcd& dcd, iris::device::device_stack_core& stack) noexcept
{
    // Linux vhci-hcd handles SET_ADDRESS locally and sends GET_DESCRIPTOR / SET_CONFIGURATION
    // directly over USB/IP. Advance Iris's device_stack to Address(1) on import.
    const iris::usb::setup_packet set_addr{0x00U, 0x05U, 1U, 0U, 0U};
    dcd.inject_setup(set_addr);
    const iris::core::error p1 = stack.poll();
    const iris::usb::endpoint_address ep0_in{0x80U};
    if (p1 == iris::core::error::ok && dcd.state(ep0_in).pending)
    {
        dcd.complete_ep(ep0_in, 0U);
        const iris::core::error p2 = stack.poll();
        if (p2 != iris::core::error::ok)
        {
            std::fprintf(stderr, "[usblab] virtual SET_ADDRESS poll2 err=%u\n",
                         static_cast<unsigned>(p2));
        }
    }
}

[[nodiscard]] bool handle_ep0_submit(int fd, usbip_dcd& dcd, iris::device::device_stack_core& stack,
                                     device_profile& profile, const iris::usbip::submit_header& cmd,
                                     std::span<const uint8_t> out_data)
{
    const iris::core::result<iris::usb::setup_packet> setup = iris::usb::decode_setup(cmd.setup);
    if (!setup.has_value())
    {
        return send_ret_submit(fd, cmd, -32, 0U, {});
    }

    // Intercept SET_ADDRESS if a client ever sends it (safe no-op if already addressed).
    if (setup.value().bm_request_type == 0x00U && setup.value().b_request == 0x05U)
    {
        return send_ret_submit(fd, cmd, 0, 0U, {});
    }

    dcd.inject_setup(setup.value());
    if (stack.poll() != iris::core::error::ok)
    {
        return send_ret_submit(fd, cmd, -32, 0U, {});
    }

    const iris::usb::endpoint_address ep0_in{0x80U};
    const iris::usb::endpoint_address ep0_out{0x00U};
    const bool dir_in = (setup.value().bm_request_type & 0x80U) != 0U;

    if (dcd.state(ep0_in).halted || dcd.state(ep0_out).halted)
    {
        return send_ret_submit(fd, cmd, -32, 0U, {});
    }

    if (dir_in && setup.value().w_length > 0U)
    {
        if (!dcd.state(ep0_in).pending)
        {
            return send_ret_submit(fd, cmd, -32, 0U, {});
        }
        const std::span<uint8_t> dev_buf = dcd.state(ep0_in).buffer;
        const size_t n = std::min(dev_buf.size(), static_cast<size_t>(cmd.transfer_buffer_length));
        std::vector<uint8_t> reply_data(dev_buf.begin(),
                                        dev_buf.begin() + static_cast<std::ptrdiff_t>(n));
        dcd.complete_ep(ep0_in, static_cast<uint32_t>(dev_buf.size()));
        if (stack.poll() != iris::core::error::ok)
        {
            return send_ret_submit(fd, cmd, -32, 0U, {});
        }
        if (dcd.state(ep0_out).pending)
        {
            dcd.complete_ep(ep0_out, 0U);
            if (stack.poll() != iris::core::error::ok)
            {
                return send_ret_submit(fd, cmd, -32, 0U, {});
            }
        }
        profile.pump(dcd, stack);
        return send_ret_submit(fd, cmd, 0, static_cast<uint32_t>(n), reply_data);
    }

    if (!dir_in && setup.value().w_length > 0U)
    {
        if (!dcd.state(ep0_out).pending)
        {
            return send_ret_submit(fd, cmd, -32, 0U, {});
        }
        const std::span<uint8_t> dev_buf = dcd.state(ep0_out).buffer;
        const size_t n = std::min(out_data.size(), dev_buf.size());
        std::copy_n(out_data.begin(), n, dev_buf.begin());
        dcd.complete_ep(ep0_out, static_cast<uint32_t>(n));
        if (stack.poll() != iris::core::error::ok)
        {
            return send_ret_submit(fd, cmd, -32, 0U, {});
        }
        if (dcd.state(ep0_in).halted || dcd.state(ep0_out).halted)
        {
            return send_ret_submit(fd, cmd, -32, 0U, {});
        }
        if (dcd.state(ep0_in).pending)
        {
            dcd.complete_ep(ep0_in, 0U);
            if (stack.poll() != iris::core::error::ok)
            {
                return send_ret_submit(fd, cmd, -32, 0U, {});
            }
        }
        profile.pump(dcd, stack);
        return send_ret_submit(fd, cmd, 0, static_cast<uint32_t>(n), {});
    }

    // No-data Control request (wLength == 0): complete EP0 IN status ZLP.
    if (dcd.state(ep0_in).pending)
    {
        dcd.complete_ep(ep0_in, 0U);
        if (stack.poll() != iris::core::error::ok)
        {
            return send_ret_submit(fd, cmd, -32, 0U, {});
        }
    }
    profile.pump(dcd, stack);
    return send_ret_submit(fd, cmd, 0, 0U, {});
}

[[nodiscard]] bool drain_pending_urbs(int fd, usbip_dcd& dcd,
                                      iris::device::device_stack_core& stack,
                                      device_profile& profile, std::deque<pending_urb>& pending)
{
    bool progress = true;
    while (progress)
    {
        progress = false;
        profile.pump(dcd, stack);
        for (auto it = pending.begin(); it != pending.end();)
        {
            const iris::usb::endpoint_address ep{static_cast<uint8_t>(it->cmd.basic.ep),
                                                 it->cmd.basic.direction == 1U
                                                     ? iris::usb::direction::in
                                                     : iris::usb::direction::out};
            const usbip_dcd::ep_state& st = dcd.state(ep);
            if (st.halted)
            {
                if (!send_ret_submit(fd, it->cmd, -32, 0U, {}))
                {
                    return false;
                }
                it = pending.erase(it);
                progress = true;
                continue;
            }
            if (!st.pending)
            {
                ++it;
                continue;
            }

            if (it->cmd.basic.direction == 0U)
            {
                // Bulk/Interrupt OUT: feed chunks until all out_data bytes are consumed.
                bool stalled = false;
                while (it->offset < it->out_data.size())
                {
                    profile.pump(dcd, stack);
                    const usbip_dcd::ep_state& cur = dcd.state(ep);
                    if (cur.halted)
                    {
                        stalled = true;
                        break;
                    }
                    if (!cur.pending)
                    {
                        break;
                    }
                    const size_t avail = it->out_data.size() - it->offset;
                    const size_t chunk = std::min(avail, cur.buffer.size());
                    std::copy_n(it->out_data.begin() + static_cast<std::ptrdiff_t>(it->offset),
                                chunk, cur.buffer.begin());
                    it->offset += chunk;
                    dcd.complete_ep(ep, static_cast<uint32_t>(chunk));
                    if (stack.poll() != iris::core::error::ok)
                    {
                        return false;
                    }
                    profile.pump(dcd, stack);
                }
                if (stalled)
                {
                    if (!send_ret_submit(fd, it->cmd, -32, static_cast<uint32_t>(it->offset), {}))
                    {
                        return false;
                    }
                    it = pending.erase(it);
                    progress = true;
                    continue;
                }
                if (it->offset >= it->out_data.size())
                {
                    if (!send_ret_submit(fd, it->cmd, 0, static_cast<uint32_t>(it->offset), {}))
                    {
                        return false;
                    }
                    it = pending.erase(it);
                    progress = true;
                    continue;
                }
                ++it;
            }
            else
            {
                // Bulk/Interrupt IN: pull full-packet chunks up to transfer_buffer_length.
                std::vector<uint8_t> reply;
                const size_t limit = static_cast<size_t>(it->cmd.transfer_buffer_length);
                const uint16_t mps =
                    st.config.max_packet_size > 0U ? st.config.max_packet_size : 64U;
                while (reply.size() < limit)
                {
                    profile.pump(dcd, stack);
                    const usbip_dcd::ep_state& cur = dcd.state(ep);
                    if (cur.halted || !cur.pending)
                    {
                        break;
                    }
                    const size_t remaining = limit - reply.size();
                    const size_t chunk = std::min(cur.buffer.size(), remaining);
                    reply.insert(reply.end(), cur.buffer.begin(),
                                 cur.buffer.begin() + static_cast<std::ptrdiff_t>(chunk));
                    dcd.complete_ep(ep, static_cast<uint32_t>(chunk));
                    if (stack.poll() != iris::core::error::ok)
                    {
                        return false;
                    }
                    profile.pump(dcd, stack);
                    // Short packet (or non-multiple of MPS) terminates the USB transfer.
                    if (chunk < mps || (chunk % mps) != 0U)
                    {
                        break;
                    }
                }
                if (!send_ret_submit(fd, it->cmd, 0, static_cast<uint32_t>(reply.size()), reply))
                {
                    return false;
                }
                it = pending.erase(it);
                progress = true;
            }
        }
    }
    return true;
}

void serve_connection(int client_fd, device_profile& profile)
{
    int one = 1;
    if (::setsockopt(client_fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one)) != 0)
    {
        std::fprintf(stderr, "[usblab] TCP_NODELAY failed\n");
    }

    std::array<uint8_t, 8U> op_hdr{};
    if (!recv_all(client_fd, op_hdr))
    {
        return;
    }
    const iris::core::result<iris::usbip::op_common> op = iris::usbip::decode_op_common(op_hdr);
    if (!op.has_value())
    {
        std::fprintf(stderr, "[usblab] malformed op_common\n");
        return;
    }

    iris::usbip::server mgmt;
    if (mgmt.export_device(profile.export_info()) != iris::core::error::ok)
    {
        return;
    }

    std::array<uint8_t, 2048U> reply{};
    if (op.value().code == iris::usbip::k_op_req_devlist)
    {
        const iris::core::result<size_t> n = mgmt.handle_devlist(reply);
        if (n.has_value())
        {
            if (!send_all(client_fd, std::span<const uint8_t>{reply}.first(n.value())))
            {
                std::fprintf(stderr, "[usblab] send devlist failed\n");
            }
        }
        return;
    }

    if (op.value().code != iris::usbip::k_op_req_import)
    {
        std::fprintf(stderr, "[usblab] unknown op code 0x%04x\n", op.value().code);
        return;
    }

    std::array<uint8_t, 40U> import_req{};
    std::copy(op_hdr.begin(), op_hdr.end(), import_req.begin());
    if (!recv_all(client_fd, std::span<uint8_t>{import_req}.subspan(8U)))
    {
        return;
    }
    const iris::core::result<size_t> imp_len = mgmt.handle_import(import_req, reply);
    if (!imp_len.has_value() ||
        !send_all(client_fd, std::span<const uint8_t>{reply}.first(imp_len.value())))
    {
        return;
    }
    if (!mgmt.import_active())
    {
        std::fprintf(stderr, "[usblab] import rejected\n");
        return;
    }

    std::fprintf(stderr, "[usblab] device 1-1 imported by Linux vhci-hcd\n");
    std::fflush(stderr);

    // Stand up a fresh Iris device_stack for this USB/IP session.
    usbip_dcd dcd;
    iris::device::device_stack<4U, 4U, 512U> stack(dcd, profile.descriptors());
    profile.attach(dcd, stack);
    if (stack.start() != iris::core::error::ok)
    {
        std::fprintf(stderr, "[usblab] stack.start failed\n");
        return;
    }
    dcd.inject_bus_reset(iris::usb::speed::high);
    if (stack.poll() != iris::core::error::ok)
    {
        return;
    }
    run_virtual_set_address(dcd, stack);

    std::deque<pending_urb> pending;
    while (!g_stop)
    {
        if (!drain_pending_urbs(client_fd, dcd, stack, profile, pending))
        {
            break;
        }
        pollfd pfd{};
        pfd.fd = client_fd;
        pfd.events = POLLIN;
        const int pr = ::poll(&pfd, 1U, 10);
        if (pr < 0)
        {
            break;
        }
        if (pr == 0)
        {
            continue;
        }
        if ((pfd.revents & (POLLERR | POLLHUP)) != 0)
        {
            break;
        }

        std::array<uint8_t, iris::usbip::k_header_size> hdr_bytes{};
        if (!recv_all(client_fd, hdr_bytes))
        {
            break;
        }
        const uint32_t command = (static_cast<uint32_t>(hdr_bytes[0]) << 24U) |
                                 (static_cast<uint32_t>(hdr_bytes[1]) << 16U) |
                                 (static_cast<uint32_t>(hdr_bytes[2]) << 8U) |
                                 static_cast<uint32_t>(hdr_bytes[3]);

        if (command == iris::usbip::k_cmd_unlink)
        {
            const iris::core::result<iris::usbip::unlink_header> unlink =
                iris::usbip::decode_unlink_header(hdr_bytes);
            if (!unlink.has_value())
            {
                break;
            }
            bool found = false;
            for (auto it = pending.begin(); it != pending.end(); ++it)
            {
                if (it->cmd.basic.seqnum == unlink.value().unlink_seqnum)
                {
                    pending.erase(it);
                    found = true;
                    break;
                }
            }
            if (!send_ret_unlink(client_fd, unlink.value(), found))
            {
                break;
            }
            continue;
        }

        if (command != iris::usbip::k_cmd_submit)
        {
            std::fprintf(stderr, "[usblab] unexpected URB command 0x%08x\n", command);
            break;
        }

        const iris::core::result<iris::usbip::submit_header> submit =
            iris::usbip::decode_submit_header(hdr_bytes);
        if (!submit.has_value())
        {
            break;
        }

        std::vector<uint8_t> out_data;
        if (submit.value().basic.direction == 0U && submit.value().transfer_buffer_length > 0U)
        {
            out_data.resize(submit.value().transfer_buffer_length);
            if (!recv_all(client_fd, out_data))
            {
                break;
            }
        }

        if (submit.value().basic.ep == 0U)
        {
            if (!handle_ep0_submit(client_fd, dcd, stack, profile, submit.value(), out_data))
            {
                break;
            }
        }
        else
        {
            pending_urb urb{};
            urb.cmd = submit.value();
            urb.out_data = std::move(out_data);
            pending.push_back(std::move(urb));
        }
    }

    std::fprintf(stderr, "[usblab] session closed\n");
    std::fflush(stderr);
}

[[nodiscard]] std::unique_ptr<device_profile> create_profile(std::string_view name)
{
    if (name == "msc")
    {
        return std::make_unique<msc_profile>();
    }
    if (name == "acm")
    {
        return std::make_unique<acm_profile>();
    }
    if (name == "ecm")
    {
        return std::make_unique<ecm_profile>();
    }
    if (name == "ncm")
    {
        return std::make_unique<ncm_profile>();
    }
    if (name == "rndis")
    {
        return std::make_unique<rndis_profile>();
    }
    if (name == "hid")
    {
        return std::make_unique<hid_profile>();
    }
    if (name == "composite")
    {
        return std::make_unique<composite_profile>();
    }
    if (name == "dfu")
    {
        return std::make_unique<dfu_profile>();
    }
    return nullptr;
}

} // namespace

int main(int argc, char** argv)
{
    std::string profile_name = "msc";
    uint16_t port = iris::usbip::k_tcp_port;

    for (int i = 1; i < argc; ++i)
    {
        const std::string_view arg(argv[i]);
        if (arg == "--profile" && i + 1 < argc)
        {
            profile_name = argv[++i];
        }
        else if (arg == "--port" && i + 1 < argc)
        {
            port = static_cast<uint16_t>(std::strtoul(argv[++i], nullptr, 10));
        }
        else if (arg == "--help" || arg == "-h")
        {
            std::printf("Usage: iris_usblab_server [--profile "
                        "msc|acm|ecm|ncm|rndis|hid|composite|dfu] [--port 3240]\n");
            return 0;
        }
    }

    std::unique_ptr<device_profile> profile = create_profile(profile_name);
    if (profile == nullptr)
    {
        std::fprintf(stderr,
                     "Unknown profile: %s (expected msc|acm|ecm|ncm|rndis|hid|composite|dfu)\n",
                     profile_name.c_str());
        return 1;
    }

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    const int listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0)
    {
        std::perror("socket");
        return 1;
    }
    int reuse = 1;
    if (::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) != 0)
    {
        std::perror("setsockopt");
        ::close(listen_fd);
        return 1;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (::bind(listen_fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0)
    {
        std::perror("bind");
        ::close(listen_fd);
        return 1;
    }
    if (::listen(listen_fd, 4) != 0)
    {
        std::perror("listen");
        ::close(listen_fd);
        return 1;
    }

    std::fprintf(stderr, "[usblab] listening on 0.0.0.0:%u profile=%s busid=1-1\n",
                 static_cast<unsigned>(port), profile_name.c_str());
    std::fflush(stderr);

    while (!g_stop)
    {
        pollfd pfd{};
        pfd.fd = listen_fd;
        pfd.events = POLLIN;
        const int pr = ::poll(&pfd, 1U, 100);
        if (pr <= 0)
        {
            continue;
        }
        const int client_fd = ::accept(listen_fd, nullptr, nullptr);
        if (client_fd < 0)
        {
            continue;
        }
        serve_connection(client_fd, *profile);
        ::close(client_fd);
    }

    ::close(listen_fd);
    return 0;
}
