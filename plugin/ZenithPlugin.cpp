// The Zenith plug-in, still without the real panel. It publishes the host parameters of
// zenith/app/HostParams.hpp and, once the user connects it, carries them to the Summit
// and the Summit's panel moves back through a SummitSession (zenith/app/HostBridge.hpp).
//
// Safety rules of this file:
//   - A new or reloaded instance is never connected. Connecting is a click by the user,
//     with the port, the mode and the channels in view. Saved songs restore those
//     settings and the parameter values, and send nothing. Loading a state into a
//     connected instance disconnects it.
//   - Connecting sends nothing either; only a later change of a parameter is sent.
//   - The host may load a state on any thread. The connection settings therefore live
//     behind a mutex and not in JUCE's state tree, which this file never touches
//     directly, and each load is counted so the message thread can react to it.
//   - No MIDI is touched on the audio thread. A parameter change stores a number; a
//     timer on the message thread does the rest.
#include <zenith/app/HostBridge.hpp>

#include <taureon/transports/winmm/WinmmTransport.hpp>

#include <juce_audio_utils/juce_audio_utils.h>

#include <chrono>
#include <cmath>
#include <mutex>
#include <optional>

namespace {

namespace midi = taureon::midi;
using namespace zenith;

juce::AudioProcessorValueTreeState::ParameterLayout layout() {
    juce::AudioProcessorValueTreeState::ParameterLayout result;
    for (const auto& param : app::host_params()) {
        const auto& spec = summit::spec(param.param);
        result.add(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{param.id, 1}, param.name, static_cast<int>(spec.min),
            static_cast<int>(spec.max), static_cast<int>(spec.min)));
    }
    return result;
}

summit::SummitSession::Clock steady_clock() {
    const auto start = std::chrono::steady_clock::now();
    return [start] {
        return std::chrono::duration_cast<summit::Nanos>(std::chrono::steady_clock::now() - start);
    };
}

// What the user chooses before connecting. Channels are 1-16, as the Summit shows them.
struct Connection {
    juce::String port;
    bool multi{};
    int global{1};
    int part_a{2};
    int part_b{3};
};

constexpr const char* state_type = "ZENITH_SPIKE";

Connection connection_from(const juce::ValueTree& tree) {
    Connection result;
    result.port = tree.getProperty("port", "").toString();
    result.multi = tree.getProperty("mode", "single").toString() == "multi";
    result.global = juce::jlimit(1, 16, static_cast<int>(tree.getProperty("global", 1)));
    result.part_a = juce::jlimit(1, 16, static_cast<int>(tree.getProperty("partA", 2)));
    result.part_b = juce::jlimit(1, 16, static_cast<int>(tree.getProperty("partB", 3)));
    return result;
}

