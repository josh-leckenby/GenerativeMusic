#include "VisionReceiver.h"

VisionReceiver::VisionReceiver()
{
    connected = connect(oscPort);

    if (! connected)
        DBG("VisionReceiver: could not open UDP port " << oscPort << " (is another instance already using it?)");

    addListener(this);
}

VisionReceiver::~VisionReceiver()
{
    removeListener(this);
    disconnect();
}

static bool readFloat(const juce::OSCArgument& arg, float& out)
{
    if (arg.isFloat32()) { out = arg.getFloat32();       return true; }
    if (arg.isInt32())   { out = (float)arg.getInt32();  return true; }
    return false;
}

void VisionReceiver::oscMessageReceived(const juce::OSCMessage& message)
{
    if (message.getAddressPattern().toString() != "/track")
        return;

    // /track <int id> <string class> <float x> <float y>
    if (message.size() < 4 || ! message[0].isInt32())
        return;

    float x = 0.0f, y = 0.0f;

    if (! readFloat(message[2], x) || ! readFloat(message[3], y))
        return;

    const int id = message[0].getInt32();
    if (id < 0)
        return;

    const uint32_t now = juce::Time::getMillisecondCounter();

    // 1) Is this id already in a slot?
    int slot = -1;

    for (int i = 0; i < maxTracks; ++i)
    {
        if (tracks[(size_t)i].id.load() == id)
        {
            slot = i;
            break;
        }
    }

    // 2) If not, claim a slot that has never been used, or whose object left a while ago
    //    (long enough that its voice has already faded to silence).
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
        return;     // all slots busy: ignore this object

    auto& t = tracks[(size_t)slot];
    t.x.store(juce::jlimit(0.0f, 1.0f, x));
    t.y.store(juce::jlimit(0.0f, 1.0f, y));
    t.lastSeenMs.store(now);
    t.id.store(id);
}
