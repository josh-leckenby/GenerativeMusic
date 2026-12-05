/*
  ==============================================================================

    This file contains the basic framework code for a JUCE plugin editor.

  ==============================================================================
*/

#include "PluginProcessor.h"
#include "PluginEditor.h"

//==============================================================================
NewProjectAudioProcessorEditor::NewProjectAudioProcessorEditor (NewProjectAudioProcessor& p)
    : AudioProcessorEditor (&p), audioProcessor (p)
{
    
   
    // setup each slider (this loop saves repeating yourself)
    for (auto* s : { &bpmSlider, &gateSlider, &attackSlider, &decaySlider, &sustainSlider,
                     &releaseSlider, &roomSlider, &wetSlider,
                     &lengthSlider, &driftSlider })
    {
        s->setSliderStyle(juce::Slider::LinearVertical);
        s->setTextBoxStyle(juce::Slider::TextBoxBelow, false, 60, 20);   // 10 sliders share the row now
        addAndMakeVisible(s);
    }

    // ---- attachments ----
    bpmAttach = std::make_unique<Attachment>(audioProcessor.apvts, "bpm", bpmSlider);
    gateAttach = std::make_unique<Attachment>(audioProcessor.apvts, "gate", gateSlider);
    attackAttach = std::make_unique<Attachment>(audioProcessor.apvts, "attack", attackSlider);
    decayAttach = std::make_unique<Attachment>(audioProcessor.apvts, "decay", decaySlider);
    sustainAttach = std::make_unique<Attachment>(audioProcessor.apvts, "sustain", sustainSlider);
    releaseAttach = std::make_unique<Attachment>(audioProcessor.apvts, "release", releaseSlider);
    roomAttach = std::make_unique<Attachment>(audioProcessor.apvts, "room", roomSlider);
    wetAttach = std::make_unique<Attachment>(audioProcessor.apvts, "wet", wetSlider);

    lengthAttach = std::make_unique<Attachment>(audioProcessor.apvts, "length", lengthSlider);
    driftAttach = std::make_unique<Attachment>(audioProcessor.apvts, "drift", driftSlider);

    // ---- labels ----
    auto setupLabel = [this](juce::Label& label, const juce::String& text, juce::Slider& slider)
        {
            label.setText(text, juce::dontSendNotification);
            label.setJustificationType(juce::Justification::centred);
            label.attachToComponent(&slider, false);   // false = label sits above the slider
            addAndMakeVisible(label);
        };

    setupLabel(bpmLabel, "BPM", bpmSlider);
    setupLabel(gateLabel, "Gate", gateSlider);
    setupLabel(attackLabel, "Attack", attackSlider);
    setupLabel(decayLabel, "Decay", decaySlider);
    setupLabel(sustainLabel, "Sustain", sustainSlider);
    setupLabel(releaseLabel, "Release", releaseSlider);
    setupLabel(roomLabel, "Room", roomSlider);
    setupLabel(wetLabel, "Mix", wetSlider);

    setupLabel(lengthLabel, "Length", lengthSlider);
    setupLabel(driftLabel, "Drift", driftSlider);

    // ---- voicing dropdown ----
    // Items must be added BEFORE creating the attachment, so it can select the saved choice
    voicingBox.addItemList(NewProjectAudioProcessor::getVoicingNames(), 1);   // item ids start at 1
    addAndMakeVisible(voicingBox);
    voicingAttach = std::make_unique<ComboAttachment>(audioProcessor.apvts, "voicing", voicingBox);

    voicingLabel.setText("Voicing", juce::dontSendNotification);
    voicingLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(voicingLabel);

    // ---- scale dropdowns: root note, then scale/mode ----
    scaleRootBox.addItemList(NewProjectAudioProcessor::getRootNames(), 1);
    scaleModeBox.addItemList(NewProjectAudioProcessor::getScaleNames(), 1);
    addAndMakeVisible(scaleRootBox);
    addAndMakeVisible(scaleModeBox);
    scaleRootAttach = std::make_unique<ComboAttachment>(audioProcessor.apvts, "scaleRoot", scaleRootBox);
    scaleModeAttach = std::make_unique<ComboAttachment>(audioProcessor.apvts, "scaleMode", scaleModeBox);

    scaleLabel.setText("Scale", juce::dontSendNotification);
    scaleLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(scaleLabel);

    // ---- set-all-notes: choose a note (item id = MIDI note number), then press the button ----
    for (int n = 24; n <= 96; ++n)       // same range as the note parameters
        setAllBox.addItem(juce::MidiMessage::getMidiNoteName(n, true, true, 4) + " / " + juce::String(n), n);
    setAllBox.setSelectedId(60, juce::dontSendNotification);   // start on C4
    addAndMakeVisible(setAllBox);

    setAllLabel.setText("Set all notes", juce::dontSendNotification);
    setAllLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(setAllLabel);

    setAllButton.onClick = [this]
    {
        const int note = setAllBox.getSelectedId();
        if (note <= 0)
            return;

        for (int i = 0; i < NewProjectAudioProcessor::numSteps; ++i)
        {
            if (auto* p = audioProcessor.apvts.getParameter("note" + juce::String(i)))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost(p->convertTo0to1((float)note));
                p->endChangeGesture();
            }
        }
    };
    addAndMakeVisible(setAllButton);

    // ---- step grid: one note slider and one probability slider per step ----
    for (int i = 0; i < NewProjectAudioProcessor::numSteps; ++i)
    {
        auto idx = (size_t)i;

        for (auto* s : { &noteSliders[idx], &probSliders[idx] })
        {
            s->setSliderStyle(juce::Slider::LinearVertical);
            s->setTextBoxStyle(juce::Slider::TextBoxBelow, false, 50, 20);
            addAndMakeVisible(s);
        }

        noteAttach[idx] = std::make_unique<Attachment>(audioProcessor.apvts, "note" + juce::String(i), noteSliders[idx]);
        probAttach[idx] = std::make_unique<Attachment>(audioProcessor.apvts, "prob" + juce::String(i), probSliders[idx]);

        // Set this AFTER the attachment, because the attachment installs its own text function.
        // Shows the note name of the slider's own value; the scale is not applied here.
        noteSliders[idx].textFromValueFunction = [](double v)
            {
                const int note = (int)std::round(v);
                return juce::MidiMessage::getMidiNoteName(note, true, true, 4)   // e.g. "C4"
                       + " / " + juce::String(note);                              // e.g. "C4 / 60"
            };
        noteSliders[idx].setTextBoxStyle(juce::Slider::TextBoxBelow, false, 75, 20);   // wider, to fit both
        noteSliders[idx].updateText();
    }

    startTimerHz(30);

    setSize(700, 626);
}

