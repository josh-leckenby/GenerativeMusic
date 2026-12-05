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

    juce::Slider bpmSlider, stepsSlider, gateSlider, attackSlider, decaySlider, sustainSlider, releaseSlider, roomSlider, wetSlider, lengthSlider, driftSlider;
    std::array<juce::Slider, NewProjectAudioProcessor::numSteps> noteSliders, probSliders;

    using Attachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    std::unique_ptr<Attachment> bpmAttach, stepsAttach, gateAttach, attackAttach, decayAttach, sustainAttach, releaseAttach, roomAttach, wetAttach, lengthAttach, driftAttach;

    std::array<std::unique_ptr<Attachment>, NewProjectAudioProcessor::numSteps> noteAttach, probAttach;

    juce::Label bpmLabel, stepsLabel, gateLabel, attackLabel, decayLabel, sustainLabel, releaseLabel, roomLabel, wetLabel, lengthLabel, driftLabel;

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
    juce::ComboBox scaleOctaveBox;                            // octave the scale starts in (item id = octave number)
    juce::TextButton setScaleButton { "Set 1-7 to scale" };   // steps 1-7 become the scale, step 8 is left alone
    juce::Label setAllLabel;

    // looper: pick which loop's controls are shown, then record / on / region / offset / level / speed
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    int selectedLoop = 0;
    std::array<juce::TextButton, NewProjectAudioProcessor::numLoops> loopSelectButtons;

    juce::TextButton recordButton { "Record" };
    juce::ToggleButton loopOnButton { "Loop on" }, seqMuteButton { "Mute seq" }, visionMuteButton { "Mute vision" };
    std::unique_ptr<ButtonAttachment> loopOnAttach, seqMuteAttach, visionMuteAttach, recSourceAttach;
    juce::TextButton recSourceButton { "Rec: Sequencer" };   // toggles: sequencer only <-> sequencer + loops

    juce::Slider loopStartSlider, loopEndSlider, loopOffsetSlider, loopLevelSlider, loopPanSlider, loopSpeedSlider, loopPitchSlider;
    juce::Slider loopMoveSlider, loopRateSlider, loopWowSlider, loopRegionSlider;     // movement
    std::unique_ptr<Attachment> loopStartAttach, loopEndAttach, loopOffsetAttach, loopLevelAttach, loopPanAttach, loopSpeedAttach, loopPitchAttach;
    std::unique_ptr<Attachment> loopMoveAttach, loopRateAttach, loopWowAttach, loopRegionAttach;
    juce::Label loopStartLabel, loopEndLabel, loopOffsetLabel, loopLevelLabel, loopPanLabel, loopSpeedLabel, loopPitchLabel;
    juce::Label loopMoveLabel, loopRateLabel, loopWowLabel, loopRegionLabel;
    juce::Label recStatusLabel, infoLabel;

    juce::Label visionLabel;
    juce::TextButton visionModeButton { "Vision: Trigger notes" };   // toggles: trigger notes <-> drifting voices
    std::unique_ptr<ButtonAttachment> visionModeAttach;

    void selectLoop(int index);           // point the shared controls at another loop's parameters
    double getRegionSeconds() const;      // length of the selected loop's region, in seconds (before speed)

    int lastRecLoop = -2;
    int lastRecState = -1;
    float lastClipSeconds = -1.0f;

    juce::Rectangle<int> gridArea;
    int lastDrawnStep = -2;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NewProjectAudioProcessorEditor)
};
