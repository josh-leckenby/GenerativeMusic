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
    for (auto* s : { &bpmSlider, &stepsSlider, &gateSlider, &attackSlider, &decaySlider, &sustainSlider,
                     &releaseSlider, &roomSlider, &wetSlider,
                     &lengthSlider, &driftSlider })
    {
        s->setSliderStyle(juce::Slider::LinearVertical);
        s->setTextBoxStyle(juce::Slider::TextBoxBelow, false, 60, 20);   // 10 sliders share the row now
        addAndMakeVisible(s);
    }

    // ---- attachments ----
    bpmAttach = std::make_unique<Attachment>(audioProcessor.apvts, "bpm", bpmSlider);
    stepsAttach = std::make_unique<Attachment>(audioProcessor.apvts, "stepsPerBeat", stepsSlider);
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
    setupLabel(stepsLabel, "Step rate", stepsSlider);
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

    // Which octave the scale starts in. Item id = octave number, using the same naming as the sliders
    // (C4 = middle C), so octave 1 starts at C1 = 24 and octave 6 at C6 = 84.
    for (int o = 1; o <= 6; ++o)
        scaleOctaveBox.addItem("Octave " + juce::String(o), o);
    scaleOctaveBox.setSelectedId(4, juce::dontSendNotification);
    addAndMakeVisible(scaleOctaveBox);

    // Steps 1-7 take the notes of the selected root + scale, in order. The last step is not touched.
    setScaleButton.onClick = [this]
    {
        const int count = NewProjectAudioProcessor::numSteps - 1;
        const auto notes = audioProcessor.getScaleNotes(count, scaleOctaveBox.getSelectedId());

        for (int i = 0; i < count; ++i)
        {
            if (auto* p = audioProcessor.apvts.getParameter("note" + juce::String(i)))
            {
                const int note = juce::jlimit(24, 96, notes[(size_t)i]);   // same range as the note parameters
                p->beginChangeGesture();
                p->setValueNotifyingHost(p->convertTo0to1((float)note));
                p->endChangeGesture();
            }
        }
    };
    addAndMakeVisible(setScaleButton);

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

    // ---- looper ----
    for (size_t i = 0; i < loopSelectButtons.size(); ++i)
    {
        auto& b = loopSelectButtons[i];
        b.setButtonText("Loop " + juce::String((int)i + 1));
        b.setClickingTogglesState(true);
        b.setRadioGroupId(1001);                          // only one is selected at a time
        b.onClick = [this, i] { selectLoop((int)i); };
        addAndMakeVisible(b);
    }

    recordButton.onClick = [this]
    {
        if (audioProcessor.isRecording())
            audioProcessor.stopRecording();               // lets the current cycle finish, then ends the take
        else if (audioProcessor.getRecordState() == 0)
            audioProcessor.startRecording(selectedLoop);  // arms the loop currently selected; starts on step 1
        // the timer updates the button text
    };
    addAndMakeVisible(recordButton);

    addAndMakeVisible(loopOnButton);
    addAndMakeVisible(seqMuteButton);
    seqMuteAttach = std::make_unique<ButtonAttachment>(audioProcessor.apvts, "seqMute", seqMuteButton);

    visionMuteButton.setTooltip("Silence the tracker input: no triggered notes, or the drifting voices fade out. Independent of Mute seq");
    addAndMakeVisible(visionMuteButton);
    visionMuteAttach = std::make_unique<ButtonAttachment>(audioProcessor.apvts, "visionMute", visionMuteButton);

    recSourceButton.setClickingTogglesState(true);
    recSourceButton.setTooltip("What gets recorded: the sequencer alone, or the sequencer plus all playing loops");
    addAndMakeVisible(recSourceButton);
    recSourceAttach = std::make_unique<ButtonAttachment>(audioProcessor.apvts, "recSource", recSourceButton);

    auto setupLoopSlider = [this](juce::Slider& s, juce::Label& l, const juce::String& text)
    {
        s.setSliderStyle(juce::Slider::LinearHorizontal);
        s.setTextBoxStyle(juce::Slider::TextBoxRight, false, 70, 20);
        addAndMakeVisible(s);

        l.setText(text, juce::dontSendNotification);
        l.setJustificationType(juce::Justification::centredLeft);
        addAndMakeVisible(l);
    };

    setupLoopSlider(loopStartSlider,  loopStartLabel,  "Loop start");
    setupLoopSlider(loopEndSlider,    loopEndLabel,    "Loop end");
    setupLoopSlider(loopOffsetSlider, loopOffsetLabel, "Offset");
    setupLoopSlider(loopLevelSlider,  loopLevelLabel,  "Loop level");
    setupLoopSlider(loopPanSlider,    loopPanLabel,    "Pan");
    setupLoopSlider(loopSpeedSlider,  loopSpeedLabel,  "Speed");
    setupLoopSlider(loopPitchSlider,  loopPitchLabel,  "Pitch");
    setupLoopSlider(loopMoveSlider,   loopMoveLabel,   "Move");
    setupLoopSlider(loopRateSlider,   loopRateLabel,   "Move rate");
    setupLoopSlider(loopWowSlider,    loopWowLabel,    "Wow");
    setupLoopSlider(loopRegionSlider, loopRegionLabel, "Region");

    // the offset is a fraction of the region, so its text changes when the region does
    loopStartSlider.onValueChange = [this] { loopOffsetSlider.updateText(); };
    loopEndSlider.onValueChange   = [this] { loopOffsetSlider.updateText(); };

    recStatusLabel.setText("No clip yet", juce::dontSendNotification);
    recStatusLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(recStatusLabel);

    infoLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(infoLabel);
    addAndMakeVisible(visionLabel);

    visionModeButton.setClickingTogglesState(true);
    visionModeButton.setTooltip("What the tracker does: each detection triggers a note from the selected scale, "
                                "or every tracked object gets its own continuously drifting voice");
    addAndMakeVisible(visionModeButton);
    visionModeAttach = std::make_unique<ButtonAttachment>(audioProcessor.apvts, "visionDrift", visionModeButton);

    selectLoop(0);                                        // attaches the shared controls to loop 1

    startTimerHz(30);

    setSize(700, 710);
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

    // ---- record source button text (follows the parameter, so host automation updates it too) ----
    recSourceButton.setButtonText(recSourceButton.getToggleState() ? "Rec: Seq + Loops" : "Rec: Sequencer");

    // ---- looper status ----
    const int recLoop = audioProcessor.getRecordingLoop();
    const float clipSecs = audioProcessor.getRecordedSeconds(selectedLoop);

    const int recState = audioProcessor.getRecordState();

    if (recLoop != lastRecLoop || clipSecs != lastClipSeconds || recState != lastRecState)
    {
        lastRecLoop = recLoop;
        lastRecState = recState;
        lastClipSeconds = clipSecs;

        recordButton.setButtonText(recLoop >= 0 ? "Stop" : (recState != 0 ? "Finishing" : "Record"));
        recordButton.setEnabled(recLoop >= 0 || recState == 0);      // nothing to press while the last cycle finishes

        if (recLoop >= 0)
            recordButton.setColour(juce::TextButton::buttonColourId, juce::Colours::darkred);
        else
            recordButton.removeColour(juce::TextButton::buttonColourId);   // back to the default colour

        // a new clip length changes what the sliders' seconds mean
        loopStartSlider.updateText();
        loopEndSlider.updateText();
        loopOffsetSlider.updateText();
    }

    if (recState == 1)
        recStatusLabel.setText("Loop " + juce::String(recLoop + 1) + ": waiting for step 1...", juce::dontSendNotification);
    else if (recState == 3)
        recStatusLabel.setText("Finishing the cycle...", juce::dontSendNotification);
    else if (recLoop >= 0)
        recStatusLabel.setText("Recording loop " + juce::String(recLoop + 1) + "... "
                               + juce::String(audioProcessor.getRecordingElapsedSeconds(), 1) + " s",
                               juce::dontSendNotification);
    else
        recStatusLabel.setText(clipSecs > 0.0f ? "Clip: " + juce::String(clipSecs, 2) + " s" : juce::String("No clip yet"),
                               juce::dontSendNotification);

    // the selector buttons show what each loop is doing
    for (int i = 0; i < NewProjectAudioProcessor::numLoops; ++i)
    {
        juce::String text = "Loop " + juce::String(i + 1);
        const bool hasClip = audioProcessor.getRecordedSeconds(i) > 0.0f;
        const bool isOn = audioProcessor.apvts.getRawParameterValue("loopOn" + juce::String(i))->load() > 0.5f;

        if (recLoop == i)
            text += " (rec)";
        else if (hasClip)
            text += isOn ? " (on)" : " (off)";

        loopSelectButtons[(size_t)i].setButtonText(text);
    }

    // The selected loop's real period (region length / speed) next to one sequencer cycle.
    // The ratio between them decides how the two phase against each other.
    const double speed = loopSpeedSlider.getValue();
    const double period = speed > 0.0 ? getRegionSeconds() / speed : 0.0;
    const double cycle = audioProcessor.getSequencerCycleSeconds();

    juce::String info = "Loop period " + juce::String(period, 2) + " s   |   Sequencer cycle " + juce::String(cycle, 2) + " s";
    if (period > 0.0 && cycle > 0.0)
        info += "   |   ratio " + juce::String(period / cycle, 3);
    infoLabel.setText(info, juce::dontSendNotification);

    // button text follows the parameter, so host automation updates it too
    const bool driftMode = visionModeButton.getToggleState();
    visionModeButton.setButtonText(driftMode ? "Vision: Drifting voices" : "Vision: Trigger notes");

    const auto& v = audioProcessor.getVisionReceiver();
    juce::String visionText = "msgs " + juce::String((int)v.messageCount.load())
        + "   id " + juce::String(v.trackId.load())
        + "   x " + juce::String(v.x.load(), 3)
        + "   y " + juce::String(v.y.load(), 3);

    if (driftMode)
        visionText += "   voices " + juce::String(audioProcessor.getNumDriftVoicesSounding());

    visionLabel.setText(visionText, juce::dontSendNotification);
}

