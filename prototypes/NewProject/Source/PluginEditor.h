/*
  ==============================================================================

    This file contains the basic framework code for a JUCE plugin editor.

  ==============================================================================
*/

#pragma once

#include <JuceHeader.h>
#include "PluginProcessor.h"

//==============================================================================
/**
*/
class NewProjectAudioProcessorEditor  : public juce::AudioProcessorEditor,
                                        private juce::Timer     
{
public:
    NewProjectAudioProcessorEditor (NewProjectAudioProcessor&);
    ~NewProjectAudioProcessorEditor() override;

    //==============================================================================
    void paint (juce::Graphics&) override;
    void resized() override;

    void timerCallback() override;

private:
    // This reference is provided as a quick way for your editor to
    // access the processor object that created it.
    NewProjectAudioProcessor& audioProcessor;

    juce::Slider bpmSlider, gateSlider, attackSlider, decaySlider, sustainSlider, releaseSlider, roomSlider, wetSlider, lengthSlider, driftSlider;
    std::array<juce::Slider, NewProjectAudioProcessor::numSteps> noteSliders, probSliders;

    using Attachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    std::unique_ptr<Attachment> bpmAttach, gateAttach, attackAttach, decayAttach, sustainAttach, releaseAttach, roomAttach, wetAttach, lengthAttach, driftAttach;

    std::array<std::unique_ptr<Attachment>, NewProjectAudioProcessor::numSteps> noteAttach, probAttach;

    juce::Label bpmLabel, gateLabel, attackLabel, decayLabel, sustainLabel, releaseLabel, roomLabel, wetLabel, lengthLabel, driftLabel;

    // voicing dropdown
    juce::ComboBox voicingBox;
    juce::Label voicingLabel;
    std::unique_ptr<ComboAttachment> voicingAttach;

    // scale dropdowns: root note + scale/mode
    juce::ComboBox scaleRootBox, scaleModeBox;
    juce::Label scaleLabel;
    std::unique_ptr<ComboAttachment> scaleRootAttach, scaleModeAttach;

    // "set all notes" row: pick a note, press the button, every step slider jumps to it
    juce::ComboBox setAllBox;
    juce::TextButton setAllButton { "Set all" };
    juce::Label setAllLabel;

    juce::Rectangle<int> gridArea;
    int lastDrawnStep = -2;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NewProjectAudioProcessorEditor)
};
