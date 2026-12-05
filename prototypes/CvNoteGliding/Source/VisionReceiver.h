#pragma once

#include <JuceHeader.h>

// Listens for the tracker's OSC messages:   /track  <int id> <string class> <float x> <float y>
// x and y are normalised 0..1.
//
// OSC messages arrive on the message thread. Each unique object id is given a fixed "slot" and the
// audio thread reads the slots' atomics directly, so no locks are needed.
class VisionReceiver :
    public juce::OSCReceiver,
    public juce::OSCReceiver::Listener<juce::OSCReceiver::MessageLoopCallback>
{
public:
    static constexpr int      maxTracks      = 32;    // maximum simultaneous voices
    static constexpr int      oscPort        = 9000;  // must match OSC_PORT in the python script
    static constexpr uint32_t aliveTimeoutMs = 250;   // no message for this long = object has gone
    static constexpr uint32_t reuseAfterMs   = 1000;  // a gone object's slot may be given to a new id after this

    struct Track
    {
        std::atomic<int>      id{ -1 };               // -1 = slot never used
        std::atomic<float>    x{ 0.5f };
        std::atomic<float>    y{ 0.5f };
        std::atomic<uint32_t> lastSeenMs{ 0 };

        bool isAlive(uint32_t nowMs) const noexcept
        {
            return id.load() != -1 && (uint32_t)(nowMs - lastSeenMs.load()) < aliveTimeoutMs;
        }
    };

    VisionReceiver();
    ~VisionReceiver() override;

    const Track& getTrack(int index) const noexcept { return tracks[(size_t)index]; }
    bool isConnected() const noexcept               { return connected; }

    void oscMessageReceived(const juce::OSCMessage& message) override;

private:
    std::array<Track, maxTracks> tracks;
    bool connected = false;
};
