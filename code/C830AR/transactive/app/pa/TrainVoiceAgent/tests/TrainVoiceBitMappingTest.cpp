#include "../src/TrainVoiceBitMapping.h"
#include <cassert>
int main()
{
    using namespace TA_IRS_App;
    TrainFrame frame = {}; bool value = false;
    frame.type = 0x08; frame.data = {9, 0, 2, 0, 0x81, 0x82};
    assert(trainVoiceBitValue(frame, 0, value) && value);
    assert(trainVoiceBitValue(frame, 1, value) && value);
    assert(trainVoiceBitValue(frame, 2, value) && !value);
    assert(trainVoiceBitValue(frame, 8, value) && value);
    assert(trainVoiceBitValue(frame, 9, value) && !value);
    assert(trainVoiceBitValue(frame, 10, value) && value);
    assert(trainVoiceBitValue(frame, 16, value) && value);
    assert(!trainVoiceBitValue(frame, 17, value));
    frame.data[2] = 0; assert(trainVoiceBitValue(frame, 0, value) && !value);
    frame.data.pop_back(); assert(!trainVoiceBitValue(frame, 0, value));
    frame.type = 0x0d; frame.data.assign(17, 0); frame.data[0] = 0x01; frame.data[16] = 0x80;
    assert(trainVoiceBitValue(frame, 17, value) && value);
    assert(trainVoiceBitValue(frame, 18, value) && !value);
    assert(trainVoiceBitValue(frame, 152, value) && value);
    assert(!trainVoiceBitValue(frame, 16, value) && !trainVoiceBitValue(frame, 153, value));
    frame.data.pop_back(); assert(!trainVoiceBitValue(frame, 17, value));
}
