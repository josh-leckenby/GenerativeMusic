#include "PluginProcessor.h"
#include "PluginEditor.h"

CvNoteGlidingAudioProcessorEditor::CvNoteGlidingAudioProcessorEditor (CvNoteGlidingAudioProcessor& p)
    : AudioProcessorEditor (&p), audioProcessor (p)
{
    setSize (560, 420);
    startTimerHz (30);
}

CvNoteGlidingAudioProcessorEditor::~CvNoteGlidingAudioProcessorEditor()
{
    stopTimer();
}

void CvNoteGlidingAudioProcessorEditor::timerCallback()
{
    repaint();
}

void CvNoteGlidingAudioProcessorEditor::resized()
{
    frameArea = getLocalBounds().reduced (20).withTrimmedTop (30);
}

void CvNoteGlidingAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff15171c));

    const auto& receiver = audioProcessor.getVisionReceiver();

    // Header
    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (15.0f));

    juce::String status = receiver.isConnected()
        ? "Listening on UDP " + juce::String (VisionReceiver::oscPort)
        : "COULD NOT OPEN UDP " + juce::String (VisionReceiver::oscPort);

    g.drawText (status + "   |   voices sounding: " + juce::String (audioProcessor.getNumSoundingVoices()),
                getLocalBounds().reduced (20).removeFromTop (24),
                juce::Justification::centredLeft);

    // Frame (same layout as the video: x left->right, y top->bottom)
    g.setColour (juce::Colour (0xff2a2e38));
    g.fillRect (frameArea);
    g.setColour (juce::Colour (0xff4a5060));
    g.drawRect (frameArea, 1);

    const uint32_t now = juce::Time::getMillisecondCounter();

    for (int i = 0; i < VisionReceiver::maxTracks; ++i)
    {
        const auto& t = receiver.getTrack (i);

        if (! t.isAlive (now))
            continue;

        const float x = t.x.load();
        const float y = t.y.load();
        const float volume = CvNoteGlidingAudioProcessor::invertY ? 1.0f - y : y;

        const float px = (float) frameArea.getX() + x * (float) frameArea.getWidth();
        const float py = (float) frameArea.getY() + y * (float) frameArea.getHeight();
        const float r  = 5.0f + 12.0f * volume;          // bigger dot = louder

        g.setColour (juce::Colour::fromHSV ((float) (t.id.load() % 12) / 12.0f, 0.7f, 1.0f, 0.9f));
        g.fillEllipse (px - r, py - r, r * 2.0f, r * 2.0f);

        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (juce::String (t.id.load()),
                    juce::Rectangle<float> (px - 20.0f, py - r - 16.0f, 40.0f, 14.0f),
                    juce::Justification::centred);
    }
}
