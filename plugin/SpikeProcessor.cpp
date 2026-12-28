// The plug-in spike. It publishes the host parameters of zenith/app/HostParams.hpp,
// saves and restores them, and does nothing else: no MIDI leaves it and it opens no
// device, so loading it in a host cannot change the Summit.
#include <zenith/app/HostParams.hpp>

#include <juce_audio_utils/juce_audio_utils.h>

namespace {

juce::AudioProcessorValueTreeState::ParameterLayout layout() {
    juce::AudioProcessorValueTreeState::ParameterLayout result;
    for (const auto& param : zenith::app::host_params()) {
        const auto& spec = zenith::summit::spec(param.param);
        result.add(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{param.id, 1}, param.name, static_cast<int>(spec.min),
            static_cast<int>(spec.max), static_cast<int>(spec.min)));
    }
    return result;
}

class SpikeProcessor final : public juce::AudioProcessor {
public:
    SpikeProcessor()
        : AudioProcessor(
              BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
          state_(*this, nullptr, "ZENITH_SPIKE", layout()) {}

    const juce::String getName() const override { return JucePlugin_Name; }
    void prepareToPlay(double, int) override {}
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override {
        return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
    }
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override {
        buffer.clear(); // the Summit's audio does not pass through the plug-in
        midi.clear();
    }

    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override {
        return new juce::GenericAudioProcessorEditor(*this);
    }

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
        if (xml != nullptr && xml->hasTagName(state_.state.getType())) {
            state_.replaceState(juce::ValueTree::fromXml(*xml));
        }
    }

private:
    juce::AudioProcessorValueTreeState state_;
};

} // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SpikeProcessor(); }