void NewProjectAudioProcessorEditor::selectLoop(int index)
{
    selectedLoop = juce::jlimit(0, NewProjectAudioProcessor::numLoops - 1, index);
    const juce::String n(selectedLoop);

    // Drop the old attachments first, so two loops never drive the same control
    loopOnAttach.reset();
    loopStartAttach.reset();
    loopEndAttach.reset();
    loopOffsetAttach.reset();
    loopLevelAttach.reset();
    loopPanAttach.reset();
    loopSpeedAttach.reset();
    loopPitchAttach.reset();
    loopMoveAttach.reset();
    loopRateAttach.reset();
    loopWowAttach.reset();
    loopRegionAttach.reset();

    loopOnAttach     = std::make_unique<ButtonAttachment>(audioProcessor.apvts, "loopOn" + n,     loopOnButton);
    loopStartAttach  = std::make_unique<Attachment>(audioProcessor.apvts, "loopStart" + n,  loopStartSlider);
    loopEndAttach    = std::make_unique<Attachment>(audioProcessor.apvts, "loopEnd" + n,    loopEndSlider);
    loopOffsetAttach = std::make_unique<Attachment>(audioProcessor.apvts, "loopOffset" + n, loopOffsetSlider);
    loopLevelAttach  = std::make_unique<Attachment>(audioProcessor.apvts, "loopLevel" + n,  loopLevelSlider);
    loopPanAttach    = std::make_unique<Attachment>(audioProcessor.apvts, "loopPan" + n,    loopPanSlider);
    loopSpeedAttach  = std::make_unique<Attachment>(audioProcessor.apvts, "loopSpeed" + n,  loopSpeedSlider);
    loopPitchAttach  = std::make_unique<Attachment>(audioProcessor.apvts, "loopPitch" + n,  loopPitchSlider);
    loopMoveAttach   = std::make_unique<Attachment>(audioProcessor.apvts, "loopMove" + n,   loopMoveSlider);
    loopRateAttach   = std::make_unique<Attachment>(audioProcessor.apvts, "loopMoveRate" + n, loopRateSlider);
    loopWowAttach    = std::make_unique<Attachment>(audioProcessor.apvts, "loopWow" + n,    loopWowSlider);
    loopRegionAttach = std::make_unique<Attachment>(audioProcessor.apvts, "loopRegion" + n, loopRegionSlider);

    // The parameters are 0..1 fractions; show (and accept typed) values in seconds instead.
    // Set AFTER the attachments, because they install their own text functions.
    loopStartSlider.textFromValueFunction = [this](double v)
        { return juce::String(v * audioProcessor.getRecordedSeconds(selectedLoop), 2) + " s"; };
    loopEndSlider.textFromValueFunction = loopStartSlider.textFromValueFunction;
    loopOffsetSlider.textFromValueFunction = [this](double v)
        { return juce::String(v * getRegionSeconds(), 2) + " s"; };
    loopPanSlider.textFromValueFunction = [](double v)
        {
            const int pct = juce::roundToInt(std::abs(v) * 100.0);
            return pct == 0 ? juce::String("C") : juce::String(v < 0.0 ? "L " : "R ") + juce::String(pct);
        };
    loopPanSlider.valueFromTextFunction = [](const juce::String& t)
        {
            const auto s = t.trim();
            const double amount = s.retainCharacters("0123456789.").getDoubleValue() / 100.0;
            if (s.startsWithIgnoreCase("l")) return juce::jlimit(-1.0, 1.0, -amount);
            if (s.startsWithIgnoreCase("r")) return juce::jlimit(-1.0, 1.0,  amount);
            if (s.startsWithIgnoreCase("c")) return 0.0;
            return juce::jlimit(-1.0, 1.0, s.getDoubleValue() / 100.0);   // plain number: -100..100
        };
    loopSpeedSlider.textFromValueFunction = [](double v)
        { return juce::String(v, 2) + "x"; };
    loopPitchSlider.textFromValueFunction = [](double v)
        { return (v > 0.0 ? juce::String("+") : juce::String()) + juce::String(v, 2) + " st"; };   // semitones

    auto percentText = [](double v) { return juce::String(juce::roundToInt(v * 100.0)) + " %"; };
    auto percentFromText = [](const juce::String& t) { return juce::jlimit(0.0, 1.0, t.getDoubleValue() / 100.0); };
    for (auto* s : { &loopMoveSlider, &loopWowSlider, &loopRegionSlider })
    {
        s->textFromValueFunction = percentText;
        s->valueFromTextFunction = percentFromText;
    }
    loopRateSlider.textFromValueFunction = [](double v) { return juce::String(v, 2) + " Hz"; };

    loopStartSlider.valueFromTextFunction = loopEndSlider.valueFromTextFunction =
        [this](const juce::String& text)
        {
            const double rec = audioProcessor.getRecordedSeconds(selectedLoop);
            return rec > 0.0 ? juce::jlimit(0.0, 1.0, text.getDoubleValue() / rec) : 0.0;
        };

    loopOffsetSlider.valueFromTextFunction =
        [this](const juce::String& text)
        {
            const double region = getRegionSeconds();
            return region > 0.0 ? juce::jlimit(0.0, 1.0, text.getDoubleValue() / region) : 0.0;
        };

    for (auto* s : { &loopStartSlider, &loopEndSlider, &loopOffsetSlider, &loopPanSlider, &loopSpeedSlider, &loopPitchSlider,
                     &loopMoveSlider, &loopRateSlider, &loopWowSlider, &loopRegionSlider })
        s->updateText();

    for (int i = 0; i < NewProjectAudioProcessor::numLoops; ++i)
        loopSelectButtons[(size_t)i].setToggleState(i == selectedLoop, juce::dontSendNotification);

    lastClipSeconds = -1.0f;                              // make the timer refresh the status next tick
}