NewProjectAudioProcessorEditor::~NewProjectAudioProcessorEditor()
{
}

void NewProjectAudioProcessorEditor::timerCallback()
{
    int step = audioProcessor.uiStep.load();

    if (step != lastDrawnStep)
    {
        lastDrawnStep = step;
        repaint();
    }
}

//==============================================================================
void NewProjectAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId));

    int step = audioProcessor.uiStep.load();
    if (step < 0 || gridArea.isEmpty())
        return;

    int colW = gridArea.getWidth() / NewProjectAudioProcessor::numSteps;
    auto col = juce::Rectangle<int>(gridArea.getX() + step * colW,
        gridArea.getY(), colW, gridArea.getHeight());

    bool played = audioProcessor.uiStepPlayed.load();
    g.setColour((played ? juce::Colours::orange : juce::Colours::grey).withAlpha(0.35f));
    g.fillRoundedRectangle(col.toFloat().reduced(2.0f), 6.0f);
}

void NewProjectAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced(20);

    // header strip:  Voicing [ instrument v ]     Scale [ root v ] [ mode v ]
    auto header = area.removeFromTop(28);
    voicingLabel.setBounds(header.removeFromLeft(70));
    voicingBox.setBounds(header.removeFromLeft(180));
    header.removeFromLeft(24);                       // gap between the two groups
    scaleLabel.setBounds(header.removeFromLeft(45));
    scaleRootBox.setBounds(header.removeFromLeft(60));
    header.removeFromLeft(6);
    scaleModeBox.setBounds(header.removeFromLeft(170));
    area.removeFromTop(8);

    // second strip:  Set all notes [ note v ] [ Set all ]
    auto row2 = area.removeFromTop(28);
    setAllLabel.setBounds(row2.removeFromLeft(100));
    setAllBox.setBounds(row2.removeFromLeft(110));
    row2.removeFromLeft(6);
    setAllButton.setBounds(row2.removeFromLeft(90));
    area.removeFromTop(8);

    // existing knobs: take the top 40%
    auto top = area.removeFromTop(area.getHeight() * 2 / 5);
    top.removeFromTop(20);                       // room for labels
    int w = top.getWidth() / 10;
    bpmSlider.setBounds(top.removeFromLeft(w));
    gateSlider.setBounds(top.removeFromLeft(w));
    attackSlider.setBounds(top.removeFromLeft(w));
    decaySlider.setBounds(top.removeFromLeft(w));
    sustainSlider.setBounds(top.removeFromLeft(w));
    releaseSlider.setBounds(top.removeFromLeft(w));
    roomSlider.setBounds(top.removeFromLeft(w));
    wetSlider.setBounds(top.removeFromLeft(w));

    lengthSlider.setBounds(top.removeFromLeft(w));
    driftSlider.setBounds(top);

    gridArea = area;

    // step grid: one column per step, note on top, probability below
    int colW = area.getWidth() / NewProjectAudioProcessor::numSteps;
    for (int i = 0; i < NewProjectAudioProcessor::numSteps; ++i)
    {
        auto col = area.removeFromLeft(colW);
        noteSliders[(size_t)i].setBounds(col.removeFromTop(col.getHeight() / 2));
        probSliders[(size_t)i].setBounds(col);
    }
}
