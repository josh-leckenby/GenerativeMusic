/*
  ==============================================================================

    This file contains the basic framework code for a JUCE plugin processor.

  ==============================================================================
*/

#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

//==============================================================================
// Scales and modes: builds each scale from its pattern of steps, then snaps notes to
// the nearest note in the chosen root + scale.
// ---- ScaleQuantiser begin ----
namespace ScaleQuantiser
{
    // The 12 choices for the root note dropdown (index = pitch class, C = 0)
    inline const std::array<const char*, 12>& rootNames()
    {
        static const std::array<const char*, 12> names =
            { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        return names;
    }

    struct Scale
    {
        std::string name;
        std::array<bool, 12> inScale{};    // indexed by semitones above the root
    };

    // A scale is described by the gaps between its neighbouring notes, in semitones.
    // Major = 2,2,1,2,2,2,1 (the gaps add up to 12, one octave).
    inline Scale makeScale(const std::string& name, const std::vector<int>& steps)
    {
        Scale s;
        s.name = name;

        int pitchClass = 0;
        s.inScale[0] = true;                         // the root itself
        for (int gap : steps)
        {
            pitchClass = (pitchClass + gap) % 12;
            s.inScale[(size_t) pitchClass] = true;
        }
        return s;
    }

    inline std::vector<Scale> buildScales()
    {
        std::vector<Scale> out;

        // 0: no quantising. Every note is "in scale", so nothing is ever moved.
        Scale chromatic;
        chromatic.name = "Chromatic (off)";
        chromatic.inScale.fill(true);
        out.push_back(chromatic);

        // The seven modes are the major scale's gap pattern started from each of its
        // degrees in turn: rotate the pattern by one and you get the next mode.
        const std::array<int, 7> major = { 2, 2, 1, 2, 2, 2, 1 };
        const char* modeNames[7] = { "Major (Ionian)", "Dorian", "Phrygian", "Lydian",
                                     "Mixolydian", "Minor (Aeolian)", "Locrian" };

        for (int mode = 0; mode < 7; ++mode)
        {
            std::vector<int> steps;
            for (int i = 0; i < 7; ++i)
                steps.push_back(major[(size_t) ((mode + i) % 7)]);

            out.push_back(makeScale(modeNames[mode], steps));
        }

        // Other common scales, each given by its own gap pattern
        out.push_back(makeScale("Harmonic Minor",   { 2, 1, 2, 2, 1, 3, 1 }));
        out.push_back(makeScale("Melodic Minor",    { 2, 1, 2, 2, 2, 2, 1 }));
        out.push_back(makeScale("Major Pentatonic", { 2, 2, 3, 2, 3 }));
        out.push_back(makeScale("Minor Pentatonic", { 3, 2, 2, 3, 2 }));
        out.push_back(makeScale("Blues",            { 3, 2, 1, 1, 3, 2 }));
        out.push_back(makeScale("Whole Tone",       { 2, 2, 2, 2, 2, 2 }));
        out.push_back(makeScale("Diminished (W-H)", { 2, 1, 2, 1, 2, 1, 2, 1 }));

        return out;
    }

    // Built once, on first use
    inline const std::vector<Scale>& scales()
    {
        static const std::vector<Scale> all = buildScales();
        return all;
    }

    inline int numScales() { return (int) scales().size(); }

    // Is this MIDI note part of the scale that starts on rootPitchClass (0 = C ... 11 = B)?
    inline bool contains(int note, int rootPitchClass, int scaleIndex)
    {
        const int idx = std::max(0, std::min(scaleIndex, numScales() - 1));
        const int fromRoot = (((note - rootPitchClass) % 12) + 12) % 12;
        return scales()[(size_t) idx].inScale[(size_t) fromRoot];
    }

    // Move a note to the nearest note in the scale. A note exactly halfway between
    // two scale notes goes UP (change the order of the two checks to prefer down).
    inline int snap(int note, int rootPitchClass, int scaleIndex)
    {
        for (int distance = 0; distance < 12; ++distance)
        {
            if (contains(note + distance, rootPitchClass, scaleIndex)) return note + distance;
            if (contains(note - distance, rootPitchClass, scaleIndex)) return note - distance;
        }
        return note;
    }

    // Move a number of scale steps up (positive) or down (negative). Used by drift, so
    // that it wanders through the scale instead of landing on notes that get snapped back.
    // In Chromatic mode one step is one semitone.
    inline int stepBy(int note, int steps, int rootPitchClass, int scaleIndex)
    {
        note = snap(note, rootPitchClass, scaleIndex);

        const int direction = steps < 0 ? -1 : 1;
        for (int n = std::abs(steps); n > 0; --n)
        {
            do { note += direction; }
            while (! contains(note, rootPitchClass, scaleIndex));
        }
        return note;
    }
}
// ---- ScaleQuantiser end ----

//==============================================================================
namespace
{
    struct VoicingInfo
    {
        const char* name;     // text shown in the dropdown
        const char* folder;   // sub-folder of the sample root (nullptr = built-in sine)
    };

