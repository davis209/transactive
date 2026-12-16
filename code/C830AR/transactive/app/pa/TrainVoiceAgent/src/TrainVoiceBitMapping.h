#pragma once
#include "TrainProtocol.h"
namespace TA_IRS_App
{
inline bool trainVoiceBitValue(const TrainFrame &frame, unsigned int bit, bool &value)
{
    if (frame.type == 0x08 && frame.data.size() == 6 && bit <= 16)
    {
        if (bit == 0)
            value = frame.data[2] != 0;
        else
        {
            const unsigned int index = bit - 1;
            value = ((frame.data[4 + index / 8] >> (index % 8)) & 1) != 0;
        }
        return true;
    }
    if (frame.type == 0x0d && frame.data.size() == 17 && bit >= 17 && bit <= 152)
    {
        const unsigned int index = bit - 17;
        value = ((frame.data[index / 8] >> (index % 8)) & 1) != 0;
        return true;
    }
    return false;
}
} // namespace TA_IRS_App
