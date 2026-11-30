// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

// Unit tests for control_pipe against mock_device_controller. Spec: USB-2.0 §5.5.3 (p.39),
// §5.5.5 (p.43), §8.5.3 (p.225-228); printed page numbers.

#include "iris/core/error.hpp"
#include "iris/device/control_pipe.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/pal/mock/mock_device_controller.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>

namespace
{

using iris::core::error;
using iris::device::control_pipe;
using iris::pal::dcd_event;
using iris::pal::dcd_event_type;
using iris::pal::transfer_status;
using iris::pal::mock::dcd_method;
using iris::usb::endpoint_address;
using outcome = control_pipe::outcome;
using stage = control_pipe::stage;

constexpr endpoint_address k_in{0x80U};
constexpr endpoint_address k_out{0x00U};

class control_pipe_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_EQ(dcd.init(), error::ok);
        ASSERT_EQ(dcd.connect(), error::ok);
    }

    /// Pop the next event, which must be a transfer completion, and feed it to the pipe.
    control_pipe::completion deliver()
    {
        dcd_event event{};
        EXPECT_TRUE(dcd.poll_event(event));
        EXPECT_EQ(event.type, dcd_event_type::transfer_complete);
        return pipe.on_transfer_complete(event);
    }

    iris::pal::mock::mock_device_controller<64U, 16U> dcd{};
    std::array<uint8_t, 128> storage{};
    control_pipe pipe{dcd, storage};
};

// ── construction ─────────────────────────────────────────────

TEST_F(control_pipe_test, starts_idle_with_whole_buffer)
{
    EXPECT_EQ(pipe.current_stage(), stage::idle);
    EXPECT_EQ(pipe.buffer().size(), storage.size());
    EXPECT_EQ(pipe.buffer().data(), storage.data());
    EXPECT_TRUE(pipe.received().empty());
    EXPECT_FALSE(pipe.in_pending());
    EXPECT_FALSE(pipe.out_pending());
}

// ── control read (§8.5.3, Figure 8-37) ──────────────────────

TEST_F(control_pipe_test, read_submits_data_in_and_primes_status_out)
{
    ASSERT_EQ(pipe.start_read(18U, 64U, 64U), error::ok);
    EXPECT_EQ(pipe.current_stage(), stage::data_in);
    EXPECT_EQ(dcd.pending_buffer(k_in).size(), 18U);
    EXPECT_EQ(dcd.pending_buffer(k_in).data(), storage.data());
    EXPECT_TRUE(dcd.has_pending(k_out));
    EXPECT_TRUE(dcd.pending_buffer(k_out).empty());
    EXPECT_TRUE(pipe.in_pending());
    EXPECT_TRUE(pipe.out_pending());
}

TEST_F(control_pipe_test, read_short_packet_needs_no_zlp_then_status_completes)
{
    // §5.5.3: a packet shorter than wMaxPacketSize ends the Data stage.
    ASSERT_EQ(pipe.start_read(18U, 64U, 64U), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_in, 18U), error::ok);
    EXPECT_EQ(deliver().result, outcome::none);
    EXPECT_EQ(pipe.current_stage(), stage::status_out);
    EXPECT_FALSE(dcd.has_pending(k_in));
    ASSERT_EQ(dcd.complete_transfer(k_out, 0U), error::ok);
    EXPECT_EQ(deliver().result, outcome::completed);
    EXPECT_EQ(pipe.current_stage(), stage::idle);
}

TEST_F(control_pipe_test, read_multiple_of_max_packet_below_wlength_sends_zlp)
{
    // §5.5.3 / §8.5.3.2 (p.228): exact multiple of wMaxPacketSize shorter than wLength ends
    // with a zero-length packet.
    ASSERT_EQ(pipe.start_read(64U, 255U, 64U), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_in, 64U), error::ok);
    EXPECT_EQ(deliver().result, outcome::none);
    EXPECT_EQ(pipe.current_stage(), stage::data_in);
    ASSERT_TRUE(dcd.has_pending(k_in));
    EXPECT_TRUE(dcd.pending_buffer(k_in).empty());
    ASSERT_EQ(dcd.complete_transfer(k_in, 0U), error::ok);
    EXPECT_EQ(deliver().result, outcome::none);
    EXPECT_EQ(pipe.current_stage(), stage::status_out);
}

