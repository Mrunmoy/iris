// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file timer_scheduler.hpp
/// @brief Bounded, allocation-free, wraparound-safe timer scheduler.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/core/time.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace iris::core
{

/// @brief Non-allocating timer callback signature.
using timer_callback = void (*)(void* context, timestamp_us now_us) noexcept;

/// @brief Generational handle identifying a scheduled timer.
struct timer_handle
{
    uint16_t slot{0};       ///< Internal slot index.
    uint16_t generation{0}; ///< Non-zero generation counter (0 denotes invalid).

    /// @brief Test whether this handle is non-empty; does not check whether it is stale.
    /// @return Whether the generation is nonzero.
    [[nodiscard]] constexpr bool valid() const noexcept
    {
        return generation != 0U;
    }
};

/// @brief Compare two monotonic timestamps safely across wraparound.
/// @param now Current timestamp.
/// @param deadline Target timestamp.
/// @note Times must differ by less than half the uint64_t range; equality is reached.
/// @return True if @p now is at or after @p deadline.
[[nodiscard]] constexpr bool time_reached(const timestamp_us now,
                                          const timestamp_us deadline) noexcept
{
    return (now - deadline) < (uint64_t{1} << 63U);
}

/// @brief Abstract timer scheduling interface for protocol modules.
class timer_service
{
public:
    /// @brief Schedule a one-shot timer firing at @p now_us + @p delay_us.
    /// @param now_us Current timestamp.
    /// @param delay_us Microsecond delay, less than half the timestamp range.
    /// @param cb Non-null callback.
    /// @param context Caller-owned state that outlives the timer.
    /// @return Handle, invalid_argument for invalid inputs, or timer_full.
    [[nodiscard]] virtual result<timer_handle> schedule_once(timestamp_us now_us,
                                                             duration_us delay_us,
                                                             timer_callback cb,
                                                             void* context) noexcept = 0;

    /// @brief Schedule a repeating timer firing every @p interval_us (must be > 0).
    /// @param now_us Current timestamp.
    /// @param interval_us Microsecond interval, less than half the timestamp range.
    /// @param cb Non-null callback.
    /// @param context Caller-owned state that outlives the timer.
    /// @return Handle, invalid_argument for invalid inputs, or timer_full.
    [[nodiscard]] virtual result<timer_handle> schedule_periodic(timestamp_us now_us,
                                                                 duration_us interval_us,
                                                                 timer_callback cb,
                                                                 void* context) noexcept = 0;

    /// @brief Cancel an active timer.
    /// @param handle Timer to cancel.
    /// @return @ref error::ok if cancelled, or @ref error::not_found if stale/inactive.
    [[nodiscard]] virtual error cancel(timer_handle handle) noexcept = 0;

protected:
    /// @brief Destroy through the concrete owner only.
    ~timer_service() noexcept = default;
};

/// @brief Statically allocated timer scheduler with bounded O(MaxTimers squared) service step.
/// @tparam MaxTimers Compile-time maximum concurrent timers.
/// @note Callback contexts must outlive their timers. Single-context use only.
/// Handles may alias after 65535 reuses of a slot; discard cancelled or expired handles.
/// @note Single-context use; callers must serialize concurrent access.
template <size_t MaxTimers = 32U>
class timer_scheduler final : public timer_service
{
public:
    static_assert(MaxTimers > 0U, "MaxTimers must be non-zero");
    static_assert(MaxTimers <= 0xFFFFU, "MaxTimers must fit in uint16_t");

    /// @brief Compile-time k_max_timers bound.
    static constexpr size_t k_max_timers = MaxTimers;

    // ── construction ─────────────────────────────────────────

    /// @brief Construct an empty timer scheduler.
    timer_scheduler() noexcept = default;

    /// @brief Disabled to preserve object identity and ownership.
    timer_scheduler(const timer_scheduler&) = delete;
    /// @brief Disabled to preserve object identity and ownership.
    timer_scheduler& operator=(const timer_scheduler&) = delete;
    /// @brief Disabled to preserve object identity and ownership.
    timer_scheduler(timer_scheduler&&) = delete;
    /// @brief Disabled to preserve object identity and ownership.
    timer_scheduler& operator=(timer_scheduler&&) = delete;

    // ── observers ────────────────────────────────────────────

    /// @brief Number of currently active timers.
    /// @return Active slot count.
    [[nodiscard]] size_t active_count() const noexcept
    {
        return m_active_count;
    }

    /// @brief Maximum concurrent timers supported.
    /// @return Compile-time timer capacity.
    [[nodiscard]] static constexpr size_t capacity() noexcept
    {
        return k_max_timers;
    }

    // ── scheduling ───────────────────────────────────────────

    /// @brief Schedule one callback; delay must be less than half the timestamp range.
    /// @param now_us Current timestamp.
    /// @param delay_us Delay in microseconds (zero is allowed).
    /// @param cb Non-null callback.
    /// @param context Caller-owned callback state.
    /// @return Handle, invalid_argument for invalid inputs, or timer_full.
    [[nodiscard]] result<timer_handle> schedule_once(const timestamp_us now_us,
                                                     const duration_us delay_us,
                                                     const timer_callback cb,
                                                     void* const context) noexcept override
    {
        if (cb == nullptr || delay_us >= (uint64_t{1} << 63U))
        {
            return error::invalid_argument;
        }
        return allocate_slot(now_us + static_cast<timestamp_us>(delay_us), 0U, cb, context);
    }

    /// @brief Schedule a periodic callback with a nonzero interval below half the time range.
    /// @param now_us Current timestamp.
    /// @param interval_us Interval in microseconds.
    /// @param cb Non-null callback.
    /// @param context Caller-owned callback state.
    /// @return Handle, invalid_argument for invalid inputs, or timer_full.
    [[nodiscard]] result<timer_handle> schedule_periodic(const timestamp_us now_us,
                                                         const duration_us interval_us,
                                                         const timer_callback cb,
                                                         void* const context) noexcept override
    {
        if (cb == nullptr || interval_us == 0U || interval_us >= (uint64_t{1} << 63U))
        {
            return error::invalid_argument;
        }
        return allocate_slot(now_us + static_cast<timestamp_us>(interval_us), interval_us, cb,
                             context);
    }

    /// @brief Cancel an active timer.
    /// @param handle Handle returned by scheduling.
    /// @return ok or not_found for an invalid, expired, or stale handle.
    [[nodiscard]] error cancel(const timer_handle handle) noexcept override
    {
        if (!handle.valid() || handle.slot >= k_max_timers)
        {
            return error::not_found;
        }
        timer_slot& slot = m_slots[handle.slot];
        if (!slot.active || slot.generation != handle.generation)
        {
            return error::not_found;
        }
        deactivate(slot);
        return error::ok;
    }

    // ── execution ────────────────────────────────────────────

    /// @brief Fire all timers whose deadline has been reached at @p now_us.
    /// @param now_us Current monotonic time in microseconds.
    /// @return Number of timer callbacks invoked.
    /// @note Callbacks may schedule or cancel timers. New timers wait until the next service.
    /// Due timers fire oldest deadline first; ties use ascending slot index.
    /// Periodic timers coalesce missed periods and restart their interval at now_us.
    /// Recursive service returns zero. Call at least once per half timestamp range.
    [[nodiscard]] size_t service(const timestamp_us now_us) noexcept
    {
        if (m_servicing)
        {
            return 0U;
        }
        m_servicing = true;
        std::array<timer_handle, k_max_timers> due{};
        size_t count = 0U;
        for (size_t i = 0U; i < k_max_timers; ++i)
        {
            const timer_slot& slot = m_slots[i];
            if (!slot.active || !time_reached(now_us, slot.deadline_us))
            {
                continue;
            }
            size_t position = count;
            while (position > 0U && (now_us - m_slots[due[position - 1U].slot].deadline_us) <
                                        (now_us - slot.deadline_us))
            {
                due[position] = due[position - 1U];
                --position;
            }
            due[position] = timer_handle{static_cast<uint16_t>(i), slot.generation};
            ++count;
        }

        size_t fired = 0U;
        for (size_t i = 0U; i < count; ++i)
        {
            const timer_handle handle = due[i];
            timer_slot& slot = m_slots[handle.slot];
            if (!slot.active || slot.generation != handle.generation)
            {
                continue;
            }
            const timer_callback cb = slot.callback;
            void* const ctx = slot.context;
            if (slot.interval_us > 0U)
            {
                slot.deadline_us = now_us + slot.interval_us;
            }
            else
            {
                deactivate(slot);
            }
            cb(ctx, now_us);
            ++fired;
        }
        m_servicing = false;
        return fired;
    }

private:
    struct timer_slot
    {
        timestamp_us deadline_us{0};
        duration_us interval_us{0};
        timer_callback callback{nullptr};
        void* context{nullptr};
        uint16_t generation{0};
        bool active{false};
    };

    [[nodiscard]] result<timer_handle> allocate_slot(const timestamp_us deadline_us,
                                                     const duration_us interval_us,
                                                     const timer_callback cb,
                                                     void* const context) noexcept
    {
        for (size_t i = 0U; i < k_max_timers; ++i)
        {
            if (!m_slots[i].active)
            {
                timer_slot& slot = m_slots[i];
                ++slot.generation;
                if (slot.generation == 0U)
                {
                    slot.generation = 1U;
                }
                slot.deadline_us = deadline_us;
                slot.interval_us = interval_us;
                slot.callback = cb;
                slot.context = context;
                slot.active = true;
                ++m_active_count;
                return timer_handle{static_cast<uint16_t>(i), slot.generation};
            }
        }
        return error::timer_full;
    }

    void deactivate(timer_slot& slot) noexcept
    {
        slot.active = false;
        slot.callback = nullptr;
        slot.context = nullptr;
        --m_active_count;
    }

    std::array<timer_slot, k_max_timers> m_slots{};
    size_t m_active_count{0};
    bool m_servicing{false};
};

} // namespace iris::core
