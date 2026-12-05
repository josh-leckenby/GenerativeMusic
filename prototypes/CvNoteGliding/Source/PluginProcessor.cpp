#include "PluginProcessor.h"
#include "PluginEditor.h"

//==============================================================================
CvNoteGlidingAudioProcessor::CvNoteGlidingAudioProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
}

CvNoteGlidingAudioProcessor::~CvNoteGlidingAudioProcessor()
{
}

const juce::String CvNoteGlidingAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool CvNoteGlidingAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

//==============================================================================
void CvNoteGlidingAudioProcessor::prepareToPlay (double sampleRate, int /*samplesPerBlock*/)
{
    currentSampleRate = sampleRate;

    for (auto& v : voices)
    {
        v.phase = 0.0;
        v.wasAlive = false;

        v.freq.reset (sampleRate, pitchGlideSeconds);
        v.freq.setCurrentAndTargetValue (440.0f);

        v.gain.reset (sampleRate, gainGlideSeconds);
        v.gain.setCurrentAndTargetValue (0.0f);
    }
}

void CvNoteGlidingAudioProcessor::releaseResources()
{
}

//==============================================================================
void CvNoteGlidingAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& /*midi*/)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples  = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();

    buffer.clear();

    if (numChannels == 0)
        return;

    float* out = buffer.getWritePointer (0);    // mix mono here, copy to other channels at the end
    const uint32_t now = juce::Time::getMillisecondCounter();
    int sounding = 0;

    for (int i = 0; i < VisionReceiver::maxTracks; ++i)
    {
        const auto& track = visionReceiver.getTrack (i);
        auto& v = voices[(size_t) i];

        const bool alive = track.isAlive (now);

        if (alive)
        {
            const float x = track.x.load();
            const float y = track.y.load();

            const float note   = juce::jmap (x, minNote, maxNote);
            const float freqHz = 440.0f * std::pow (2.0f, (note - 69.0f) / 12.0f);   // fractional MIDI note -> Hz

            const float volume = invertY ? 1.0f - y : y;
            const float gain   = volume * volume * voiceGain;                           // squared = feels more even

            // A voice that is starting from silence jumps straight to its pitch instead of gliding from
            // wherever the previous object left it. A voice still fading out glides as normal.
            if (! v.wasAlive && v.gain.getCurrentValue() < 0.0001f)
                v.freq.setCurrentAndTargetValue (freqHz);
            else
                v.freq.setTargetValue (freqHz);

            v.gain.setTargetValue (gain);
        }
        else
        {
            v.gain.setTargetValue (0.0f);       // fade out
        }

        v.wasAlive = alive;

        // Fully faded out and not tracked: nothing to render
        if (! alive && ! v.gain.isSmoothing() && v.gain.getCurrentValue() < 0.00001f)
        {
            v.gain.setCurrentAndTargetValue (0.0f);
            continue;
        }

        ++sounding;

        for (int n = 0; n < numSamples; ++n)
        {
            const float f = v.freq.getNextValue();
            const float g = v.gain.getNextValue();

            v.phase += (double) f / currentSampleRate;
            if (v.phase >= 1.0)
                v.phase -= 1.0;

            out[n] += g * std::sin (juce::MathConstants<float>::twoPi * (float) v.phase);
        }
    }

    // Soft limiter so lots of voices at once can't clip
    for (int n = 0; n < numSamples; ++n)
        out[n] = std::tanh (out[n]);

    for (int ch = 1; ch < numChannels; ++ch)
        buffer.copyFrom (ch, 0, buffer, 0, 0, numSamples);

    soundingVoices.store (sounding);
}

//==============================================================================
juce::AudioProcessorEditor* CvNoteGlidingAudioProcessor::createEditor()
{
    return new CvNoteGlidingAudioProcessorEditor (*this);
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new CvNoteGlidingAudioProcessor();
}
