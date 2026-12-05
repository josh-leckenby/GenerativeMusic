#pragma once

#include <JuceHeader.h>
#include "PluginProcessor.h"

//==============================================================================
// Minimal monitor window: draws each tracked object as a dot where the tracker sees it,
// so you can check the OSC link is working and what the voices are doing.
class CvNoteGlidingAudioProcessorEditor : public juce::AudioProcessorEditor,
                                       private juce::Timer
{
public:
    CvNoteGlidingAudioProcessorEditor (CvNoteGlidingAudioProcessor&);
    ~CvNoteGlidingAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void timerCallback() override;

private:
    CvNoteGlidingAudioProcessor& audioProcessor;
    juce::Rectangle<int> frameArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CvNoteGlidingAudioProcessorEditor)
};
