#pragma once
#include "core/threads/src/Thread.h"
#include "TrainRestController.h"
#include <set>
namespace httplib { class Server; }
namespace TA_IRS_App
{
    class TrainRestServer : public TA_Base_Core::Thread
    {
    public:
        TrainRestServer(const std::string& bindAddress, unsigned short port, TrainRestController& controller,
                        const std::string& corsOrigins = "");
        virtual ~TrainRestServer();
        virtual void run();
        virtual void terminate();
    private:
        unsigned short m_port;
        std::string m_bindAddress;
        TrainRestController& m_controller;
        const bool m_corsAllowAll;
        const std::set<std::string> m_corsOrigins;
        httplib::Server* m_server;
    };
}
