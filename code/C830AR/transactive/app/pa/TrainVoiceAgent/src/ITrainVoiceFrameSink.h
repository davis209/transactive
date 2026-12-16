#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace TA_IRS_App
{
    class ITrainVoiceFrameSink
    {
    public:
        virtual ~ITrainVoiceFrameSink() {}
        virtual void receiveUdpFrame(const std::vector<uint8_t>& bytes, const std::string& sourceIp) = 0;
        virtual bool receiveForwardedFrame(const std::vector<uint8_t>& bytes, const std::string& sourceIp, unsigned int ageMs, std::string& error) = 0;
    };
}