    // Index in this table = index of the "voicing" choice parameter.
    const VoicingInfo voicingTable[] =
    {
        { "Sine",          nullptr         },   // must stay first: index 0 is the built-in sine
        { "Bass Clarinet", "bass-clarinet" },
        { "Bassoon",       "bassoon"       },
        { "Clarinet",      "clarinet"      },
        { "Contrabassoon", "contrabassoon" },
        { "Cor Anglais",   "cor-anglais"   },
        { "Flute",         "flute"         },
        { "Oboe",          "oboe"          },
        { "Saxophone",     "saxophone"     },
        { "Banjo", "banjo" },
        { "Guitar", "guitar" },

    };

    static_assert(sizeof(voicingTable) / sizeof(voicingTable[0]) == NewProjectAudioProcessor::numVoicings,
                  "numVoicings in PluginProcessor.h must equal the number of rows in voicingTable");

    // How long a sampled note fades out when its gate closes
    constexpr double sampleReleaseSeconds = 1.0;

    // Level of sampled notes (sine is mixed at 0.2, so keep these in a similar ballpark)
    constexpr float sampleVelocity = 0.7f;
}

//==============================================================================
NewProjectAudioProcessor::NewProjectAudioProcessor()
#ifndef JucePlugin_PreferredChannelConfigurations
     : AudioProcessor (BusesProperties()
                     #if ! JucePlugin_IsMidiEffect
                      #if ! JucePlugin_IsSynth
                       .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                      #endif
                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                     #endif
                       )
    , apvts(*this, nullptr, "PARAMS", createParameterLayout())
#endif
{
    for (int i = 0; i < numSteps; ++i)
    {
        noteParams[(size_t)i] = apvts.getRawParameterValue("note" + juce::String(i));
        probParams[(size_t)i] = apvts.getRawParameterValue("prob" + juce::String(i));
        liveNote[(size_t)i] = 0;
        lastSeenParam[(size_t)i] = -1;   // forces adoption of slider values on first use
    }

    voicingParam = apvts.getRawParameterValue("voicing");
    scaleRootParam = apvts.getRawParameterValue("scaleRoot");
    scaleModeParam = apvts.getRawParameterValue("scaleMode");

    // Sampled voicings: give each sampler some voices, then load whatever samples exist on disk
    for (auto& synth : samplers)
        for (int v = 0; v < 16; ++v)
            synth.addVoice(new juce::SamplerVoice());

    formatManager.registerBasicFormats();
    loadSamples();

    startTimerHz(20);
}

NewProjectAudioProcessor::~NewProjectAudioProcessor()
{
    stopTimer();
}

//==============================================================================
const juce::String NewProjectAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool NewProjectAudioProcessor::acceptsMidi() const
{
   #if JucePlugin_WantsMidiInput
    return true;
   #else
    return false;
   #endif
}

bool NewProjectAudioProcessor::producesMidi() const
{
   #if JucePlugin_ProducesMidiOutput
    return true;
   #else
    return false;
   #endif
}

bool NewProjectAudioProcessor::isMidiEffect() const
{
   #if JucePlugin_IsMidiEffect
    return true;
   #else
    return false;
   #endif
}

double NewProjectAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

int NewProjectAudioProcessor::getNumPrograms()
{
    return 1;   // NB: some hosts don't cope very well if you tell them there are 0 programs,
                // so this should be at least 1, even if you're not really implementing programs.
}

int NewProjectAudioProcessor::getCurrentProgram()
{
    return 0;
}

void NewProjectAudioProcessor::setCurrentProgram (int index)
{
}

const juce::String NewProjectAudioProcessor::getProgramName (int index)
{
    return {};
}

void NewProjectAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
}