class ZenithProcessor final : public juce::AudioProcessor,
                              private juce::AudioProcessorValueTreeState::Listener,
                              private juce::Timer {
public:
    ZenithProcessor()
        : AudioProcessor(
              BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
          state_(*this, nullptr, state_type, layout()),
          session_(transport_, summit::SessionConfig{}, steady_clock()), bridge_(session_) {
        for (const auto& param : bridge_.params()) state_.addParameterListener(param.id, this);
        startTimerHz(30);
    }
    ~ZenithProcessor() override {
        stopTimer();
        for (const auto& param : bridge_.params()) state_.removeParameterListener(param.id, this);
        disconnect();
    }

    // --- connection, message thread only -------------------------------------------
    [[nodiscard]] juce::StringArray port_names() {
        juce::StringArray inputs, both;
        const auto endpoints = transport_.enumerate();
        if (!endpoints) return both;
        for (const auto& endpoint : endpoints.value()) {
            if (endpoint.identity.direction == midi::MidiDirection::input) {
                inputs.add(endpoint.display_name);
            }
        }
        for (const auto& endpoint : endpoints.value()) {
            if (endpoint.identity.direction != midi::MidiDirection::input &&
                inputs.contains(juce::String(endpoint.display_name))) {
                both.addIfNotAlreadyThere(endpoint.display_name);
            }
        }
        return both;
    }
    [[nodiscard]] Connection connection() const {
        std::scoped_lock lock(settings_mutex_);
        return settings_;
    }
    void set_connection(const Connection& value) {
        if (connected_) return;
        std::scoped_lock lock(settings_mutex_);
        settings_ = value;
    }
    // Changes with every loaded state: an open editor then shows the loaded settings.
    [[nodiscard]] std::uint32_t settings_version() const noexcept { return loads_.load(); }
    [[nodiscard]] bool connected() const noexcept { return connected_; }
    [[nodiscard]] juce::String status() const { return status_; }

    void connect() {
        if (connected_) return;
        const auto loads = loads_.load(); // a state loaded from here on ends the connection
        const auto chosen = connection();
        const auto fail = [this](const juce::String& why) { status_ = "Not connected: " + why; };
        if (chosen.port.isEmpty()) return fail("no port chosen");
        const auto endpoints = transport_.enumerate();
        if (!endpoints) return fail(endpoints.error().message);
        std::optional<midi::MidiRouteIdentity> input, output;
        for (const auto& endpoint : endpoints.value()) {
            if (chosen.port != juce::String(endpoint.display_name)) continue;
            auto& slot = endpoint.identity.direction == midi::MidiDirection::input ? input : output;
            if (slot) return fail("more than one port has this name");
            slot = endpoint.identity;
        }
        if (!input || !output) return fail("the port is not there");

        session_.set_mode(chosen.multi ? summit::Mode::multi : summit::Mode::single);
        const auto channels =
            session_.set_channels({static_cast<std::uint8_t>(chosen.global - 1),
                                   static_cast<std::uint8_t>(chosen.part_a - 1),
                                   static_cast<std::uint8_t>(chosen.part_b - 1)});
        if (!channels) return fail(channels.error().message);
        if (chosen.multi && chosen.part_a == chosen.part_b) {
            return fail("Part A and Part B need different channels");
        }
        // Nothing seen on an earlier connection describes this one: values, half-received
        // sequences and expected echoes go, even when mode and channels are unchanged.
        session_.reset();
        // A failed open or a lost port leaves the transport in a state only close() ends.
        if (transport_.state() != midi::TransportState::closed) {
            static_cast<void>(transport_.close());
        }
        midi::MidiConnectionRequest request;
        request.receive_route = input;
        request.transmit_route = output;
        const auto opened = transport_.open(request);
        if (!opened) {
            static_cast<void>(transport_.close()); // so the next attempt can open again
            return fail(opened.error().message);
        }

        adopt_all(); // what the host holds now is not sent
        connected_ = true;
        connected_load_ = loads;
        sent_ = failed_ = received_ = problems_ = 0;
        update_status();
        // Not when a state was loaded meanwhile: the timer then ends this connection.
        if (loads_.load() == loads) bridge_.set_enabled(true);
    }
    void disconnect(const juce::String& why = {}) {
        if (!connected_) return;
        bridge_.set_enabled(false);
        const auto closed = transport_.close();
        connected_ = false;
        status_ = why.isEmpty() ? juce::String("Not connected") : "Not connected: " + why;
        if (!closed) status_ += " (closing the port failed: " + juce::String(closed.error().message) + ")";
    }

    // --- AudioProcessor ------------------------------------------------------------
    const juce::String getName() const override { return JucePlugin_Name; }
    void prepareToPlay(double, int) override {}
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override {
        return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
    }
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi_events) override {
        buffer.clear(); // the Summit's audio does not pass through the plug-in
        midi_events.clear();
    }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destination) override {
        auto tree = state_.copyState(); // a copy of its own, taken under JUCE's lock
        const auto chosen = connection();
        tree.setProperty("port", chosen.port, nullptr);
        tree.setProperty("mode", chosen.multi ? "multi" : "single", nullptr);
        tree.setProperty("global", chosen.global, nullptr);
        tree.setProperty("partA", chosen.part_a, nullptr);
        tree.setProperty("partB", chosen.part_b, nullptr);
        if (const auto xml = tree.createXml()) copyXmlToBinary(*xml, destination);
    }
    void setStateInformation(const void* data, int size) override {
        const auto xml = getXmlFromBinary(data, size);
        if (xml == nullptr || !xml->hasTagName(state_type)) return;
        const auto tree = juce::ValueTree::fromXml(*xml);
        // A loaded state replaces port, mode and channels, so an open connection no
        // longer matches what the settings show. Stop sending at once; this may be any
        // thread, so the port itself is closed by the timer on the message thread.
        bridge_.set_enabled(false);
        loads_.fetch_add(1);
        {
            std::scoped_lock lock(settings_mutex_);
            settings_ = connection_from(tree);
        }
        // Loaded values belong to the song, not to the Summit: mark them before and
        // after, because the host may deliver its notifications now or later.
        loading_.fetch_add(1);
        state_.replaceState(tree);
        adopt_all();
        loading_.fetch_sub(1);
    }

