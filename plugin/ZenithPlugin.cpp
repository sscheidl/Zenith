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
//   - No MIDI is touched on the audio thread. A parameter change stores a number; a
//     timer on the message thread does the rest.
#include <zenith/app/HostBridge.hpp>

#include <taureon/transports/winmm/WinmmTransport.hpp>

#include <juce_audio_utils/juce_audio_utils.h>

#include <chrono>
#include <cmath>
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

class ZenithProcessor final : public juce::AudioProcessor,
                              private juce::AudioProcessorValueTreeState::Listener,
                              private juce::Timer {
public:
    ZenithProcessor()
        : AudioProcessor(
              BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
          state_(*this, nullptr, "ZENITH_SPIKE", layout()),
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
        const auto& tree = state_.state;
        Connection result;
        result.port = tree.getProperty("port", "").toString();
        result.multi = tree.getProperty("mode", "single").toString() == "multi";
        result.global = juce::jlimit(1, 16, static_cast<int>(tree.getProperty("global", 1)));
        result.part_a = juce::jlimit(1, 16, static_cast<int>(tree.getProperty("partA", 2)));
        result.part_b = juce::jlimit(1, 16, static_cast<int>(tree.getProperty("partB", 3)));
        return result;
    }
    void set_connection(const Connection& value) {
        if (connected_) return;
        auto& tree = state_.state;
        tree.setProperty("port", value.port, nullptr);
        tree.setProperty("mode", value.multi ? "multi" : "single", nullptr);
        tree.setProperty("global", value.global, nullptr);
        tree.setProperty("partA", value.part_a, nullptr);
        tree.setProperty("partB", value.part_b, nullptr);
    }
    [[nodiscard]] bool connected() const noexcept { return connected_; }
    [[nodiscard]] juce::String status() const { return status_; }

    void connect() {
        if (connected_) return;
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
        midi::MidiConnectionRequest request;
        request.receive_route = input;
        request.transmit_route = output;
        const auto opened = transport_.open(request);
        if (!opened) return fail(opened.error().message);

        adopt_all(); // what the host holds now is not sent
        bridge_.set_enabled(true);
        connected_ = true;
        sent_ = failed_ = received_ = 0;
        update_status();
    }
    void disconnect() {
        if (!connected_) return;
        bridge_.set_enabled(false);
        static_cast<void>(transport_.close());
        connected_ = false;
        status_ = "Not connected";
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
        if (const auto xml = state_.copyState().createXml()) copyXmlToBinary(*xml, destination);
    }
    void setStateInformation(const void* data, int size) override {
        const auto xml = getXmlFromBinary(data, size);
        if (xml == nullptr || !xml->hasTagName(state_.state.getType())) return;
        // A loaded state replaces port, mode and channels, so an open connection no
        // longer matches what the settings show. Stop sending at once; this may be any
        // thread, so the port itself is closed by the timer on the message thread.
        bridge_.set_enabled(false);
        state_loaded_.store(true);
        // Loaded values belong to the song, not to the Summit: mark them before and
        // after, because the host may deliver its notifications now or later.
        loading_.store(true);
        state_.replaceState(juce::ValueTree::fromXml(*xml));
        adopt_all();
        loading_.store(false);
    }

private:
    void parameterChanged(const juce::String& id, float value) override {
        const auto& params = bridge_.params();
        for (std::size_t index = 0; index < params.size(); ++index) {
            if (id != juce::StringRef(params[index].id.c_str())) continue;
            const auto rounded = static_cast<std::uint16_t>(std::lround(value));
            if (loading_.load()) {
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
        if (state_loaded_.exchange(false) && connected_) {
            disconnect();
            status_ = "Not connected: a saved state was loaded";
        }
        const auto result = bridge_.pump();
        const auto& params = bridge_.params();
        for (const auto& update : result.to_host) {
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
        update_status();
    }
    void update_status() {
        status_ = "Connected to " + connection().port + ": " + juce::String(sent_) +
                  " sent, " + juce::String(received_) + " from the Summit" +
                  (failed_ != 0 ? ", " + juce::String(failed_) + " failed" : juce::String());
    }

    juce::AudioProcessorValueTreeState state_;
    midi::winmm::WinmmTransport transport_;
    summit::SummitSession session_;
    app::HostBridge bridge_;
    std::atomic<bool> loading_{false};
    std::atomic<bool> state_loaded_{false};
    bool connected_{};
    std::size_t sent_{}, failed_{}, received_{};
    juce::String status_{"Not connected"};
};

// Connection controls above JUCE's generic parameter list.
class ZenithEditor final : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit ZenithEditor(ZenithProcessor& processor)
        : AudioProcessorEditor(processor), processor_(processor), params_(processor) {
        const auto chosen = processor_.connection();
        auto ports = processor_.port_names();
        if (chosen.port.isNotEmpty()) ports.addIfNotAlreadyThere(chosen.port);
        port_.addItemList(ports, 1);
        port_.setTextWhenNothingSelected("MIDI port");
        port_.setSelectedId(ports.indexOf(chosen.port) + 1, juce::dontSendNotification);
        mode_.addItemList({"Single", "Multi"}, 1);
        mode_.setSelectedId(chosen.multi ? 2 : 1, juce::dontSendNotification);
        const auto channel = [this](juce::ComboBox& box, juce::Label& label,
                                    const juce::String& text, const int value) {
            for (int number = 1; number <= 16; ++number) box.addItem(juce::String(number), number);
            box.setSelectedId(value, juce::dontSendNotification);
            label.setText(text, juce::dontSendNotification);
            label.setJustificationType(juce::Justification::centredRight);
            addAndMakeVisible(label);
            addAndMakeVisible(box);
            box.onChange = [this] { store(); };
        };
        channel(global_, global_label_, "Global", chosen.global);
        channel(part_a_, part_a_label_, "Part A", chosen.part_a);
        channel(part_b_, part_b_label_, "Part B", chosen.part_b);
        port_.onChange = [this] { store(); };
        mode_.onChange = [this] { store(); };
        connect_.onClick = [this] {
            if (processor_.connected()) {
                processor_.disconnect();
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
    void refresh() {
        const bool connected = processor_.connected();
        connect_.setButtonText(connected ? "Disconnect" : "Connect");
        for (auto* box : {&port_, &mode_, &global_, &part_a_, &part_b_}) box->setEnabled(!connected);
        status_.setText(processor_.status(), juce::dontSendNotification);
    }
    void timerCallback() override { refresh(); }

    ZenithProcessor& processor_;
    juce::ComboBox port_, mode_, global_, part_a_, part_b_;
    juce::Label global_label_, part_a_label_, part_b_label_, status_;
    juce::TextButton connect_;
    juce::GenericAudioProcessorEditor params_;
};

juce::AudioProcessorEditor* ZenithProcessor::createEditor() { return new ZenithEditor(*this); }

} // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ZenithProcessor(); }
