#include "TrainVoiceAgent.h"
#include "bus/generic_agent/src/GenericAgent.h"
#include "TrainRestController.h"
#include "TrainRestServer.h"
#include "TrainEventPublisher.h"
#include "TrainVoiceReadService.h"
#include "TrainVoiceTransport.h"
#include "TrainVoiceScada.h"
#include "core/data_access_interface/entity_access/src/IEntityData.h"
#include "core/utilities/src/RunParams.h"
#include <cstdlib>
#include <stdexcept>

namespace TA_IRS_App
{
    TrainVoiceAgent::TrainVoiceAgent(int argc, char* argv[])
        : m_scada(new TrainVoiceScada(this)), m_genericAgent(0), m_operationMode(TA_Base_Core::NotApplicable)
    {
        m_genericAgent = new TA_Base_Bus::GenericAgent(argc, argv, this);
    }
    TrainVoiceAgent::~TrainVoiceAgent()
    {
        stopServices();
        m_scada.reset();
        if (m_genericAgent != 0)
        {
            try { m_genericAgent->deactivateAndDeleteServant(); } catch (...) {}
            m_genericAgent = 0;
        }
    }
    void TrainVoiceAgent::run()
    {
        const std::string portValue = TA_Base_Core::RunParams::getInstance().get("--rest-port");
        char* end = 0;
        const long port = portValue.empty() ? 8094 : std::strtol(portValue.c_str(), &end, 10);
        if (port < 1 || port > 65535 || (!portValue.empty() && (end == portValue.c_str() || *end != '\0')))
            throw std::invalid_argument("Invalid REST port");
        const auto readTimeout = [](const char* name, unsigned int fallback) -> unsigned int {
            const std::string value = TA_Base_Core::RunParams::getInstance().get(name);
            if (value.empty()) return fallback;
            char *end = 0;
            const unsigned long n = std::strtoul(value.c_str(), &end, 10);
            if (value.find_first_not_of("0123456789") != std::string::npos || end == value.c_str() || *end || n == 0 || n > 86400)
                throw std::invalid_argument(std::string("Invalid timeout: ") + name);
            return static_cast<unsigned int>(n);
        };
        const unsigned int heartbeatTimeout = readTimeout("--heartbeat-timeout-seconds", 15);
        const unsigned int rs422Timeout = readTimeout("--rs422-timeout-seconds", 30);
        {
            std::lock_guard<std::mutex> guard(m_lifecycleLock);
            m_eventPublisher.reset(new TrainEventPublisher(
                TA_Base_Core::RunParams::getInstance().get("--kafka-servers"),
                TA_Base_Core::RunParams::getInstance().get("--kafka-topic-prefix")));
            std::string bindAddress = TA_Base_Core::RunParams::getInstance().get("--train-bind-address");
            if (bindAddress.empty()) bindAddress = "0.0.0.0";
            TA_Base_Core::IEntityDataPtr config = m_genericAgent->getAgentEntityConfiguration();
            if (!config) throw std::runtime_error("TrainVoiceAgent entity configuration unavailable");
            const std::string agentName = TA_Base_Core::RunParams::getInstance().get(RPARAM_ENTITYNAME);
            m_scada->start(agentName, config->getLocation(), static_cast<unsigned short>(port), heartbeatTimeout, rs422Timeout);
            if (m_operationMode != TA_Base_Core::NotApplicable)
                m_scada->setControl(m_operationMode == TA_Base_Core::Control);
            m_transport.reset(new TrainVoiceTransport(*m_eventPublisher, bindAddress, 61002));
            m_transport->setFrameSink(m_scada.get());
            m_transport->setKafkaPublishingEnabled(true);
            m_transport->start();
            m_readService.reset(new TrainVoiceReadService(m_transport.get(), m_scada.get()));
            m_restController.reset(new TrainRestController(m_readService.get()));
            std::string restBind = TA_Base_Core::RunParams::getInstance().get("--rest-bind-address");
            if (restBind.empty()) restBind = "0.0.0.0";
            const std::string corsOrigins = TA_Base_Core::RunParams::getInstance().get("--rest-cors-origins");
            m_restServer.reset(new TrainRestServer(restBind, static_cast<unsigned short>(port), *m_restController, corsOrigins));
            m_restServer->start();
        }
        m_genericAgent->run();
        stopServices();
    }
    void TrainVoiceAgent::stopServices()
    {
        std::lock_guard<std::mutex> guard(m_lifecycleLock);
        if (m_transport.get() != 0) m_transport->terminateAndWait();
        if (m_restServer.get() != 0)
        {
            m_restServer->terminateAndWait();
            m_restServer.reset();
        }
        if (m_scada) m_scada->stop();
        m_restController.reset();
        m_readService.reset();
        m_transport.reset();
        m_eventPublisher.reset();
    }
    void TrainVoiceAgent::notifyGroupOffline(const std::string&) {}
    void TrainVoiceAgent::notifyGroupOnline(const std::string&) {}
    void TrainVoiceAgent::agentTerminate() { stopServices(); }
    TA_Base_Bus::IEntity* TrainVoiceAgent::createEntity(TA_Base_Core::IEntityDataPtr data) { return m_scada->createEntity(data); }
    void TrainVoiceAgent::agentSetMonitor()
    {
        std::lock_guard<std::mutex> guard(m_lifecycleLock);
        if (m_transport)
            m_transport->setKafkaPublishingEnabled(true);
        m_operationMode = TA_Base_Core::Monitor;
        m_scada->setControl(false);
    }
    void TrainVoiceAgent::agentSetControl()
    {
        std::lock_guard<std::mutex> guard(m_lifecycleLock);
        m_operationMode = TA_Base_Core::Control;
        m_scada->setControl(true);
        if (m_transport)
            m_transport->setKafkaPublishingEnabled(true);
    }
    void TrainVoiceAgent::registerForStateUpdates() {}
    void TrainVoiceAgent::receiveSpecialisedMessage(const TA_Base_Core::StateUpdateMessageCorbaDef&) {}
    void TrainVoiceAgent::processOnlineUpdate(const TA_Base_Core::ConfigUpdateDetails&) {}
    TA_Base_Bus::DataPoint* TrainVoiceAgent::getDataPoint(unsigned long key) { return m_scada->getDataPoint(key); }
    void TrainVoiceAgent::getAllDataPoints(std::map<unsigned long, TA_Base_Bus::DataPoint*>& points) { m_scada->getAllDataPoints(points); }
    TA_Base_Bus::DataPointFactory* TrainVoiceAgent::getDataPointFactory() { return m_scada->getDataPointFactory(); }
    TA_Base_Bus::DataNode* TrainVoiceAgent::getDataNode(unsigned long) { return 0; }
    void TrainVoiceAgent::getAllDataNodes(std::map<unsigned long, TA_Base_Bus::DataNode*>& nodes) { nodes.clear(); }
}
