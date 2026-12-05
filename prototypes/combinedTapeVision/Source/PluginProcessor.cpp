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
// Drifting-voices mode (vision toggle on): things you will probably want to tweak
namespace DriftVoices
{
    constexpr float  minNote           = 48.0f;   // MIDI note at x = 0  (48 = C3)
    constexpr float  maxNote           = 84.0f;   // MIDI note at x = 1  (84 = C6)
    constexpr bool   invertY           = true;    // true: y = 0 (top of the video) is loudest
    constexpr float  voiceGain         = 0.2f;    // one voice at full volume (matches the sequencer sine)
    constexpr double pitchGlideSeconds = 0.08;    // bigger = smoother / laggier pitch
    constexpr double gainGlideSeconds  = 0.05;    // bigger = smoother volume, slower fade in/out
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
    visionDriftParam = apvts.getRawParameterValue("visionDrift");
    visionMuteParam = apvts.getRawParameterValue("visionMute");

    seqMuteParam = apvts.getRawParameterValue("seqMute");
    recSourceParam = apvts.getRawParameterValue("recSource");

    for (int i = 0; i < numLoops; ++i)
    {
        auto& l = loops[(size_t)i];
        const juce::String n(i);
        l.onParam     = apvts.getRawParameterValue("loopOn" + n);
        l.startParam  = apvts.getRawParameterValue("loopStart" + n);
        l.endParam    = apvts.getRawParameterValue("loopEnd" + n);
        l.offsetParam = apvts.getRawParameterValue("loopOffset" + n);
        l.levelParam  = apvts.getRawParameterValue("loopLevel" + n);
        l.panParam    = apvts.getRawParameterValue("loopPan" + n);
        l.speedParam  = apvts.getRawParameterValue("loopSpeed" + n);
        l.pitchParam  = apvts.getRawParameterValue("loopPitch" + n);
        l.moveParam   = apvts.getRawParameterValue("loopMove" + n);
        l.rateParam   = apvts.getRawParameterValue("loopMoveRate" + n);
        l.wowParam    = apvts.getRawParameterValue("loopWow" + n);
        l.regionParam = apvts.getRawParameterValue("loopRegion" + n);
    }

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

std::vector<int> NewProjectAudioProcessor::getScaleNotes(int count, int octave) const
{
    const int root = (int)std::round(scaleRootParam->load());
    const int mode = (int)std::round(scaleModeParam->load());

    std::vector<int> notes;
    int note = 12 * (octave + 1) + root;         // the root in the chosen octave (octave 4 starts at 60, middle C)
    notes.push_back(note);

    while ((int)notes.size() < count)
    {
        note = ScaleQuantiser::stepBy(note, 1, root, mode);   // next note up that is in the scale
        notes.push_back(note);
    }

    // keep the whole run inside the note sliders' range (24..96): drop it an octave at a time
    while (notes.back() > 96 && notes.front() - 12 >= 24)
        for (auto& n : notes)
            n -= 12;

    return notes;
}

juce::AudioProcessorValueTreeState::ParameterLayout
NewProjectAudioProcessor::createParameterLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> params;