TEST_F(control_pipe_test, read_multiple_of_small_max_packet_sends_zlp)
{
    ASSERT_EQ(pipe.start_read(16U, 18U, 8U), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_in, 16U), error::ok);
    EXPECT_EQ(deliver().result, outcome::none);
    EXPECT_TRUE(dcd.has_pending(k_in));
    EXPECT_TRUE(dcd.pending_buffer(k_in).empty());
}

TEST_F(control_pipe_test, read_equal_to_wlength_never_sends_zlp)
{
    // §5.5.3: the Data stage also ends when exactly wLength bytes were transferred.
    ASSERT_EQ(pipe.start_read(64U, 64U, 64U), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_in, 64U), error::ok);
    EXPECT_EQ(deliver().result, outcome::none);
    EXPECT_FALSE(dcd.has_pending(k_in));
    EXPECT_EQ(pipe.current_stage(), stage::status_out);
}

TEST_F(control_pipe_test, read_of_zero_bytes_is_a_single_zero_length_packet)
{
    ASSERT_EQ(pipe.start_read(0U, 8U, 64U), error::ok);
    EXPECT_TRUE(dcd.pending_buffer(k_in).empty());
    ASSERT_EQ(dcd.complete_transfer(k_in, 0U), error::ok);
    EXPECT_EQ(deliver().result, outcome::none);
    EXPECT_FALSE(dcd.has_pending(k_in));
}

TEST_F(control_pipe_test, read_with_zero_max_packet_size_is_refused)
{
    ASSERT_EQ(pipe.start_read(64U, 100U, 0U), error::invalid_argument);
    EXPECT_FALSE(dcd.has_pending(k_in));
}

TEST_F(control_pipe_test, read_longer_than_wlength_or_buffer_is_refused)
{
    // §9.3.5 (p.249): never return more than wLength.
    EXPECT_EQ(pipe.start_read(20U, 18U, 64U), error::invalid_argument);
    EXPECT_EQ(pipe.start_read(129U, 200U, 64U), error::invalid_argument);
    EXPECT_FALSE(dcd.has_pending(k_in));
    EXPECT_EQ(pipe.current_stage(), stage::idle);
}

TEST_F(control_pipe_test, status_out_before_data_completion_ends_transfer)
{
    // §8.5.3.3 (p.228): the start of the Status stage confirms the host got the data.
    ASSERT_EQ(pipe.start_read(18U, 64U, 64U), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_out, 0U), error::ok);
    EXPECT_EQ(deliver().result, outcome::completed);
    EXPECT_EQ(pipe.current_stage(), stage::idle);
    EXPECT_TRUE(pipe.in_pending());
}

TEST_F(control_pipe_test, read_data_stage_failure_stalls)
{
    ASSERT_EQ(pipe.start_read(18U, 64U, 64U), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_in, 0U, transfer_status::failed), error::ok);
    EXPECT_EQ(deliver().result, outcome::aborted);
    EXPECT_EQ(pipe.current_stage(), stage::stalled);
    EXPECT_TRUE(dcd.is_stalled(k_in));
    EXPECT_TRUE(dcd.is_stalled(k_out));
}

TEST_F(control_pipe_test, read_data_stage_cancel_aborts_without_stall)
{
    ASSERT_EQ(pipe.start_read(18U, 64U, 64U), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_in, 0U, transfer_status::cancelled), error::ok);
    EXPECT_EQ(deliver().result, outcome::aborted);
    EXPECT_EQ(pipe.current_stage(), stage::idle);
    EXPECT_FALSE(dcd.is_stalled(k_in));
}

