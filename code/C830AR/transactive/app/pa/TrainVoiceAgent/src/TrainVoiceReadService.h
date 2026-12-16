#pragma once
#include "TrainRestController.h"
#include "ITrainVoiceTransport.h"

namespace TA_IRS_App
{
    class ITrainVoiceFrameSink;
    // Read APIs are available while train control and event processing remain disabled.
    class TrainVoiceReadService : public ITrainVoiceService
    {
    public:
        explicit TrainVoiceReadService(ITrainVoiceTransport* transport = 0, ITrainVoiceFrameSink* sink = 0) : m_transport(transport), m_frameSink(sink) {}
        virtual std::string handle(const std::string& method, const std::string& path,
                                   const std::string& body, int& status);
    private:
        ITrainVoiceTransport* m_transport;
        ITrainVoiceFrameSink* m_frameSink;
    };
}