    params.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ "bpm", 1 }, "BPM",
        NormalisableRange<float>(10.0f, 240.0f), 40.0f));

    // Step rate: how many sequencer steps fit in one beat. 2 = eighth notes (the old fixed value),
    // 4 = sixteenths, 1 = quarter notes. Continuous, so odd ratios are possible too.
    NormalisableRange<float> stepRateRange(0.25f, 8.0f);
    stepRateRange.setSkewForCentre(2.0f);                          // 2 sits in the middle of the slider
    params.push_back(std::make_unique<AudioParameterFloat>(
        ParameterID{ "stepsPerBeat", 1 }, "Steps Per Beat", stepRateRange, 2.0f));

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

    // Vision input mode: off = each detection triggers a note from the selected scale (original behaviour),
    // on = every tracked object id gets its own continuously drifting sine (pitch <- x, volume <- y)
    params.push_back(std::make_unique<AudioParameterBool>(
        ParameterID{ "visionDrift", 1 }, "Vision: Drifting Voices", false));

    // ---- looper ----
    params.push_back(std::make_unique<AudioParameterBool>(
        ParameterID{ "seqMute", 1 }, "Mute Sequencer", false));

    // Mute Vision: independent of Mute Sequencer. Trigger mode: detections stop triggering notes.
    // Drift mode: the drifting voices fade out.
    params.push_back(std::make_unique<AudioParameterBool>(
        ParameterID{ "visionMute", 1 }, "Mute Vision", false));

    // Record source: off = sequencer only (original behaviour), on = everything you hear (sequencer + playing loops)
    params.push_back(std::make_unique<AudioParameterBool>(
        ParameterID{ "recSource", 1 }, "Record All Output", false));

    for (int i = 0; i < numLoops; ++i)
    {
        const String n(i);
        const String name = "Loop " + String(i + 1) + " ";

        params.push_back(std::make_unique<AudioParameterBool>(
            ParameterID{ "loopOn" + n, 1 }, name + "On", false));

        // Region and offset are fractions (0..1) of the recorded clip, so they always make
        // sense whatever length was recorded. The editor shows them in seconds.
        params.push_back(std::make_unique<AudioParameterFloat>(
            ParameterID{ "loopStart" + n, 1 }, name + "Start",
            NormalisableRange<float>(0.0f, 1.0f), 0.0f));

        params.push_back(std::make_unique<AudioParameterFloat>(
            ParameterID{ "loopEnd" + n, 1 }, name + "End",
            NormalisableRange<float>(0.0f, 1.0f), 1.0f));

        params.push_back(std::make_unique<AudioParameterFloat>(
            ParameterID{ "loopOffset" + n, 1 }, name + "Offset",      // fraction of the loop REGION
            NormalisableRange<float>(0.0f, 1.0f), 0.0f));

        params.push_back(std::make_unique<AudioParameterFloat>(
            ParameterID{ "loopLevel" + n, 1 }, name + "Level",
            NormalisableRange<float>(0.0f, 1.0f), 0.8f));

        // Pan: -1 = hard left, 0 = centre (unchanged), +1 = hard right.
        params.push_back(std::make_unique<AudioParameterFloat>(
            ParameterID{ "loopPan" + n, 1 }, name + "Pan",
            NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f));

        // Playback speed: 1 = as recorded, 0.5 = half speed (an octave down), 2 = double.
        NormalisableRange<float> speedRange(0.25f, 4.0f);
        speedRange.setSkewForCentre(1.0f);                            // 1.0 sits in the middle of the slider
        params.push_back(std::make_unique<AudioParameterFloat>(
            ParameterID{ "loopSpeed" + n, 1 }, name + "Speed", speedRange, 1.0f));

        // Pitch in semitones, on top of speed. Unlike speed it does not change the loop's length.
        params.push_back(std::make_unique<AudioParameterFloat>(
            ParameterID{ "loopPitch" + n, 1 }, name + "Pitch",
            NormalisableRange<float>(-24.0f, 24.0f, 0.01f), 0.0f));

        // Movement. All of these are 0 by default, which sounds exactly as before.
        // Move: level swells and fades plus a slow drift around the stereo field.
        params.push_back(std::make_unique<AudioParameterFloat>(
            ParameterID{ "loopMove" + n, 1 }, name + "Move",
            NormalisableRange<float>(0.0f, 1.0f), 0.0f));

        // How fast things move: 0.02 Hz = a new target every ~50 s, 1 Hz = every second.
        NormalisableRange<float> rateRange(0.02f, 1.0f);
        rateRange.setSkewForCentre(0.15f);
        params.push_back(std::make_unique<AudioParameterFloat>(
            ParameterID{ "loopMoveRate" + n, 1 }, name + "Move Rate", rateRange, 0.15f));

        // Wow: slow random speed wobble (about +-0.6 % at full) plus a faint fast flutter.
        params.push_back(std::make_unique<AudioParameterFloat>(
            ParameterID{ "loopWow" + n, 1 }, name + "Wow",
            NormalisableRange<float>(0.0f, 1.0f), 0.0f));

        // Region: slides the loop's window around the clip in whole sequencer steps (up to 4 at full).
        params.push_back(std::make_unique<AudioParameterFloat>(
            ParameterID{ "loopRegion" + n, 1 }, name + "Region Move",
            NormalisableRange<float>(0.0f, 1.0f), 0.0f));
    }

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
    // A slot that just recorded "sequencer + loops" already contains its old speed, pitch, region and level,
    // so its own settings go back to neutral and the loop is switched on: it then sounds the same as the mix did.
    if (const int mask = resetMask.exchange(0))
    {
        auto setParam = [this](const juce::String& id, float value)
        {
            if (auto* p = apvts.getParameter(id))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost(p->convertTo0to1(value));
                p->endChangeGesture();
            }
        };

        for (int i = 0; i < numLoops; ++i)
            if (mask & (1 << i))
            {
                const juce::String n(i);
                setParam("loopStart" + n, 0.0f);
                setParam("loopEnd" + n, 1.0f);
                setParam("loopOffset" + n, 0.0f);
                setParam("loopSpeed" + n, 1.0f);
                setParam("loopPitch" + n, 0.0f);
                setParam("loopLevel" + n, 1.0f);
                setParam("loopPan" + n, 0.0f);
                setParam("loopMove" + n, 0.0f);          // the bounce already contains the movement
                setParam("loopWow" + n, 0.0f);
                setParam("loopRegion" + n, 0.0f);
                setParam("loopOn" + n, 1.0f);
            }
    }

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

    // Looper: allocate the clip buffers here so the audio thread never allocates.
    // prepareToPlay also runs when the output device or sample rate changes, so recorded clips are KEPT:
    // same rate -> untouched, different rate -> resampled so they still play at the right speed and pitch.
    const int newCapacity = (int)(sampleRate * maxLoopSeconds);

    for (auto& l : loops)
    {
        if (l.recordedLen > 0 && loopSampleRate > 0.0 && l.buffer.getNumSamples() > 0)
        {
            if (loopSampleRate != sampleRate)
            {
                const int newLen = juce::jmin(newCapacity,
                                              (int)std::round((double)l.recordedLen * sampleRate / loopSampleRate));
                juce::AudioBuffer<float> resampled(2, newCapacity);
                resampled.clear();

                for (int c = 0; c < 2; ++c)
                {
                    juce::LagrangeInterpolator interpolator;
                    interpolator.process(loopSampleRate / sampleRate, l.buffer.getReadPointer(c),
                                         resampled.getWritePointer(c), newLen, l.recordedLen, 0);
                }

                l.buffer = std::move(resampled);
                l.recordedLen = newLen;
                l.recordedSeconds = (float)(newLen / sampleRate);
            }
        }
        else
        {
            l.buffer.setSize(2, newCapacity);
            l.buffer.clear();
            l.recordedLen = 0;
            l.recordedSeconds = 0.0f;
        }

        l.pos = 0.0;
        l.wasPlaying = false;                    // the sequencer restarts at step 1 here, so the loops restart with it
        l.neutral = false;
        l.grainsActive = false;
    }
    loopSampleRate = sampleRate;

    recordSlot = -1;                             // a take in progress is abandoned (its slot keeps its old clip)
    activeRecSlot = -1;
    recWritePos = 0;
    recordElapsed = 0.0f;
    if (recScratch.getNumSamples() != newCapacity)
        recScratch.setSize(2, newCapacity);
    recScratch.clear();
    recAllTake = false;
    recState = 0;
    recPhase = 0;
    recStopPending = false;
    recLastBoundary = 0;
    cycleStartInBlock = -1;

    for (auto& v : driftVoices)
    {
        v.phase = 0.0;
        v.wasAlive = false;

        v.freq.reset(sampleRate, DriftVoices::pitchGlideSeconds);
        v.freq.setCurrentAndTargetValue(440.0f);

        v.gain.reset(sampleRate, DriftVoices::gainGlideSeconds);
        v.gain.setCurrentAndTargetValue(0.0f);
    }
    driftVoicesSounding = 0;

    driftBuffer.setSize(2, samplesPerBlock);
    driftBuffer.clear();
    driftReverb.setSampleRate(currentSampleRate);
    driftReverb.setParameters(reverbParams);
    driftReverb.reset();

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