double NewProjectAudioProcessorEditor::getRegionSeconds() const
{
    const juce::String n(selectedLoop);
    float s = audioProcessor.apvts.getRawParameterValue("loopStart" + n)->load();
    float e = audioProcessor.apvts.getRawParameterValue("loopEnd" + n)->load();
    if (s > e)
        std::swap(s, e);

    return (double)(e - s) * audioProcessor.getRecordedSeconds(selectedLoop);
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
    row2.removeFromLeft(16);
    scaleOctaveBox.setBounds(row2.removeFromLeft(90));
    row2.removeFromLeft(6);
    setScaleButton.setBounds(row2.removeFromLeft(130));
    area.removeFromTop(8);

    // loop selector:  [ Loop 1 ] [ Loop 2 ] [ Loop 3 ]
    auto rowSel = area.removeFromTop(28);
    for (auto& b : loopSelectButtons)
    {
        b.setBounds(rowSel.removeFromLeft(130));
        rowSel.removeFromLeft(6);
    }
    area.removeFromTop(4);

    // controls for the selected loop:  [ Record ]  [x] Loop on  [x] Mute seq   status
    auto row3 = area.removeFromTop(28);
    recordButton.setBounds(row3.removeFromLeft(90));
    row3.removeFromLeft(10);
    loopOnButton.setBounds(row3.removeFromLeft(85));
    seqMuteButton.setBounds(row3.removeFromLeft(100));
    visionMuteButton.setBounds(row3.removeFromLeft(110));
    row3.removeFromLeft(6);
    recSourceButton.setBounds(row3.removeFromLeft(130));
    row3.removeFromLeft(10);
    recStatusLabel.setBounds(row3);
    area.removeFromTop(4);

    // slider strips:  Loop start | Loop end      Offset | Loop level      Speed
    auto layoutPair = [](juce::Rectangle<int> row, juce::Label& l1, juce::Slider& s1,
                         juce::Label& l2, juce::Slider& s2)
    {
        auto left = row.removeFromLeft(row.getWidth() / 2);
        l1.setBounds(left.removeFromLeft(75));
        s1.setBounds(left.reduced(2, 0));
        l2.setBounds(row.removeFromLeft(75));
        s2.setBounds(row.reduced(2, 0));
    };

    layoutPair(area.removeFromTop(28), loopStartLabel, loopStartSlider, loopEndLabel, loopEndSlider);
    layoutPair(area.removeFromTop(28), loopOffsetLabel, loopOffsetSlider, loopLevelLabel, loopLevelSlider);

    auto rowSpeed = area.removeFromTop(28);
    auto speedLeft = rowSpeed.removeFromLeft(rowSpeed.getWidth() / 2);
    loopSpeedLabel.setBounds(speedLeft.removeFromLeft(75));
    loopSpeedSlider.setBounds(speedLeft.reduced(2, 0));
    loopPitchLabel.setBounds(rowSpeed.removeFromLeft(75));        // right half of the same row
    loopPitchSlider.setBounds(rowSpeed.reduced(2, 0));

    layoutPair(area.removeFromTop(28), loopMoveLabel, loopMoveSlider, loopRateLabel, loopRateSlider);
    layoutPair(area.removeFromTop(28), loopWowLabel, loopWowSlider, loopRegionLabel, loopRegionSlider);

    // pan sits on its own row (left half), under the movement sliders
    {
        auto rowPan = area.removeFromTop(28);
        auto panLeft = rowPan.removeFromLeft(rowPan.getWidth() / 2);
        loopPanLabel.setBounds(panLeft.removeFromLeft(75));
        loopPanSlider.setBounds(panLeft.reduced(2, 0));
    }

    infoLabel.setBounds(area.removeFromTop(24));
    {
        auto rowVision = area.removeFromTop(24);
        visionModeButton.setBounds(rowVision.removeFromLeft(170));
        rowVision.removeFromLeft(10);
        visionLabel.setBounds(rowVision);
    }
    area.removeFromTop(8);

    // existing knobs: take the top 40%
    auto top = area.removeFromTop(area.getHeight() * 2 / 5);
    top.removeFromTop(20);                       // room for labels
    int w = top.getWidth() / 11;
    bpmSlider.setBounds(top.removeFromLeft(w));
    stepsSlider.setBounds(top.removeFromLeft(w));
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