private:
    void parameterChanged(const juce::String& id, float value) override {
        const auto& params = bridge_.params();
        for (std::size_t index = 0; index < params.size(); ++index) {
            if (id != juce::StringRef(params[index].id.c_str())) continue;
            const auto rounded = static_cast<std::uint16_t>(std::lround(value));
            if (loading_.load() != 0) {
                bridge_.adopt(index, rounded);
            } else {
                bridge_.host_changed(index, rounded);
            }
            return;
        }
    }
    void adopt_all() {
        const auto& params = bridge_.params();
        for (std::size_t index = 0; index < params.size(); ++index) {
            if (const auto* raw = state_.getRawParameterValue(params[index].id)) {
                bridge_.adopt(index, static_cast<std::uint16_t>(std::lround(raw->load())));
            }
        }
    }
    void timerCallback() override {
        const auto loads = loads_.load();
        if (connected_ && loads != connected_load_) disconnect("a saved state was loaded");
        if (connected_ && transport_.state() != midi::TransportState::open) {
            disconnect("the connection to the port was lost");
        }
        const auto result = bridge_.pump();
        const auto& params = bridge_.params();
        for (const auto& update : result.to_host) {
            if (loads_.load() != loads) break; // a state loaded meanwhile keeps its values
            if (auto* param = state_.getParameter(params[update.index].id)) {
                param->beginChangeGesture();
                param->setValueNotifyingHost(
                    param->convertTo0to1(static_cast<float>(update.value)));
                param->endChangeGesture();
            }
        }
        if (!connected_) return;
        sent_ += result.sent;
        failed_ += result.failed;
        received_ += result.to_host.size();
        problems_ += result.problems;
        update_status();
    }
    void update_status() {
        status_ = "Connected to " + connection().port + ": " + juce::String(sent_) +
                  " sent, " + juce::String(received_) + " from the Summit" +
                  (failed_ != 0 ? ", " + juce::String(failed_) + " failed" : juce::String()) +
                  (problems_ != 0 ? ", " + juce::String(problems_) + " input problems"
                                  : juce::String());
    }

    juce::AudioProcessorValueTreeState state_;
    midi::winmm::WinmmTransport transport_;
    summit::SummitSession session_;
    app::HostBridge bridge_;
    mutable std::mutex settings_mutex_;
    Connection settings_;
    std::atomic<int> loading_{0};           // state loads in progress
    std::atomic<std::uint32_t> loads_{0};   // state loads so far
    std::uint32_t connected_load_{};        // loads_ when the connection was made
    bool connected_{};
    std::size_t sent_{}, failed_{}, received_{}, problems_{};
    juce::String status_{"Not connected"};
};