juce::StringArray NewProjectAudioProcessor::getVoicingNames()
{
    juce::StringArray names;
    for (const auto& v : voicingTable)
        names.add(v.name);
    return names;
}

juce::StringArray NewProjectAudioProcessor::getRootNames()
{
    juce::StringArray names;
    for (const char* n : ScaleQuantiser::rootNames())
        names.add(n);
    return names;
}

juce::StringArray NewProjectAudioProcessor::getScaleNames()
{
    juce::StringArray names;
    for (const auto& s : ScaleQuantiser::scales())
        names.add(juce::String(s.name));
    return names;
}

int NewProjectAudioProcessor::quantiseNote(int note) const
{
    return ScaleQuantiser::snap(note,
                                (int)std::round(scaleRootParam->load()),
                                (int)std::round(scaleModeParam->load()));
}

juce::AudioProcessorValueTreeState::ParameterLayout
NewProjectAudioProcessor::createParameterLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> params;

    params.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ "bpm", 1 }, "BPM",
        NormalisableRange<float>(10.0f, 240.0f), 40.0f));

    params.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ "gate", 1 }, "Gate",
        NormalisableRange<float>(0.05f, 1.0f), 0.8f));

    params.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ "attack", 1 }, "Attack",
        NormalisableRange<float>(0.01f, 10.0f, 0.0f, 0.4f), 1.0f));  // 0.4 = skew, more resolution at short times

    params.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ "release", 1 }, "Release",
        NormalisableRange<float>(0.01f, 10.0f, 0.0f, 0.4f), 2.0f));

    params.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ "decay", 1 }, "Decay",
        NormalisableRange<float>(0.01f, 10.0f, 0.0f, 0.4f), 0.2f));   // time to fall from the peak to the sustain level

    params.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ "sustain", 1 }, "Sustain",
        NormalisableRange<float>(0.0f, 1.0f), 0.8f));                 // level held while the gate is open

    params.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ "room", 1 }, "Room Size",
        NormalisableRange<float>(0.0f, 1.0f), 0.9f));

    params.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ "wet", 1 }, "Reverb Mix",
        NormalisableRange<float>(0.0f, 1.0f), 0.4f));

    const int defaultNotes[numSteps] = { 60, 63, 67, 70, 60, 63, 67, 72 };

    for (int i = 0; i < numSteps; ++i)
    {
        params.push_back(std::make_unique<AudioParameterInt>(
            ParameterID{ "note" + String(i), 1 }, "Note " + String(i + 1),
            24, 96, defaultNotes[i]));

        params.push_back(std::make_unique<AudioParameterFloat>(
            ParameterID{ "prob" + String(i), 1 }, "Prob " + String(i + 1),
            NormalisableRange<float>(0.0f, 1.0f), 1.0f));
    }

    params.push_back(std::make_unique<AudioParameterInt>(
        ParameterID{ "length", 1 }, "Length", 1, numSteps, numSteps));

    params.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ "drift", 1 }, "Drift",
        NormalisableRange<float>(0.0f, 1.0f), 0.0f));

    params.push_back(std::make_unique<AudioParameterChoice>(
        ParameterID{ "voicing", 1 }, "Voicing",
        getVoicingNames(), 0));

    params.push_back(std::make_unique<AudioParameterChoice>(
        ParameterID{ "scaleRoot", 1 }, "Scale Root",
        getRootNames(), 0));                      // C

    params.push_back(std::make_unique<AudioParameterChoice>(
        ParameterID{ "scaleMode", 1 }, "Scale",
        getScaleNames(), 0));                     // Chromatic (off): notes are left as set

    return { params.begin(), params.end() };
}

void NewProjectAudioProcessor::syncFromParams()
{
    for (size_t i = 0; i < (size_t)numSteps; ++i)
    {
        int p = (int)std::round(noteParams[i]->load());
        if (p != lastSeenParam[i])
        {
            lastSeenParam[i] = p;
            liveNote[i] = p;          // a slider moved: adopt it
        }
    }
}

