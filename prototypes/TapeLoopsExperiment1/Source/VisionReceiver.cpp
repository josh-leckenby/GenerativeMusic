#include "VisionReceiver.h"

VisionReceiver::VisionReceiver()
{
    if (! connect(9000))
        DBG("VisionReceiver: could not open UDP port 9000 (is another instance already using it?)");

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

    trackId.store(message[0].getInt32());
    x.store(message[2].getFloat32());
    y.store(message[3].getFloat32());
    messageCount.fetch_add(1);

    DBG("track " << message[0].getInt32() << "  x=" << message[2].getFloat32() << "  y=" << message[3].getFloat32());
}