TEST_F(control_pipe_test, zlp_submit_failure_is_reported_and_stalls)
{
    ASSERT_EQ(pipe.start_read(64U, 128U, 64U), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_in, 64U), error::ok);
    dcd.fail_next(dcd_method::submit_transfer, error::io_error);
    const control_pipe::completion done = deliver();
    EXPECT_EQ(done.result, outcome::aborted);
    EXPECT_EQ(done.error, error::io_error);
    EXPECT_EQ(pipe.current_stage(), stage::stalled);
}

TEST_F(control_pipe_test, read_data_submit_failure_is_returned)
{
    dcd.fail_next(dcd_method::submit_transfer, error::busy);
    EXPECT_EQ(pipe.start_read(18U, 64U, 64U), error::busy);
    EXPECT_FALSE(pipe.in_pending());
    EXPECT_FALSE(pipe.out_pending());
}

TEST_F(control_pipe_test, read_status_prime_failure_is_returned)
{
    ASSERT_EQ(dcd.submit_transfer(k_out, {}), error::ok); // occupy EP0 OUT
    EXPECT_EQ(pipe.start_read(18U, 64U, 64U), error::busy);
    EXPECT_TRUE(pipe.in_pending());
    EXPECT_FALSE(pipe.out_pending());
}

// ── control write ────────────────────────────────────────────

TEST_F(control_pipe_test, write_receives_exactly_wlength_then_reports_data)
{
    ASSERT_EQ(pipe.start_write(5U), error::ok);
    EXPECT_EQ(pipe.current_stage(), stage::data_out);
    EXPECT_EQ(dcd.pending_buffer(k_out).size(), 5U);
    const std::array<uint8_t, 5> payload{1U, 2U, 3U, 4U, 5U};
    ASSERT_EQ(dcd.complete_out_transfer(k_out, payload), error::ok);
    EXPECT_EQ(deliver().result, outcome::data_received);
    ASSERT_EQ(pipe.received().size(), 5U);
    EXPECT_EQ(pipe.received()[4], 5U);
}

TEST_F(control_pipe_test, write_short_data_stage_stalls)
{
    // §9.3.5 (p.249): on an output request wLength is the exact amount the host sends.
    ASSERT_EQ(pipe.start_write(5U), error::ok);
    const std::array<uint8_t, 3> payload{1U, 2U, 3U};
    ASSERT_EQ(dcd.complete_out_transfer(k_out, payload), error::ok);
    EXPECT_EQ(deliver().result, outcome::aborted);
    EXPECT_EQ(pipe.current_stage(), stage::stalled);
    EXPECT_TRUE(dcd.is_stalled(k_out));
}

TEST_F(control_pipe_test, write_larger_than_buffer_is_refused)
{
    EXPECT_EQ(pipe.start_write(129U), error::no_buffer);
    EXPECT_FALSE(dcd.has_pending(k_out));
}

TEST_F(control_pipe_test, write_data_failure_stalls)
{
    ASSERT_EQ(pipe.start_write(4U), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_out, 0U, transfer_status::stalled), error::ok);
    EXPECT_EQ(deliver().result, outcome::aborted);
    EXPECT_EQ(pipe.current_stage(), stage::stalled);
}

TEST_F(control_pipe_test, write_submit_failure_is_returned)
{
    dcd.fail_next(dcd_method::submit_transfer, error::io_error);
    EXPECT_EQ(pipe.start_write(4U), error::io_error);
    EXPECT_FALSE(pipe.out_pending());
}

// ── status IN ────────────────────────────────────────────────

TEST_F(control_pipe_test, status_in_sends_zlp_and_completes)
{
    // §8.5.3.1 Table 8-7 (p.227): a zero-length data packet reports success.
    ASSERT_EQ(pipe.start_status_in(), error::ok);
    EXPECT_EQ(pipe.current_stage(), stage::status_in);
    EXPECT_TRUE(dcd.has_pending(k_in));
    EXPECT_TRUE(dcd.pending_buffer(k_in).empty());
    ASSERT_EQ(dcd.complete_transfer(k_in, 0U), error::ok);
    EXPECT_EQ(deliver().result, outcome::completed);
    EXPECT_EQ(pipe.current_stage(), stage::idle);
}