// Connection controls above JUCE's generic parameter list.
class ZenithEditor final : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit ZenithEditor(ZenithProcessor& processor)
        : AudioProcessorEditor(processor), processor_(processor), params_(processor) {
        port_.setTextWhenNothingSelected("MIDI port");
        mode_.addItemList({"Single", "Multi"}, 1);
        const auto channel = [this](juce::ComboBox& box, juce::Label& label,
                                    const juce::String& text) {
            for (int number = 1; number <= 16; ++number) box.addItem(juce::String(number), number);
            label.setText(text, juce::dontSendNotification);
            label.setJustificationType(juce::Justification::centredRight);
            addAndMakeVisible(label);
            addAndMakeVisible(box);
            box.onChange = [this] { store(); };
        };
        channel(global_, global_label_, "Global");
        channel(part_a_, part_a_label_, "Part A");
        channel(part_b_, part_b_label_, "Part B");
        show_settings();
        port_.onChange = [this] { store(); };
        mode_.onChange = [this] { store(); };
        connect_.onClick = [this] {
            if (processor_.connected()) {
                processor_.disconnect();
            } else if (shown_version_ != processor_.settings_version()) {
                show_settings(); // a state was loaded: show it first, connect on the next click
            } else {
                store();
                processor_.connect();
            }
            refresh();
        };
        for (juce::Component* component :
             std::initializer_list<juce::Component*>{&port_, &mode_, &connect_, &status_, &params_}) {
            addAndMakeVisible(component);
        }
        setSize(juce::jmax(520, params_.getWidth()), header_height + params_.getHeight());
        refresh();
        startTimerHz(4);
    }

    void paint(juce::Graphics& graphics) override {
        graphics.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId));
    }
    void resized() override {
        auto area = getLocalBounds();
        auto header = area.removeFromTop(header_height).reduced(8, 6);
        auto first = header.removeFromTop(26);
        connect_.setBounds(first.removeFromRight(110));
        first.removeFromRight(8);
        mode_.setBounds(first.removeFromRight(90));
        first.removeFromRight(8);
        port_.setBounds(first);
        header.removeFromTop(6);
        auto second = header.removeFromTop(24);
        for (auto [label, box] : {std::pair{&global_label_, &global_},
                                  std::pair{&part_a_label_, &part_a_},
                                  std::pair{&part_b_label_, &part_b_}}) {
            label->setBounds(second.removeFromLeft(58));
            box->setBounds(second.removeFromLeft(62));
            second.removeFromLeft(8);
        }
        header.removeFromTop(4);
        status_.setBounds(header);
        params_.setBounds(area);
    }

private:
    static constexpr int header_height = 100;

    void store() {
        Connection chosen;
        chosen.port = port_.getText();
        chosen.multi = mode_.getSelectedId() == 2;
        chosen.global = global_.getSelectedId();
        chosen.part_a = part_a_.getSelectedId();
        chosen.part_b = part_b_.getSelectedId();
        processor_.set_connection(chosen);
    }
    // Fills the controls from the processor's settings, as after a loaded state.
    void show_settings() {
        shown_version_ = processor_.settings_version();
        const auto chosen = processor_.connection();
        auto ports = processor_.port_names();
        if (chosen.port.isNotEmpty()) ports.addIfNotAlreadyThere(chosen.port);
        port_.clear(juce::dontSendNotification);
        port_.addItemList(ports, 1);
        port_.setSelectedId(ports.indexOf(chosen.port) + 1, juce::dontSendNotification);
        mode_.setSelectedId(chosen.multi ? 2 : 1, juce::dontSendNotification);
        global_.setSelectedId(chosen.global, juce::dontSendNotification);
        part_a_.setSelectedId(chosen.part_a, juce::dontSendNotification);
        part_b_.setSelectedId(chosen.part_b, juce::dontSendNotification);
    }
    void refresh() {
        if (shown_version_ != processor_.settings_version()) show_settings();
        const bool connected = processor_.connected();
        connect_.setButtonText(connected ? "Disconnect" : "Connect");
        for (auto* box : {&port_, &mode_, &global_, &part_a_, &part_b_}) box->setEnabled(!connected);
        status_.setText(processor_.status(), juce::dontSendNotification);
    }
    void timerCallback() override { refresh(); }

    ZenithProcessor& processor_;
    std::uint32_t shown_version_{};
    juce::ComboBox port_, mode_, global_, part_a_, part_b_;
    juce::Label global_label_, part_a_label_, part_b_label_, status_;
    juce::TextButton connect_;
    juce::GenericAudioProcessorEditor params_;
};

juce::AudioProcessorEditor* ZenithProcessor::createEditor() { return new ZenithEditor(*this); }

} // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ZenithProcessor(); }
