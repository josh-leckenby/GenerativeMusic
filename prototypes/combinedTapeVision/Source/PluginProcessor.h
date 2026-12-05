/*
  ==============================================================================

    This file contains the basic framework code for a JUCE plugin processor.

  ==============================================================================
*/

#pragma once

#include <JuceHeader.h>
#include "VisionReceiver.h"

//==============================================================================
/**
*/
class NewProjectAudioProcessor  : public juce::AudioProcessor,
    private juce::Timer
{
public:
    //==============================================================================
    NewProjectAudioProcessor();
    ~NewProjectAudioProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

   #ifndef JucePlugin_PreferredChannelConfigurations
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
   #endif

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    //==============================================================================
    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    //==============================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    //==============================================================================
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;

    static constexpr int numSteps = 8;

    // Voicing 0 is the built-in sine synth; 1..numVoicings-1 are sampled instruments.
    // To add one, bump this number and add a line to voicingTable in PluginProcessor.cpp.
    static constexpr int numVoicings = 11;

    static juce::StringArray getVoicingNames();      // used by the editor's dropdown

    // Scale quantiser: a root note (C..B) and a scale/mode. "Chromatic (off)" leaves notes alone.
    static juce::StringArray getRootNames();         // used by the editor's dropdowns
    static juce::StringArray getScaleNames();

    // The note that will actually be played for a note set on a slider (thread-safe)
    int quantiseNote(int note) const;

    // The first `count` notes of the selected scale, ascending from its root, with the root in the
    // given octave (4 = the octave starting at middle C, matching the note names on the sliders).
    // A scale with fewer notes than `count` continues into the next octave; Chromatic gives
    // consecutive semitones. If the run would go above the top of the slider range it is moved
    // down an octave. Used by the editor's "set to scale" button.
    std::vector<int> getScaleNotes(int count, int octave) const;

    std::atomic<int>  uiStep{ -1 };         // which step last triggered
    std::atomic<bool> uiStepPlayed{ false }; // did it pass its probability roll?

    //==============================================================================
    // Looper: three clip slots. Each one records the sequencer's output, then plays a region
    // of that clip on its own clock (own speed, offset and level), on top of the live sequencer.
    static constexpr int numLoops = 3;
    static constexpr int maxLoopSeconds = 30;          // longest clip per slot

    void  startRecording(int loopIndex)         { recordSlot.store(loopIndex); }   // message thread
    void  stopRecording()                       { recordSlot.store(-1); }
    bool  isRecording() const                   { return recordSlot.load() >= 0; }
    int   getRecordingLoop() const              { return recordSlot.load(); }      // -1 when not recording
    float getRecordedSeconds(int loopIndex) const { return loops[(size_t)loopIndex].recordedSeconds.load(); }
    float getRecordingElapsedSeconds() const    { return recordElapsed.load(); }
    // 0 = idle, 1 = armed (waiting for step 1), 2 = recording, 3 = finishing (waiting for the end of the cycle)
    int   getRecordState() const                { return recState.load(); }

    double getSequencerCycleSeconds() const;           // one full pass through the sequencer steps

    const VisionReceiver& getVisionReceiver() const { return visionReceiver; }
    int getNumDriftVoicesSounding() const { return driftVoicesSounding.load(); }   // for the editor


private:
    std::array<std::atomic<float>*, numSteps> noteParams{}, probParams{};

    void timerCallback() override;
    void syncFromParams();
    void mutateSequence(int seqLength, float drift);

    std::array<std::atomic<int>, numSteps> liveNote;   // what the audio thread plays
    std::array<int, numSteps> lastSeenParam{};         // audio thread only
    std::atomic<bool> notesDirty{ false };


    juce::Random random;
    int currentStep = 0;

    double currentSampleRate = 44100.0;
    double bpm = 120.0;
    double stepsPerBeat = 2;
    double samplesPerStep = 0.0;
    double samplesIntoStep = 0.0;
    
    double gateLength = 0.8;      // fraction of the step the note is held
    bool gateOpen = false;

    double phase = 0.0;           // 0..1
    double phaseIncrement = 0.0;

    juce::ADSR adsr;
    juce::ADSR::Parameters adsrParams;
    
    juce::Reverb reverb;
    juce::Reverb::Parameters reverbParams;

    //==============================================================================
    // Sampled voicings
    static juce::File getSampleRoot();
    void loadSamples();

    juce::AudioFormatManager formatManager;
    std::array<juce::Synthesiser, numVoicings - 1> samplers;   // samplers[v - 1] plays voicing v

    std::atomic<float>* scaleRootParam = nullptr;
    std::atomic<float>* scaleModeParam = nullptr;

    std::atomic<float>* voicingParam = nullptr;
    int lastVoicing = -1;          // audio thread only
    float lastSamplerAttack = -1.0f, lastSamplerDecay = -1.0f,
          lastSamplerSustain = -1.0f, lastSamplerRelease = -1.0f;   // audio thread only: detects slider changes
    int heldNote = -1;             // audio thread only: note currently held on the sampler
    juce::MidiBuffer seqMidi;      // notes generated by the sequencer this block
    juce::MidiBuffer noMidi;       // always empty, for samplers that aren't selected

    //==============================================================================
    // Computer vision input. Owned by the processor (not the editor) so it keeps listening when the
    // editor window is closed, and so the audio thread can read it directly.
    VisionReceiver visionReceiver;
    uint32_t lastVisionCount = 0;  // audio thread only: last messageCount we reacted to
    int visionCooldown = 0;        // audio thread only: samples before another detection may trigger a note
    int visionHold = 0;            // audio thread only: samples left on a vision-triggered note's gate

    // "Drifting voices" mode: one continuously sounding sine per tracked object id.
    //    pitch <- x (glides), volume <- y (glides). Replaces the trigger-a-note behaviour while the
    //    "visionDrift" parameter is on. Voice i follows visionReceiver track slot i.
    struct DriftVoice
    {
        double phase = 0.0;                                                           // 0..1
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> freq;   // Hz; glides in ratio = even musical glide
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> gain;           // linear amplitude
        bool wasAlive = false;
    };

    std::array<DriftVoice, VisionReceiver::maxTracks> driftVoices;
    std::atomic<float>* visionDriftParam = nullptr;     // 0 = trigger notes (original), 1 = drifting voices
    std::atomic<float>* visionMuteParam = nullptr;      // 1 = vision is silent (no triggers, drifting voices fade out)
    std::atomic<int> driftVoicesSounding{ 0 };          // for the editor

    // The drifting voices are rendered into their own stereo buffer with their own reverb (same room / mix
    // settings as the sequencer's), so "Mute seq" can clear the sequencer without touching them. The looper
    // adds this buffer back in right after the sequencer mute.
    juce::AudioBuffer<float> driftBuffer;               // allocated in prepareToPlay
    juce::Reverb driftReverb;

    // Fills driftBuffer for this block. With enabled = false every voice just fades out, so switching
    // mode or muting never clicks.
    void renderDriftVoices(int numSamples, bool enabled);

    //==============================================================================
    // Looper internals
    void processLooper(juce::AudioBuffer<float>& buffer);

    // Slow random mover used for tape-style movement: it picks a new random target every so often and
    // glides towards it. Output is -1..1. One per modulated thing, per loop. Audio thread only.
    struct Mover
    {
        float value = 0.0f, target = 0.0f;
        int samplesLeft = 0;
        juce::Random rng;

        float next(int numSamples, double rateHz, double sampleRate)
        {
            const double period = sampleRate / juce::jmax(0.001, rateHz);   // samples between new targets
            samplesLeft -= numSamples;

            if (samplesLeft <= 0)
            {
                target = rng.nextFloat() * 2.0f - 1.0f;
                samplesLeft = (int)(period * (0.5 + (double)rng.nextFloat()));
            }

            value += (target - value) * (1.0f - std::exp(-(float)numSamples / (float)(period * 0.5)));
            return value;
        }
    };

    struct LoopSlot
    {
        juce::AudioBuffer<float> buffer;               // the recorded clip (2 channels), allocated in prepareToPlay
        std::atomic<float> recordedSeconds{ 0.0f };    // finished clip length, for the UI

        int    recordedLen = 0;                        // audio thread only from here down
        double pos = 0.0;                              // playhead, in samples from the start of the region (fractional: speed)
        bool   wasPlaying = false;                     // false -> the loop (re)starts at its offset
        bool   neutral = false;                        // just baked: play with neutral settings until the sliders are reset

        std::atomic<float>* onParam = nullptr;
        std::atomic<float>* startParam = nullptr;
        std::atomic<float>* endParam = nullptr;
        std::atomic<float>* offsetParam = nullptr;
        std::atomic<float>* levelParam = nullptr;
        std::atomic<float>* panParam = nullptr;        // static stereo position, -1 (left) .. +1 (right)
        std::atomic<float>* speedParam = nullptr;
        std::atomic<float>* pitchParam = nullptr;
        std::atomic<float>* moveParam = nullptr;       // depth of the slow level + pan movement
        std::atomic<float>* rateParam = nullptr;       // how fast everything moves (Hz-ish)
        std::atomic<float>* wowParam = nullptr;        // depth of tape wow + flutter on the speed
        std::atomic<float>* regionParam = nullptr;     // depth of the sliding region (moves in whole steps)

        // Movement state (audio thread only). Values are worked out once per block and ramped across it.
        Mover mvLevel, mvPan, mvWow, mvRegion;
        float levelGain0 = 1.0f, levelGain1 = 1.0f;
        float panL0 = 1.0f, panL1 = 1.0f, panR0 = 1.0f, panR1 = 1.0f;
        float speedMod0 = 0.0f, speedMod1 = 0.0f;      // fractional speed change, e.g. 0.004 = +0.4 %
        float flutterPhase = 0.0f;
        int   regionSteps = 0;                         // wanted slide, in sequencer steps (picked up at the next loop wrap)
        int   shiftSamples = 0;                        // slide currently in use, in samples

        // Pitch shifter state (audio thread only): two overlapping windowed grains
        struct Grain { double readPos = 0.0; int age = 0; };   // age < 0 = waiting to start
        std::array<Grain, 2> grains;
        bool grainsActive = false;
    };

    std::array<LoopSlot, numLoops> loops;
    double loopSampleRate = 0.0;                       // the sample rate the stored clips were recorded at
    std::atomic<int>   recordSlot{ -1 };               // which slot the UI wants recorded (-1 = none)
    std::atomic<float> recordElapsed{ 0.0f };          // length of the take in progress, for the UI
    int activeRecSlot = -1;                            // audio thread only: slot being recorded right now
    int recWritePos = 0;                               // audio thread only

    // Takes are locked to the sequencer: they start on step 1 and end on a step-1 boundary, so a clip
    // is a whole number of sequencer cycles and loops back in time with it.
    std::atomic<int> recState{ 0 };                    // for the UI, see getRecordState()
    int  recPhase = 0;                                 // audio thread only: 0 idle, 1 armed, 2 recording
    bool recStopPending = false;                       // audio thread only: stop asked for, finish at the next step 1
    int  recLastBoundary = 0;                          // audio thread only: clip position of the latest step 1 seen
    juce::AudioBuffer<float> recScratch;               // takes are written here, then swapped into the slot when they finish
    bool recAllTake = false;                           // audio thread only: this take records sequencer + loops (fixed when it starts)
    std::atomic<int> resetMask{ 0 };                   // audio -> message thread: slots whose settings must go back to neutral
    int  cycleStartInBlock = -1;                       // audio thread only: sample where step 1 began in this block, or -1

    std::atomic<float>* seqMuteParam = nullptr;
    std::atomic<float>* recSourceParam = nullptr;      // 0 = sequencer only, 1 = sequencer + playing loops

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    //==============================================================================
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(NewProjectAudioProcessor);
};
