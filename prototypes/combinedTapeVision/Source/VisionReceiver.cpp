#include "VisionReceiver.h"

VisionReceiver::VisionReceiver()
{
    if (! connect(oscPort))
        DBG("VisionReceiver: could not open UDP port " << oscPort << " (is another instance already using it?)");

    addListener(this);          // receives every message; /track is picked out below
}

VisionReceiver::~VisionReceiver()
{
    removeListener(this);
    disconnect();
}

void VisionReceiver::oscMessageReceived(const juce::OSCMessage& message)
{
    if (message.getAddressPattern().toString() != "/track")
        return;

    // /track  <int id> <string class> <float x> <float y>   -> 4 arguments, not 6
    if (message.size() < 4 || ! message[0].isInt32() || ! message[2].isFloat32() || ! message[3].isFloat32())
        return;

    const int   id = message[0].getInt32();
    const float mx = juce::jlimit(0.0f, 1.0f, message[2].getFloat32());
    const float my = juce::jlimit(0.0f, 1.0f, message[3].getFloat32());

    // ---- 1) latest message (trigger-notes mode) ----
    trackId.store(id);
    x.store(mx);
    y.store(my);
    messageCount.fetch_add(1);

    // ---- 2) per-id slot (drifting-voices mode) ----
    if (id < 0)
        return;

    const uint32_t now = juce::Time::getMillisecondCounter();

    // Is this id already in a slot?
    int slot = -1;

    for (int i = 0; i < maxTracks; ++i)
    {
        if (tracks[(size_t)i].id.load() == id)
        {
            slot = i;
            break;
        }
    }

    // If not, claim a slot that has never been used, or whose object left long enough ago
    // that its voice has already faded to silence.
    if (slot < 0)
    {
        for (int i = 0; i < maxTracks; ++i)
        {
            const auto& t = tracks[(size_t)i];

            if (t.id.load() == -1 || (uint32_t)(now - t.lastSeenMs.load()) > reuseAfterMs)
            {
                slot = i;
                break;
            }
        }
    }

    if (slot < 0)
        return;     // all slots busy: ignore this object in drift mode

    auto& t = tracks[(size_t)slot];
    t.x.store(mx);
    t.y.store(my);
    t.lastSeenMs.store(now);
    t.id.store(id);
}
