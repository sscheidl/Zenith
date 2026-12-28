#pragma once

#include <taureon/transports/IMidiTransport.hpp>

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <vector>

// A transport with no device behind it, following the pattern of the engine's own
// FakeMidiTransport (which is a private test seam of the engine and not part of the
// installed package): sends are recorded, received messages are injected by the test,
// and with loopback on a send comes straight back to the message handler, from inside
// send(), exactly as the engine's fake does.
namespace zenith::test {

class FakeTransport final : public taureon::midi::IMidiTransport {
public:
    using Bytes = std::vector<std::uint8_t>;

    taureon::midi::MidiBackend backend() const noexcept override {
        return taureon::midi::MidiBackend::external;
    }
    taureon::midi::MidiTransportCapabilities capabilities() const noexcept override {
        return {true, true, false, true, false, false};
    }
    taureon::midi::MidiTransportDiagnostics diagnostics() const noexcept override {
        taureon::midi::MidiTransportDiagnostics result;
        std::scoped_lock lock(mutex_);
        result.transmitted_messages = sent_.size();
        return result;
    }
    taureon::midi::TransportState state() const noexcept override {
        std::scoped_lock lock(mutex_);
        return open_ ? taureon::midi::TransportState::open : taureon::midi::TransportState::closed;
    }
    taureon::midi::Result<std::vector<taureon::midi::MidiEndpointDescriptor>> enumerate() override {
        return taureon::midi::Result<std::vector<taureon::midi::MidiEndpointDescriptor>>::success({});
    }
    taureon::midi::Result<void> open(const taureon::midi::MidiConnectionRequest&) override {
        std::scoped_lock lock(mutex_);
        open_ = true;
        return taureon::midi::Result<void>::success();
    }
    taureon::midi::Result<void> close() override {
        std::scoped_lock lock(mutex_);
        open_ = false;
        return taureon::midi::Result<void>::success();
    }
    taureon::midi::Result<void> send(const taureon::midi::NativeMidiMessage& message) override {
        taureon::midi::MidiMessageHandler handler;
        std::function<void()> during_send;
        {
            std::scoped_lock lock(mutex_);
            if (!open_) {
                return taureon::midi::Result<void>::failure(
                    {taureon::midi::MidiErrorCode::invalid_state, "transport is not open", {},
                     std::nullopt});
            }
            if (fail_at_ && *fail_at_ == send_attempts_++) {
                return taureon::midi::Result<void>::failure(
                    {taureon::midi::MidiErrorCode::io_error, "injected send failure", {},
                     std::nullopt});
            }
            const auto* midi1 = std::get_if<taureon::midi::Midi1NativeMessage>(&message.data);
            sent_.push_back(midi1 != nullptr ? midi1->bytes : Bytes{});
            if (loopback_) handler = message_handler_;
            during_send = during_send_;
        }
        if (handler) handler(message);
        if (during_send) during_send();
        return taureon::midi::Result<void>::success();
    }
    void set_message_handler(taureon::midi::MidiMessageHandler handler) override {
        std::scoped_lock lock(mutex_);
        message_handler_ = std::move(handler);
    }
    void set_stream_event_handler(taureon::midi::MidiStreamEventHandler handler) override {
        std::scoped_lock lock(mutex_);
        stream_handler_ = std::move(handler);
    }
    void set_endpoint_change_handler(taureon::midi::EndpointChangeHandler) override {}

    // Test controls.
    void set_loopback(const bool enabled) {
        std::scoped_lock lock(mutex_);
        loopback_ = enabled;
    }
    // Runs inside every send(), after the message is recorded and before send() returns.
    void set_during_send(std::function<void()> action) {
        std::scoped_lock lock(mutex_);
        during_send_ = std::move(action);
    }
    // The n-th send attempt from now (0 = the next one) fails.
    void fail_send_at(const std::uint64_t attempt) {
        std::scoped_lock lock(mutex_);
        send_attempts_ = 0;
        fail_at_ = attempt;
    }
    void receive(Bytes bytes) {
        taureon::midi::NativeMidiMessage message;
        message.backend = backend();
        message.data = taureon::midi::Midi1NativeMessage{std::move(bytes)};
        taureon::midi::MidiMessageHandler handler;
        taureon::midi::MidiStreamEventHandler stream;
        std::uint64_t sequence{};
        {
            std::scoped_lock lock(mutex_);
            handler = message_handler_;
            stream = stream_handler_;
            sequence = next_sequence_++;
        }
        if (stream) stream({sequence, message});
        if (handler) handler(message);
    }
    void receive_all(std::initializer_list<Bytes> messages) {
        for (const auto& bytes : messages) receive(bytes);
    }
    void receive_data_loss() {
        taureon::midi::MidiStreamEventHandler stream;
        std::uint64_t sequence{};
        {
            std::scoped_lock lock(mutex_);
            stream = stream_handler_;
            sequence = next_sequence_++;
        }
        taureon::midi::MidiDataLossEvent loss;
        loss.backend = backend();
        loss.reason = taureon::midi::MidiDataLossReason::queue_overflow;
        loss.detail = "injected loss";
        if (stream) stream({sequence, loss});
    }
    std::vector<Bytes> sent() const {
        std::scoped_lock lock(mutex_);
        return sent_;
    }
    void clear_sent() {
        std::scoped_lock lock(mutex_);
        sent_.clear();
    }
    bool has_handlers() const {
        std::scoped_lock lock(mutex_);
        return message_handler_ || stream_handler_;
    }

private:
    mutable std::mutex mutex_;
    bool open_{};
    bool loopback_{};
    std::function<void()> during_send_;
    std::optional<std::uint64_t> fail_at_;
    std::uint64_t send_attempts_{};
    std::uint64_t next_sequence_{};
    std::vector<Bytes> sent_;
    taureon::midi::MidiMessageHandler message_handler_;
    taureon::midi::MidiStreamEventHandler stream_handler_;
};

} // namespace zenith::test
