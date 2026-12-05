#pragma once

#include <JuceHeader.h>

// Listens for the tracker's OSC messages:   /track  <int id> <string class> <float x> <float y>
// x and y are normalised 0..1. Messages arrive on the message thread; the audio thread reads the atomics.
//
// Two views of the same messages:
//   1) x / y / trackId / messageCount : the most recent message (used by "trigger notes" mode)
//   2) tracks[]                       : one slot per unique object id (used by "drifting voices" mode)
class VisionReceiver :
    public juce::OSCReceiver,
    public juce::OSCReceiver::Listener<juce::OSCReceiver::MessageLoopCallback>
{
public:
    static constexpr int      maxTracks      = 32;    // maximum simultaneous drifting voices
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

    // latest message
    std::atomic<float>    x{ 0.0f };
    std::atomic<float>    y{ 0.0f };
    std::atomic<int>      trackId{ -1 };
    std::atomic<uint32_t> messageCount{ 0 };    // goes up by one for every /track message

    // per-id slots
    const Track& getTrack(int index) const noexcept { return tracks[(size_t)index]; }

    void oscMessageReceived(const juce::OSCMessage& message) override;

private:
    std::array<Track, maxTracks> tracks;
};
