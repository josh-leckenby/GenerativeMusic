#pragma once

#include <JuceHeader.h>

// Listens for the tracker's OSC messages:   /track  <int id> <string class> <float x> <float y>
// x and y are normalised 0..1. Messages arrive on the message thread; the audio thread reads the atomics.
class VisionReceiver :
    public juce::OSCReceiver,
    public juce::OSCReceiver::Listener<juce::OSCReceiver::MessageLoopCallback>
{
public:
    VisionReceiver();
    ~VisionReceiver() override;

    std::atomic<float>    x{ 0.0f };
    std::atomic<float>    y{ 0.0f };
    std::atomic<int>      trackId{ -1 };
    std::atomic<uint32_t> messageCount{ 0 };    // goes up by one for every /track message

    void oscMessageReceived(const juce::OSCMessage& message) override;
};