void NewProjectAudioProcessor::mutateSequence(int seqLength, float drift)
{
    if (drift <= 0.0f)
        return;                       // no change, sequence stays as it is

    const float chance = drift * 0.6f;   // max 60% of notes per cycle
    bool changed = false;

    for (int i = 0; i < seqLength; ++i)
    {
        if (random.nextFloat() < chance)
        {
            // Drift moves the raw slider note in semitones. It deliberately ignores the scale:
            // the scale is only applied when a note is played (see quantiseNote), so the
            // sliders always show what was set / drifted to, never a snapped value.
            int amount = 1 + random.nextInt(3);   // 1..3 semitones
            if (random.nextBool())
                amount = -amount;

            liveNote[(size_t)i] = juce::jlimit(24, 96, liveNote[(size_t)i].load() + amount);
            changed = true;
        }
    }

    if (changed)
        notesDirty = true;
}

// message thread: push drifted notes into the real parameters so sliders move
void NewProjectAudioProcessor::timerCallback()
{
    if (!notesDirty.exchange(false))
        return;

    for (int i = 0; i < numSteps; ++i)
    {
        auto* p = apvts.getParameter("note" + juce::String(i));
        int target = liveNote[(size_t)i].load();

        if ((int)std::round(noteParams[(size_t)i]->load()) != target)
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->convertTo0to1((float)target));
            p->endChangeGesture();
        }
    }
}

//==============================================================================
// Sample loading
//
// Samples live in:  <Documents>/NewProject Samples/<voicing folder>/
// Name each file after the MIDI note it was recorded at (60 = middle C), e.g.
//     guitar/40.wav  guitar/47.wav  guitar/52.wav  guitar/59.wav ...
// Each sample covers the notes halfway to its neighbours, so a handful of samples
// per instrument is enough. A voicing with no folder/samples falls back to the sine.
juce::File NewProjectAudioProcessor::getSampleRoot()
{
    return juce::File(R"(C:\Users\FinnZ\OneDrive\Documents\Uni\Year3\Third Year Project\SynthSamples)");
}

void NewProjectAudioProcessor::loadSamples()
{
    const auto sampleRoot = getSampleRoot();

    for (int v = 1; v < numVoicings; ++v)
    {
        auto& synth = samplers[(size_t)(v - 1)];
        synth.clearSounds();

        const auto folder = sampleRoot.getChildFile(voicingTable[v].folder);
        if (!folder.isDirectory())
            continue;

        struct Entry { int note; juce::File file; };
        std::vector<Entry> entries;

        for (const auto& f : folder.findChildFiles(juce::File::findFiles, false))
        {
            const auto name = f.getFileNameWithoutExtension();

            if (name.isNotEmpty() && name.containsOnly("0123456789")
                && formatManager.findFormatForFileExtension(f.getFileExtension()) != nullptr)
            {
                entries.push_back({ juce::jlimit(0, 127, name.getIntValue()), f });
            }
        }

        std::sort(entries.begin(), entries.end(),
                  [](const Entry& a, const Entry& b) { return a.note < b.note; });

        for (size_t i = 0; i < entries.size(); ++i)
        {
            std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(entries[i].file));
            if (reader == nullptr)
                continue;

            const int rootNote = entries[i].note;
            const int low  = (i == 0)                  ? 0   : (entries[i - 1].note + rootNote) / 2 + 1;
            const int high = (i + 1 == entries.size()) ? 127 : (rootNote + entries[i + 1].note) / 2;

            if (high < low)
                continue;                              // duplicate note number

            juce::BigInteger range;
            range.setRange(low, high - low + 1, true);

            synth.addSound(new juce::SamplerSound(entries[i].file.getFileNameWithoutExtension(),
                                                  *reader, range, rootNote,
                                                  0.005,                    // attack (s)
                                                  sampleReleaseSeconds,     // release (s)
                                                  20.0));                   // max sample length (s)
        }
    }
}

