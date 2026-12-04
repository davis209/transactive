#pragma once
#include "TrainRequestManager.h"

namespace TA_IRS_App
{
    struct TrainRawMessage
    {
        uint8_t trainId, type, sourceIndex, sourceType;
        std::string sourceIp;
        long long receivedAtUnixMs;
        std::vector<uint8_t> data;
        std::vector<uint8_t> frameBytes;
    };
    class ITrainVoiceTransport
    {
    public:
        virtual ~ITrainVoiceTransport() {}
        virtual bool ready() const = 0;
        virtual TrainRequestManager::WaitResult request(const TrainFrame& frame, const std::string& ip,
            unsigned short port, TrainFrame& reply, std::string& error) = 0;
        virtual bool send(const TrainFrame& frame, const std::string& ip, unsigned short port, std::string& error) = 0;
        virtual TrainRequestManager::WaitResult sendLiveText(const TrainFrame& frame, const std::string& ip,
            unsigned short port, std::string& error) = 0;
        virtual std::vector<TrainRawMessage> rawMessages(uint8_t type) = 0;
    };
}