TEST_F(control_pipe_test, status_in_cancel_aborts)
{
    ASSERT_EQ(pipe.start_status_in(), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_in, 0U, transfer_status::cancelled), error::ok);
    EXPECT_EQ(deliver().result, outcome::aborted);
    EXPECT_EQ(pipe.current_stage(), stage::idle);
}

TEST_F(control_pipe_test, status_in_failure_stalls)
{
    ASSERT_EQ(pipe.start_status_in(), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_in, 0U, transfer_status::failed), error::ok);
    EXPECT_EQ(deliver().result, outcome::aborted);
    EXPECT_EQ(pipe.current_stage(), stage::stalled);
}

TEST_F(control_pipe_test, status_in_while_in_still_owned_is_busy)
{
    ASSERT_EQ(pipe.start_read(18U, 64U, 64U), error::ok);
    pipe.abort();
    EXPECT_EQ(pipe.start_status_in(), error::busy);
    EXPECT_EQ(pipe.start_read(1U, 1U, 64U), error::busy);
}

TEST_F(control_pipe_test, write_while_out_still_owned_is_busy)
{
    ASSERT_EQ(pipe.start_read(18U, 64U, 64U), error::ok);
    pipe.abort();
    EXPECT_EQ(pipe.start_write(1U), error::busy);
}

// ── stall and abort (§8.5.3.4, §5.5.5) ──────────────────────

TEST_F(control_pipe_test, stall_halts_both_directions)
{
    EXPECT_EQ(pipe.stall(), error::ok);
    EXPECT_EQ(pipe.current_stage(), stage::stalled);
    EXPECT_TRUE(dcd.is_stalled(k_in));
    EXPECT_TRUE(dcd.is_stalled(k_out));
}

TEST_F(control_pipe_test, stall_reports_controller_error)
{
    dcd.fail_next(dcd_method::stall_endpoint, error::io_error);
    EXPECT_EQ(pipe.stall(), error::io_error);
    EXPECT_EQ(pipe.current_stage(), stage::stalled);
    EXPECT_TRUE(dcd.is_stalled(k_out));
}

TEST_F(control_pipe_test, abort_returns_to_idle_and_tracks_stale_completions)
{
    // §5.5.5 (p.43): a new SETUP aborts the current transfer.
    ASSERT_EQ(pipe.start_read(18U, 64U, 64U), error::ok);
    pipe.abort();
    EXPECT_EQ(pipe.current_stage(), stage::idle);
    ASSERT_EQ(dcd.complete_transfer(k_in, 0U, transfer_status::cancelled), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_out, 0U, transfer_status::cancelled), error::ok);
    EXPECT_EQ(deliver().result, outcome::none);
    EXPECT_EQ(deliver().result, outcome::none);
    EXPECT_FALSE(pipe.in_pending());
    EXPECT_FALSE(pipe.out_pending());
    EXPECT_EQ(pipe.current_stage(), stage::idle);
}

TEST_F(control_pipe_test, completions_while_stalled_are_ignored)
{
    ASSERT_EQ(pipe.start_read(18U, 64U, 64U), error::ok);
    ASSERT_EQ(pipe.stall(), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_in, 18U), error::ok);
    EXPECT_EQ(deliver().result, outcome::none);
    EXPECT_EQ(pipe.current_stage(), stage::stalled);
}

TEST_F(control_pipe_test, unsolicited_and_foreign_completions_are_ignored)
{
    dcd_event event{};
    event.type = dcd_event_type::transfer_complete;
    event.endpoint = k_in;
    EXPECT_EQ(pipe.on_transfer_complete(event).result, outcome::none);
    event.endpoint = endpoint_address{0x81U};
    EXPECT_EQ(pipe.on_transfer_complete(event).result, outcome::none);
    event.type = dcd_event_type::sof;
    event.endpoint = k_in;
    EXPECT_EQ(pipe.on_transfer_complete(event).result, outcome::none);
    EXPECT_EQ(pipe.current_stage(), stage::idle);
}

} // namespace