void NewProjectAudioProcessor::renderDriftVoices(int numSamples, bool enabled)
{
    // Always start from silence: the looper adds this buffer back in every block
    if (numSamples > driftBuffer.getNumSamples())
        return;                                  // host gave a bigger block than it promised: skip rather than allocate

    driftBuffer.clear(0, numSamples);

    const uint32_t now = juce::Time::getMillisecondCounter();

    int activeList[VisionReceiver::maxTracks];
    int numActive = 0;

    for (int i = 0; i < VisionReceiver::maxTracks; ++i)
    {
        const auto& track = visionReceiver.getTrack(i);
        auto& v = driftVoices[(size_t)i];

        const bool alive = enabled && track.isAlive(now);

        if (alive)
        {
            const float tx = track.x.load();
            const float ty = track.y.load();

            const float note   = juce::jmap(tx, DriftVoices::minNote, DriftVoices::maxNote);
            const float freqHz = 440.0f * std::pow(2.0f, (note - 69.0f) / 12.0f);     // fractional MIDI note -> Hz

            const float volume = DriftVoices::invertY ? 1.0f - ty : ty;
            const float gain   = volume * volume * DriftVoices::voiceGain;             // squared = feels more even

            // A voice starting from silence jumps straight to its pitch instead of gliding from
            // wherever the previous object left it. A voice still fading out glides as normal.
            if (! v.wasAlive && v.gain.getCurrentValue() < 0.0001f)
                v.freq.setCurrentAndTargetValue(freqHz);
            else
                v.freq.setTargetValue(freqHz);

            v.gain.setTargetValue(gain);
        }
        else
        {
            v.gain.setTargetValue(0.0f);        // fade out (also what happens when muted or the mode is switched off)
        }

        v.wasAlive = alive;

        // Fully faded out and not tracked: nothing to render
        if (! alive && ! v.gain.isSmoothing() && v.gain.getCurrentValue() < 0.00001f)
        {
            v.gain.setCurrentAndTargetValue(0.0f);
            continue;
        }

        activeList[numActive++] = i;
    }

    driftVoicesSounding.store(numActive);

    if (numActive > 0)
    {
        float* left  = driftBuffer.getWritePointer(0);
        float* right = driftBuffer.getWritePointer(1);

        for (int n = 0; n < numSamples; ++n)
        {
            float sum = 0.0f;

            for (int k = 0; k < numActive; ++k)
            {
                auto& v = driftVoices[(size_t)activeList[k]];

                const float f = v.freq.getNextValue();
                const float g = v.gain.getNextValue();

                v.phase += (double)f / currentSampleRate;
                if (v.phase >= 1.0)
                    v.phase -= 1.0;

                sum += g * std::sin(juce::MathConstants<float>::twoPi * (float)v.phase);
            }

            sum = std::tanh(sum);                   // soft limiter so lots of voices can't clip

            left[n]  = sum;
            right[n] = sum;
        }
    }

    // The drifting voices have their own reverb, run every block so a tail rings out after the voices stop
    driftReverb.setParameters(reverbParams);        // same room / mix as the sequencer's (set earlier this block)
    driftReverb.processStereo(driftBuffer.getWritePointer(0), driftBuffer.getWritePointer(1), numSamples);
}

void NewProjectAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    auto totalNumOutputChannels = getTotalNumOutputChannels();
    auto numSamples = buffer.getNumSamples();

    int seqLength = (int)*apvts.getRawParameterValue("length");
    float drift = *apvts.getRawParameterValue("drift");

    bpm = *apvts.getRawParameterValue("bpm");
    stepsPerBeat = (double)apvts.getRawParameterValue("stepsPerBeat")->load();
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
    cycleStartInBlock = -1;                         // set below when step 1 begins in this block

    // Close the sampler note that is currently held (if any) at this sample position
    auto releaseHeldNote = [this](int offset)
    {
        if (heldNote >= 0)
        {
            seqMidi.addEvent(juce::MidiMessage::noteOff(1, heldNote), offset);
            heldNote = -1;
        }
    };

    // Start a note right now, outside the step clock (same voice path the steps use)
    auto triggerNote = [&](int note, int offset)
    {
        if (useSampler)
            releaseHeldNote(offset);

        phaseIncrement = juce::MidiMessage::getMidiNoteInHertz(note) / currentSampleRate;
        adsr.noteOn();
        gateOpen = true;

        if (useSampler)
        {
            seqMidi.addEvent(juce::MidiMessage::noteOn(1, note, sampleVelocity), offset);
            heldNote = note;
        }
    };

    // ---- vision: a new detection from the tracker plays a note ----
    // x (0..1, left to right) picks the pitch over two octaves (C3..C5), snapped to the chosen scale.
    // A short cooldown stops 30 detections a second turning into a buzz.
    int visionTriggerSample = -1;
    int visionNote = 60;

    // (Skipped while "Vision: Drifting Voices" is on: the drifting voices below take over instead.)
    const bool visionDriftMode = visionDriftParam->load() >= 0.5f;
    const bool visionMuted     = visionMuteParam->load() >= 0.5f;

    const uint32_t visionCount = visionReceiver.messageCount.load();
    if (visionCount != lastVisionCount)
    {
        lastVisionCount = visionCount;      // still tracked in drift mode, so switching back never fires a stale trigger

        if (! visionDriftMode && ! visionMuted && visionCooldown <= 0)
        {
            const float vx = juce::jlimit(0.0f, 1.0f, visionReceiver.x.load());
            visionNote = juce::jlimit(0, 127, quantiseNote(48 + (int)std::round(vx * 24.0f)));
            visionTriggerSample = 0;
            visionCooldown = (int)(0.15 * currentSampleRate);
        }
    }
    visionCooldown = juce::jmax(0, visionCooldown - numSamples);

    // My Loop
    for (int i = 0; i < buffer.getNumSamples(); ++i) {
        if (i == visionTriggerSample)
        {
            triggerNote(visionNote, i);
            visionHold = juce::jmax(1, (int)(samplesPerStep * gateLength));
        }
        else if (visionHold > 0 && --visionHold == 0)     // the vision note's own gate runs out
        {
            adsr.noteOff();
            gateOpen = false;

            if (useSampler)
                releaseHeldNote(i);
        }

        if (samplesIntoStep >= samplesPerStep) {
            samplesIntoStep -= samplesPerStep;
            syncFromParams();                       // pick up manual slider moves first

            int next = currentStep + 1;
            if (next >= seqLength)
            {
                next = 0;
                if (cycleStartInBlock < 0)
                    cycleStartInBlock = i;          // the looper locks takes to this sample
                mutateSequence(seqLength, drift);   // a full cycle just finished
            }
            currentStep = next;
            visionHold = 0;                         // the sequencer takes over from any vision note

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

        if (gateOpen && visionHold <= 0 && samplesIntoStep >= samplesPerStep * gateLength) {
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

    // Drifting voices (vision toggle on, vision not muted) are rendered separately with their own reverb.
    // processLooper mixes them in right after the sequencer mute, so Mute Seq never silences them.
    renderDriftVoices(numSamples, visionDriftMode && ! visionMuted);

    // The sequencer's finished output (after reverb) is recorded here, then the loops are added on top
    processLooper(buffer);
    
}

double NewProjectAudioProcessor::getSequencerCycleSeconds() const
{
    const double b = (double)apvts.getRawParameterValue("bpm")->load();
    const int len = (int)apvts.getRawParameterValue("length")->load();
    const double spb = (double)apvts.getRawParameterValue("stepsPerBeat")->load();
    return (b > 0.0 && spb > 0.0) ? len * 60.0 / b / spb : 0.0;
}

//==============================================================================
// Looper
//
// 1. RECORD: while a slot is being recorded, the sequencer's finished output is copied into that
//    slot's buffer. It stops when the user presses Stop, or when the buffer is full. Only the
//    sequencer is recorded (the loops are added afterwards), so a loop never records itself.
// 2. LOOP:   every slot with "Loop on" plays a region [start, end] of its clip round and round,
//    added on top of the live sequencer. Each slot runs on its own clock at its own speed, so
//    unless the periods are in a simple ratio they slide against each other (phasing).
//    The offset is where in the region playback begins each time that loop (re)starts.
void NewProjectAudioProcessor::processLooper(juce::AudioBuffer<float>& buffer)
{
    const int numSamples = buffer.getNumSamples();
    const int numCh = buffer.getNumChannels();

    if (numCh == 0 || loops[0].buffer.getNumSamples() == 0)
        return;                                  // prepareToPlay hasn't run yet

    // ---- recording: takes are locked to the sequencer cycle ----
    // Pressing Record arms the slot; the take starts on the next step 1. Pressing Stop lets the cycle
    // finish and ends the take on the following step 1, so the clip is a whole number of cycles and
    // plays back exactly in step with the sequencer.
    const int target = juce::jlimit(-1, numLoops - 1, recordSlot.load());
    const int boundary = cycleStartInBlock;      // first sample of a new cycle in this block, or -1
    int recFrom = 0, recTo = 0;                  // the part of this block that goes into the clip
    int finishLen = -1;                          // >= 0: the take ends this block, with this many samples
    int justFinished = -1;                       // slot whose take ended this block (it starts playing at `boundary`)
    int justFinishedFrom = 0;

    if (recPhase == 0 && target >= 0)
    {
        activeRecSlot = target;                  // armed: wait for step 1
        recPhase = 1;
        recState.store(1);
    }
    else if (recPhase == 1 && target != activeRecSlot)
    {
        recPhase = 0;                            // cancelled before it began
        activeRecSlot = -1;
        recState.store(0);
    }

    if (recPhase == 1 && boundary >= 0)          // step 1 arrived: the take begins here
    {
        recAllTake = recSourceParam->load() > 0.5f;   // the source is fixed for the whole take
        recWritePos = 0;                         // the slot's old clip stays as it is until the take finishes
        recLastBoundary = 0;
        recStopPending = false;
        recPhase = 2;
        recState.store(2);
        recFrom = boundary;
        recTo = numSamples;
    }
    else if (recPhase == 2)
    {
        if (target != activeRecSlot && !recStopPending)
        {
            recStopPending = true;               // finish the cycle in progress
            recState.store(3);
        }

        recFrom = 0;
        recTo = numSamples;

        if (boundary >= 0)
        {
            if (recStopPending)
            {
                recTo = boundary;                // the take ends exactly where step 1 begins
                finishLen = recWritePos + boundary;
            }
            else
                recLastBoundary = recWritePos + boundary;   // clip position of this cycle start
        }
    }

    auto recordThisBlock = [&]()
    {
        if (recPhase != 2)
            return;

        const int slot = activeRecSlot;
        auto& rec = loops[(size_t)slot];
        const int capacity = recScratch.getNumSamples();
        const int n = juce::jmin(recTo - recFrom, capacity - recWritePos);

        if (n > 0)
        {
            for (int c = 0; c < 2; ++c)
                recScratch.copyFrom(c, recWritePos, buffer, juce::jmin(c, numCh - 1), recFrom, n);
            recWritePos += n;
        }

        recordElapsed.store((float)(recWritePos / currentSampleRate));

        if (finishLen < 0 && recWritePos >= capacity)    // buffer full: keep only whole cycles
        {
            finishLen = recLastBoundary > 0 ? recLastBoundary : capacity;
            int expected = slot;
            recordSlot.compare_exchange_strong(expected, -1);
        }

        if (finishLen >= 0)                      // the take is over: publish the clip
        {
            std::swap(rec.buffer, recScratch);   // the new take replaces the old clip (no allocation, just a swap)
            rec.recordedLen = juce::jmin(finishLen, recWritePos);
            rec.recordedSeconds.store((float)(rec.recordedLen / currentSampleRate));
            rec.wasPlaying = false;              // it starts again from its offset...

            if (recAllTake)                      // a bounce of everything heard: neutral settings, loop on
            {
                rec.neutral = true;
                resetMask.fetch_or(1 << slot);
            }
            recordElapsed.store(0.0f);

            justFinished = slot;                 // ...at the sample where the cycle began
            justFinishedFrom = (boundary >= 0) ? boundary : 0;

            recPhase = 0;
            recStopPending = false;
            activeRecSlot = -1;
            recState.store(0);
        }
    };

    // Source "sequencer": copied now, before muting and before any loop is added.
    // Source "all": copied after the loops are mixed in (see below), so it is what you hear. This includes
    // the slot's own old clip, which keeps playing until the new take replaces it (a true bounce).
    // The source is fixed when the take starts, so flipping the toggle mid-take does nothing.
    const bool recordAll = (recPhase == 2) ? recAllTake : (recSourceParam->load() > 0.5f);

    if (!recordAll)
        recordThisBlock();

    // optionally silence the sequencer so the loops can be heard on their own
    if (seqMuteParam->load() > 0.5f)
        buffer.clear();

    // Vision (drifting voices) comes in after the sequencer mute, so the two mutes are independent.
    // Because this is after the "sequencer" recording point, drifting voices are captured only when
    // the record source is "Seq + Loops" (what you hear), not in sequencer-only takes.
    if (numSamples <= driftBuffer.getNumSamples())
        for (int c = 0; c < juce::jmin(numCh, driftBuffer.getNumChannels()); ++c)
            buffer.addFrom(c, 0, driftBuffer, c, 0, numSamples);

    // ---- movement: advance each loop's slow random movers once per block ----
    // The new values are ramped across the block in playSlot, so there are no zipper clicks.
    auto updateMods = [&](LoopSlot& l)
    {
        l.levelGain0 = l.levelGain1;
        l.panL0 = l.panL1;
        l.panR0 = l.panR1;
        l.speedMod0 = l.speedMod1;

        const float move   = l.neutral ? 0.0f : l.moveParam->load();
        const float wow    = l.neutral ? 0.0f : l.wowParam->load();
        const float region = l.neutral ? 0.0f : l.regionParam->load();
        const double rate  = (double)l.rateParam->load();

        // Static pan from the Pan slider. Constant-power law, centre = unity on both sides; panning
        // turns the far side down and the near side stays at full level (same law as the movement pan).
        const float panSet = l.neutral ? 0.0f : juce::jlimit(-1.0f, 1.0f, l.panParam->load());
        const float panTheta = (panSet + 1.0f) * juce::MathConstants<float>::pi * 0.25f;
        const float setL = juce::jmin(1.0f, 1.41421356f * std::cos(panTheta));
        const float setR = juce::jmin(1.0f, 1.41421356f * std::sin(panTheta));

        if (move > 0.0f)
        {
            // level only ever dips below the Loop level slider, never above it
            const float u = 0.5f + 0.5f * l.mvLevel.next(numSamples, rate, currentSampleRate);
            l.levelGain1 = 1.0f - 0.85f * move * u;

            // pan: the far side is turned down, the near side stays at full level
            const float p = 0.9f * move * l.mvPan.next(numSamples, rate * 0.7, currentSampleRate);
            const float theta = (p + 1.0f) * juce::MathConstants<float>::pi * 0.25f;
            l.panL1 = setL * juce::jmin(1.0f, 1.41421356f * std::cos(theta));
            l.panR1 = setR * juce::jmin(1.0f, 1.41421356f * std::sin(theta));
        }
        else
        {
            l.levelGain1 = 1.0f;
            l.panL1 = setL;
            l.panR1 = setR;
        }

        if (wow > 0.0f)
        {
            l.flutterPhase += juce::MathConstants<float>::twoPi * 6.5f * (float)numSamples / (float)currentSampleRate;
            if (l.flutterPhase > juce::MathConstants<float>::twoPi)
                l.flutterPhase -= juce::MathConstants<float>::twoPi;

            const float slow = l.mvWow.next(numSamples, rate * 1.6, currentSampleRate);
            l.speedMod1 = wow * (0.006f * slow + 0.0012f * std::sin(l.flutterPhase));
        }
        else
            l.speedMod1 = 0.0f;

        l.regionSteps = region > 0.0f
                      ? (int)std::lround(region * 4.0f * l.mvRegion.next(numSamples, rate * 0.35, currentSampleRate))
                      : 0;
    };

    // ---- playback of one slot, from sample `fromSample` of this block onwards ----
    auto playSlot = [&](int s, int fromSample, int toSample)
    {
        auto& l = loops[(size_t)s];

        // A freshly baked clip plays with neutral settings until the message thread has put the sliders there too
        if (l.neutral
            && l.onParam->load() > 0.5f && l.startParam->load() < 0.001f && l.endParam->load() > 0.999f
            && l.offsetParam->load() < 0.001f && std::abs(l.speedParam->load() - 1.0f) < 0.001f
            && std::abs(l.pitchParam->load()) < 0.001f && std::abs(l.levelParam->load() - 1.0f) < 0.001f
            && std::abs(l.panParam->load()) < 0.001f
            && l.moveParam->load() < 0.001f && l.wowParam->load() < 0.001f && l.regionParam->load() < 0.001f)
            l.neutral = false;

        const bool neutral = l.neutral;
        auto param = [neutral](std::atomic<float>* p, float neutralValue) { return neutral ? neutralValue : p->load(); };

        if ((!neutral && l.onParam->load() < 0.5f) || l.recordedLen < 64)
        {
            l.wasPlaying = false;                // next time it plays it starts again from the offset
            return;
        }

        int start = (int)(param(l.startParam, 0.0f) * (float)l.recordedLen);
        int end   = (int)(param(l.endParam, 1.0f)   * (float)l.recordedLen);
        if (start > end)
            std::swap(start, end);

        end = juce::jlimit(0, l.recordedLen, end);
        start = juce::jlimit(0, end, start);

        if (end - start < 64)                    // keep the region at least a few samples long
        {
            end = juce::jmin(l.recordedLen, start + 64);
            start = end - 64;
        }

        const int len = end - start;
        const double speed = juce::jlimit(0.25, 4.0, (double)param(l.speedParam, 1.0f));

        if (!l.wasPlaying)
        {
            l.pos = (double)param(l.offsetParam, 0.0f) * (double)len;
            l.shiftSamples = (int)std::lround((double)l.regionSteps * samplesPerStep);
            l.wasPlaying = true;
            l.grainsActive = false;              // pitch grains start again from the playhead
        }

        while (l.pos >= (double)len)             // the region may have been shortened while playing
            l.pos -= (double)len;

        const int fade = juce::jmin(len / 2, (int)(0.002 * currentSampleRate));  // 2 ms fades hide the loop seam without softening the first note
        const float level = param(l.levelParam, 1.0f);
        const float* src[2] = { l.buffer.getReadPointer(0), l.buffer.getReadPointer(1) };

        // Pitch shifts the sound WITHOUT changing the loop's length (speed is the tape control that
        // changes both). Two overlapping Hann-windowed grains read the clip at speed * pitch ratio and
        // are restarted from the loop's playhead every half grain. At 0 semitones it is bypassed.
        const float semitones = param(l.pitchParam, 0.0f);
        const bool shifting = std::abs(semitones) > 0.001f;
        const double pitchRatio = std::pow(2.0, (double)semitones / 12.0);
        const int grainLen = juce::jmax(64, (int)(0.06 * currentSampleRate));   // 60 ms grains
        const int hop = grainLen / 2;

        if (shifting && !l.grainsActive)         // pitch just switched on
        {
            l.grains[0] = { l.pos, 0 };
            l.grains[1] = { l.pos, -hop };       // starts half a grain later
            l.grainsActive = true;
        }
        else if (!shifting)
            l.grainsActive = false;

        // Region movement: the window slides round the clip (circularly) by `shift` samples, a whole number of
        // sequencer steps. It only changes at the loop seam, so the loop length (and its timing) never changes.
        const int N = l.recordedLen;
        int shift = l.shiftSamples;
        auto computeBase = [&]() { int b = (start + shift) % N; return b < 0 ? b + N : b; };
        int base = computeBase();

        // linear-interpolated read at a position inside the region (0..len), wrapping at the end
        auto readAt = [&](const float* d, double p)
        {
            const int i0 = (int)p;
            const float frac = (float)(p - (double)i0);
            const int i1 = (i0 + 1 >= len) ? 0 : i0 + 1;
            int a0 = base + i0;  if (a0 >= N) a0 -= N;
            int a1 = base + i1;  if (a1 >= N) a1 -= N;
            return d[a0] + frac * (d[a1] - d[a0]);
        };

        auto wrapPos = [len](double p)
        {
            while (p >= (double)len) p -= (double)len;
            while (p < 0.0)          p += (double)len;
            return p;
        };

        const bool doPan = numCh >= 2;
        const float invBlock = 1.0f / (float)juce::jmax(1, numSamples);

        for (int i = fromSample; i < toSample; ++i)
        {
            const float t = (float)i * invBlock;                  // 0..1 across the block
            const double spd = speed * (1.0 + (double)(l.speedMod0 + (l.speedMod1 - l.speedMod0) * t));
            const float moveGain = (l.levelGain0 + (l.levelGain1 - l.levelGain0) * t) * level;
            const float gainL = doPan ? l.panL0 + (l.panL1 - l.panL0) * t : 1.0f;
            const float gainR = doPan ? l.panR0 + (l.panR1 - l.panR0) * t : 1.0f;

            float g = 1.0f;
            if (fade > 0)
                g = juce::jmin(1.0f, (float)l.pos / (float)fade, ((float)len - (float)l.pos) / (float)fade);

            double rp[2] = { 0.0, 0.0 };         // where each grain reads
            float  w[2]  = { 0.0f, 0.0f };       // each grain's window weight

            if (shifting)
            {
                for (size_t k = 0; k < 2; ++k)
                {
                    auto& gr = l.grains[k];

                    if (gr.age < 0 || gr.age >= grainLen)    // waiting, or finished: (re)start at the playhead
                    {
                        gr.readPos = l.pos;
                        if (gr.age >= grainLen)
                            gr.age = 0;
                    }

                    rp[k] = wrapPos(gr.readPos);
                    w[k] = gr.age >= 0
                         ? 0.5f - 0.5f * std::cos(juce::MathConstants<float>::twoPi * (float)gr.age / (float)grainLen)
                         : 0.0f;
                }
            }

            for (int c = 0; c < numCh; ++c)
            {
                const float* d = src[juce::jmin(c, 1)];
                const float v = shifting ? w[0] * readAt(d, rp[0]) + w[1] * readAt(d, rp[1])
                                         : readAt(d, l.pos);
                buffer.addSample(c, i, g * moveGain * (c == 0 ? gainL : (c == 1 ? gainR : 1.0f)) * v);
            }

            if (shifting)
                for (auto& gr : l.grains)
                {
                    gr.readPos += spd * pitchRatio;
                    ++gr.age;
                }

            l.pos += spd;
            if (l.pos >= (double)len)
            {
                l.pos -= (double)len;                             // loop seam: a good moment to slide the region

                const int newShift = (int)std::lround((double)l.regionSteps * samplesPerStep);
                if (newShift != l.shiftSamples)
                {
                    l.shiftSamples = shift = newShift;
                    base = computeBase();

                    if (shifting)                                 // restart the pitch grains from the new position
                    {
                        l.grains[0] = { l.pos, 0 };
                        l.grains[1] = { l.pos, -hop };
                    }
                }
            }
        }
    };

    for (auto& l : loops)
        updateMods(l);

    // ---- playback: add every active loop on top ----
    for (int s = 0; s < numLoops; ++s)
    {
        if (s == justFinished)
            continue;                            // started below, at the exact sample its take ended

        if (recPhase == 2 && s == activeRecSlot)
        {
            if (!recordAll)
            {
                loops[(size_t)s].wasPlaying = false;   // sequencer-only take: this slot is silent while it records
                continue;
            }

            // bounce: the slot's old clip keeps playing and is recorded, up to the sample where the take ends
            playSlot(s, 0, finishLen >= 0 ? recTo : numSamples);
            continue;
        }

        playSlot(s, 0, numSamples);
    }

    if (recordAll)
        recordThisBlock();                       // sequencer + every playing loop, as heard

    // a take that just ended starts looping at the sample where its last cycle ended, in step with the sequencer
    if (justFinished >= 0)
        playSlot(justFinished, justFinishedFrom, numSamples);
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
