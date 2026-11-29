// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file event_bus.hpp
/// @brief Bounded, allocation-free, non-recursive event bus for iris.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/core/ring_buffer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace iris::core
{

/// @brief Abstract observer interface for receiving stack events without heap allocation.
/// @tparam Event Caller-defined event payload.
/// @note Single-context use; callers must serialize concurrent access.
template <typename Event>
class event_observer
{
public:
    /// @brief Handle a dispatched event.
    /// @param event Dispatched event payload.
    /// @note Executed synchronously in the stack's service context. Must not block.
    /// @note For variant payloads under @c -fno-exceptions, inspect using @c std::get_if or
    ///       @c std::holds_alternative rather than @c std::get.
    virtual void on_event(const Event& event) noexcept = 0;

protected:
    /// @brief Destroy through the concrete owner only.
    ~event_observer() noexcept = default;
};

/// @brief Generational handle identifying a subscription in an @ref event_bus.
struct subscription_handle
{
    uint16_t slot{0};       ///< Subscriber slot index.
    uint16_t generation{0}; ///< Non-zero generation counter (0 denotes invalid).

    /// @brief Test whether this handle is non-empty; does not check whether it is stale.
    /// @return Whether the generation is nonzero.
    [[nodiscard]] constexpr bool valid() const noexcept
    {
        return generation != 0U;
    }
};

/// @brief Abstract publishing interface allowing protocol modules to emit events without
/// knowing the concrete bus capacities.
/// @tparam Event Caller-defined event payload.
template <typename Event>
class event_publisher
{
public:
    /// @brief Enqueue @p event for deferred, non-recursive delivery.
    /// @param event Payload copied into the queue.
    /// @return @ref error::ok or @ref error::queue_full if the event queue is full.
    [[nodiscard]] virtual error publish(const Event& event) noexcept = 0;

protected:
    /// @brief Destroy through the concrete owner only.
    ~event_publisher() noexcept = default;
};

/// @brief Statically allocated, non-recursive publish/subscribe event bus.
/// @tparam Event Payload type with nonthrowing default/copy construction, move assignment,
/// destruction.
/// @tparam MaxSubscribers Maximum concurrent observers.
/// @tparam QueueCapacity Power-of-two capacity of the pending event ring buffer.
/// @note Single-context use. Observers must outlive subscriptions.
/// Handles may alias after 65535 reuses of a slot; discard unsubscribed handles.
template <typename Event, size_t MaxSubscribers = 16U, size_t QueueCapacity = 32U>
class event_bus final : public event_publisher<Event>
{
public:
    static_assert(std::is_nothrow_default_constructible_v<Event> &&
                      std::is_nothrow_copy_constructible_v<Event> &&
                      std::is_nothrow_move_assignable_v<Event> &&
                      std::is_nothrow_destructible_v<Event>,
                  "Event operations must not throw");
    static_assert(MaxSubscribers > 0U, "MaxSubscribers must be non-zero");
    static_assert(MaxSubscribers <= 0xFFFFU, "MaxSubscribers must fit in uint16_t");
    static_assert(QueueCapacity > 0U && (QueueCapacity & (QueueCapacity - 1U)) == 0U,
                  "QueueCapacity must be a non-zero power of two");

    /// @brief Compile-time k_max_subscribers bound.
    static constexpr size_t k_max_subscribers = MaxSubscribers;
    /// @brief Compile-time k_queue_capacity bound.
    static constexpr size_t k_queue_capacity = QueueCapacity;

    // ── construction ─────────────────────────────────────────

    /// @brief Construct an empty event bus.
    event_bus() noexcept = default;

    /// @brief Disabled to preserve object identity and ownership.
    event_bus(const event_bus&) = delete;
    /// @brief Disabled to preserve object identity and ownership.
    event_bus& operator=(const event_bus&) = delete;
    /// @brief Disabled to preserve object identity and ownership.
    event_bus(event_bus&&) = delete;
    /// @brief Disabled to preserve object identity and ownership.
    event_bus& operator=(event_bus&&) = delete;

    // ── observers ────────────────────────────────────────────

    /// @brief Number of queued events waiting for dispatch.
    /// @return Pending event count.
    [[nodiscard]] size_t pending_events() const noexcept
    {
        return m_queue.size();
    }

    /// @brief Number of active subscribers.
    /// @return Registered subscription count.
    [[nodiscard]] size_t subscriber_count() const noexcept
    {
        return m_subscriber_count;
    }

    /// @brief Total number of events dropped due to queue overflow.
    /// @return Drop count modulo the uint32_t range.
    [[nodiscard]] uint32_t dropped_events() const noexcept
    {
        return m_dropped_events;
    }

    // ── subscriptions ────────────────────────────────────────

    /// @brief Register @p observer to receive future dispatched events.
    /// @param observer Must outlive its subscription; duplicate subscriptions are allowed.
    /// @note Delivery examines live slots in ascending order, including callback changes.
    /// @return Subscription handle or @ref error::table_full if full.
    [[nodiscard]] result<subscription_handle> subscribe(event_observer<Event>& observer) noexcept
    {
        for (size_t i = 0U; i < k_max_subscribers; ++i)
        {
            subscriber_slot& slot = m_subscribers[i];
            if (slot.observer == nullptr)
            {
                ++slot.generation;
                if (slot.generation == 0U)
                {
                    slot.generation = 1U;
                }
                slot.observer = &observer;
                ++m_subscriber_count;
                return subscription_handle{static_cast<uint16_t>(i), slot.generation};
            }
        }
        return error::table_full;
    }

    /// @brief Unregister the subscriber identified by @p handle in O(1).
    /// @param handle Subscription to remove.
    /// @return @ref error::ok or @ref error::not_found.
    [[nodiscard]] error unsubscribe(const subscription_handle handle) noexcept
    {
        if (!handle.valid() || handle.slot >= k_max_subscribers)
        {
            return error::not_found;
        }
        subscriber_slot& slot = m_subscribers[handle.slot];
        if (slot.observer == nullptr || slot.generation != handle.generation)
        {
            return error::not_found;
        }
        slot.observer = nullptr;
        --m_subscriber_count;
        return error::ok;
    }

    // ── publishing & dispatching ─────────────────────────────

    /// @brief Queue an event for deferred delivery.
    /// @param event Payload copied into the queue.
    /// @return ok on success or queue_full; increments dropped_events on failure.
    [[nodiscard]] error publish(const Event& event) noexcept override
    {
        const error err = m_queue.push(event);
        if (err != error::ok)
        {
            ++m_dropped_events;
        }
        return err;
    }

    /// @brief Dispatch up to @p max_events queued events without unbounded recursion.
    /// @param max_events Maximum events to deliver in this call (defaults to queue capacity).
    /// @return Number of events dispatched.
    /// @note If called reentrantly during an active dispatch, returns 0 immediately.
    [[nodiscard]] size_t dispatch(const size_t max_events = k_queue_capacity) noexcept
    {
        if (m_dispatching)
        {
            return 0U;
        }
        m_dispatching = true;

        size_t dispatched = 0U;
        Event ev{};
        while (dispatched < max_events && m_queue.pop(ev))
        {
            for (size_t i = 0U; i < k_max_subscribers; ++i)
            {
                event_observer<Event>* obs = m_subscribers[i].observer;
                if (obs != nullptr)
                {
                    obs->on_event(ev);
                }
            }
            ++dispatched;
        }

        m_dispatching = false;
        return dispatched;
    }

private:
    struct subscriber_slot
    {
        event_observer<Event>* observer{nullptr};
        uint16_t generation{0};
    };

    std::array<subscriber_slot, k_max_subscribers> m_subscribers{};
    ring_buffer<Event, k_queue_capacity> m_queue{};
    size_t m_subscriber_count{0};
    uint32_t m_dropped_events{0};
    bool m_dispatching{false};
};

} // namespace iris::core