//==============================================================================
void NewProjectAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    // 120BPM -> per step = 1/2 second
    currentSampleRate = sampleRate;
    samplesPerStep = currentSampleRate * 60 / bpm / stepsPerBeat;
    
    // Start "one step before the start", with the counter already full,
    // so the very first sample triggers step 0.
    currentStep = numSteps - 1;
    samplesIntoStep = samplesPerStep;
    gateOpen = false;
    phase = 0.0;

    adsr.setSampleRate(currentSampleRate);
    adsrParams.attack = 1.0f;    // seconds
    adsrParams.decay = 0.2f;
    adsrParams.sustain = 0.8f;
    adsrParams.release = 2.0f;
    adsr.setParameters(adsrParams);
    adsr.reset();

    reverb.setSampleRate(currentSampleRate);

    reverbParams.roomSize = 0.9f;   // 0..1, bigger = longer tail
    reverbParams.damping = 0.3f;   // 0..1, higher = darker tail
    reverbParams.wetLevel = 0.9f;   // reverb signal level
    reverbParams.dryLevel = 0.6f;   // original signal level
    reverbParams.width = 1.0f;   // stereo spread
    reverbParams.freezeMode = 0.0f;   // >= 0.5 holds the tail forever
    reverb.setParameters(reverbParams);
    reverb.reset();

    for (auto& synth : samplers)
    {
        synth.setCurrentPlaybackSampleRate(currentSampleRate);
        synth.allNotesOff(0, false);
    }

    seqMidi.ensureSize(2048);      // avoid allocating on the audio thread
    heldNote = -1;
    lastVoicing = -1;
    lastSamplerAttack = lastSamplerDecay = lastSamplerSustain = lastSamplerRelease = -1.0f;   // re-send the envelope to the samplers
}

void NewProjectAudioProcessor::releaseResources()
{
    // When playback stops, you can use this as an opportunity to free up any
    // spare memory, etc.
}

#ifndef JucePlugin_PreferredChannelConfigurations
bool NewProjectAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
  #if JucePlugin_IsMidiEffect
    juce::ignoreUnused (layouts);
    return true;
  #else
    // This is the place where you check if the layout is supported.
    // In this template code we only support mono or stereo.
    // Some plugin hosts, such as certain GarageBand versions, will only
    // load plugins that support stereo bus layouts.
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::mono()
     && layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;

    // This checks if the input layout matches the output layout
   #if ! JucePlugin_IsSynth
    if (layouts.getMainOutputChannelSet() != layouts.getMainInputChannelSet())
        return false;
   #endif

    return true;
  #endif
}
#endif

void NewProjectAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    auto totalNumOutputChannels = getTotalNumOutputChannels();
    auto numSamples = buffer.getNumSamples();

    int seqLength = (int)*apvts.getRawParameterValue("length");
    float drift = *apvts.getRawParameterValue("drift");

    bpm = *apvts.getRawParameterValue("bpm");
    gateLength = *apvts.getRawParameterValue("gate");
    samplesPerStep = currentSampleRate * 60.0 / bpm / stepsPerBeat;

    adsrParams.attack = *apvts.getRawParameterValue("attack");
    adsrParams.decay = *apvts.getRawParameterValue("decay");
    adsrParams.sustain = *apvts.getRawParameterValue("sustain");
    adsrParams.release = *apvts.getRawParameterValue("release");
    adsr.setParameters(adsrParams);

    // Sampled voicings use the envelope stored inside each SamplerSound, not the ADSR above,
    // so pass the attack/decay/sustain/release sliders on to them. A voice reads these when a note starts,
    // so a change is heard from the next note onwards.
    if (adsrParams.attack != lastSamplerAttack || adsrParams.decay != lastSamplerDecay
        || adsrParams.sustain != lastSamplerSustain || adsrParams.release != lastSamplerRelease)
    {
        lastSamplerAttack = adsrParams.attack;
        lastSamplerDecay = adsrParams.decay;
        lastSamplerSustain = adsrParams.sustain;
        lastSamplerRelease = adsrParams.release;

        const juce::ADSR::Parameters samplerEnv = adsrParams;

        for (auto& synth : samplers)
            for (int n = 0; n < synth.getNumSounds(); ++n)
                if (auto* sound = dynamic_cast<juce::SamplerSound*>(synth.getSound(n).get()))
                    sound->setEnvelopeParameters(samplerEnv);
    }

    reverbParams.roomSize = *apvts.getRawParameterValue("room");
    reverbParams.wetLevel = *apvts.getRawParameterValue("wet");
    reverbParams.dryLevel = 1.0f - reverbParams.wetLevel;
    reverb.setParameters(reverbParams);

    // ---- which voicing is selected? ----
    const int voicing = juce::jlimit(0, numVoicings - 1, (int)std::round(voicingParam->load()));

    // A sampled voicing with no samples loaded falls back to the sine
    const bool useSampler = voicing > 0 && samplers[(size_t)(voicing - 1)].getNumSounds() > 0;

    if (voicing != lastVoicing)
    {
        // Let anything still ringing on the old voicing fade out, and stop holding its note
        for (auto& synth : samplers)
            synth.allNotesOff(0, true);

        heldNote = -1;
        lastVoicing = voicing;
    }

    // The sine path overwrites every sample, the sampler path adds on top of silence
    buffer.clear();
    seqMidi.clear();

    // Close the sampler note that is currently held (if any) at this sample position
    auto releaseHeldNote = [this](int offset)
    {
        if (heldNote >= 0)
        {
            seqMidi.addEvent(juce::MidiMessage::noteOff(1, heldNote), offset);
            heldNote = -1;
        }
    };

    // My Loop
    for (int i = 0; i < buffer.getNumSamples(); ++i) {
        if (samplesIntoStep >= samplesPerStep) {
            samplesIntoStep -= samplesPerStep;
            syncFromParams();                       // pick up manual slider moves first

            int next = currentStep + 1;
            if (next >= seqLength)
            {
                next = 0;
                mutateSequence(seqLength, drift);   // a full cycle just finished
            }
            currentStep = next;

            // the slider value, snapped to the chosen scale (unchanged when the scale is "Chromatic (off)")
            int note = juce::jlimit(0, 127, quantiseNote(liveNote[(size_t)currentStep].load()));
            float prob = probParams[(size_t)currentStep]->load();

            bool shouldPlay = random.nextFloat() < prob;

            uiStep.store(currentStep);
            uiStepPlayed.store(shouldPlay);

            if (useSampler)
                releaseHeldNote(i);                 // previous note ends where the new step begins

            if (shouldPlay) {
                double freq = juce::MidiMessage::getMidiNoteInHertz(note);
                phaseIncrement = freq / currentSampleRate;
                adsr.noteOn();
                gateOpen = true;

                if (useSampler)
                {
                    seqMidi.addEvent(juce::MidiMessage::noteOn(1, note, sampleVelocity), i);
                    heldNote = note;
                }
            }
            else {
                adsr.noteOff();
                gateOpen = false;
            }
        }

        if (gateOpen && samplesIntoStep >= samplesPerStep * gateLength) {
            adsr.noteOff();
            gateOpen = false;

            if (useSampler)
                releaseHeldNote(i);
        }

        samplesIntoStep += 1.0;

        float osc = std::sin(juce::MathConstants<double>::twoPi * phase);
        phase += phaseIncrement;
        if (phase >= 1.0)
            phase -= 1.0;
        
        float sample = 0.2f * osc * adsr.getNextSample();

        if (!useSampler)
            for (int channel = 0; channel < totalNumOutputChannels; ++channel)
                buffer.setSample(channel, i, sample);
    }

    // Render every sampler: only the selected one receives notes, the others just finish their tails
    for (size_t s = 0; s < samplers.size(); ++s)
    {
        const bool selected = useSampler && (int)s == voicing - 1;
        samplers[s].renderNextBlock(buffer, selected ? seqMidi : noMidi, 0, numSamples);
    }

    if (totalNumOutputChannels >= 2)
        reverb.processStereo(buffer.getWritePointer(0),
            buffer.getWritePointer(1),
            numSamples);
    else
        reverb.processMono(buffer.getWritePointer(0), numSamples);
    
}

//==============================================================================
bool NewProjectAudioProcessor::hasEditor() const
{
    return true; // (change this to false if you choose to not supply an editor)
}

juce::AudioProcessorEditor* NewProjectAudioProcessor::createEditor()
{
    return new NewProjectAudioProcessorEditor (*this);
}

//==============================================================================
void NewProjectAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    copyXmlToBinary(*xml, destData);
}

void NewProjectAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName(apvts.state.getType()))
        apvts.replaceState(juce::ValueTree::fromXml(*xml));
}

//==============================================================================
// This creates new instances of the plugin..
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new NewProjectAudioProcessor();
}
