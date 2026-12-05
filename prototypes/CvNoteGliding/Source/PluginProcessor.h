#pragma once

#include <JuceHeader.h>
#include "VisionReceiver.h"

//==============================================================================
// One sine voice per tracked object id. While the id keeps arriving over OSC the voice sounds:
//    pitch  <- x   (left = low, right = high, mapped in semitones so it sounds even)
//    volume <- y   (top of frame = loud by default, see invertY)
// Both are smoothed per-sample, so movement glides rather than steps.
class CvNoteGlidingAudioProcessor : public juce::AudioProcessor
{
public:
    //==============================================================================
    // Things you will probably want to tweak
    static constexpr float  minNote           = 48.0f;   // MIDI note at x = 0  (48 = C3)
    static constexpr float  maxNote           = 84.0f;   // MIDI note at x = 1  (84 = C6)
    static constexpr bool   invertY           = true;    // true: y = 0 (top of the video) is loudest
    static constexpr float  voiceGain         = 0.25f;   // loudness of one voice at full volume
    static constexpr double pitchGlideSeconds = 0.08;    // bigger = smoother / laggier pitch
    static constexpr double gainGlideSeconds  = 0.05;    // bigger = smoother volume, slower fade in/out

    //==============================================================================
    CvNoteGlidingAudioProcessor();
    ~CvNoteGlidingAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override;
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override                                  { return 1; }
    int getCurrentProgram() override                               { return 0; }
    void setCurrentProgram (int) override                          {}
    const juce::String getProgramName (int) override               { return {}; }
    void changeProgramName (int, const juce::String&) override     {}

    void getStateInformation (juce::MemoryBlock&) override         {}
    void setStateInformation (const void*, int) override           {}

    //==============================================================================
    const VisionReceiver& getVisionReceiver() const { return visionReceiver; }
    int getNumSoundingVoices() const { return soundingVoices.load(); }   // for the editor

private:
    struct SineVoice
    {
        double phase = 0.0;                                                    // 0..1
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> freq;   // Hz, glides in ratio = even musical glide
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> gain;           // linear amplitude
        bool wasAlive = false;
    };

    // Owned by the processor so it keeps listening when the editor window is closed.
    VisionReceiver visionReceiver;

    std::array<SineVoice, VisionReceiver::maxTracks> voices;   // voices[i] follows visionReceiver track slot i
    double currentSampleRate = 44100.0;
    std::atomic<int> soundingVoices{ 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CvNoteGlidingAudioProcessor)
};
