#pragma once
#include "ITrainVoiceFrameSink.h"
#include "core/data_access_interface/entity_access/src/IEntityData.h"
#include "bus/scada/DataPointAgentCorbaDef_Impl/src/DataPointAgentCorbaDef_Impl.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

namespace TA_Base_Bus
{
class IEntity;
class DataPointAccessCorbaDef_Impl;
class DataPointFactory;
} // namespace TA_Base_Bus
namespace TA_IRS_App
{
class TrainVoiceScada : public ITrainVoiceFrameSink
{
  public:
    explicit TrainVoiceScada(TA_Base_Bus::IDataPointAgent *agent);
    ~TrainVoiceScada();
    TA_Base_Bus::IEntity *createEntity(TA_Base_Core::IEntityDataPtr data);
    TA_Base_Bus::DataPoint *getDataPoint(unsigned long key);
    void getAllDataPoints(std::map<unsigned long, TA_Base_Bus::DataPoint *> &points);
    TA_Base_Bus::DataPointFactory *getDataPointFactory();
    void start(const std::string &agentName, unsigned long locationKey, unsigned short restPort,
               unsigned int heartbeatTimeout, unsigned int rs422Timeout);
    void stop();
    void setControl(bool control);
    void receiveUdpFrame(const std::vector<uint8_t> &bytes, const std::string &sourceIp);
    bool receiveForwardedFrame(const std::vector<uint8_t> &bytes, const std::string &sourceIp, unsigned int ageMs,
                               std::string &error);

  private:
    struct Point
    {
        TA_Base_Bus::DataPoint *data;
        bool lastValue;
        bool quality;
        bool initialized;
    };
    struct Frame
    {
        std::vector<uint8_t> bytes;
        std::string sourceIp;
        bool forwarded;
        std::chrono::steady_clock::time_point received;
    };
    typedef std::pair<unsigned long, unsigned int> Address;
    typedef std::pair<unsigned long, unsigned char> Stream;
    bool enqueue(const std::vector<uint8_t> &bytes, const std::string &sourceIp, bool forwarded,
                 unsigned int ageMs = 0);
    void worker();
    void timeoutWorker();
    void process(const Frame &frame);
    void expire();
    void setPoint(Point &point, bool value, bool quality);
    std::string findPeer();
    TA_Base_Bus::IDataPointAgent *m_agent;
    TA_Base_Bus::DataPointFactory *m_factory;
    TA_Base_Bus::DataPointAgentCorbaDef_Impl *m_bulk;
    TA_Base_Bus::DataPointAccessCorbaDef_Impl *m_access;
    std::map<unsigned long, TA_Base_Bus::DataPoint *> m_points;
    std::map<Address, Point> m_addresses;
    std::map<Stream, std::chrono::steady_clock::time_point> m_lastReceived;
    std::mutex m_lock;
    std::mutex m_modeLock;
    std::condition_variable m_cv;
    std::condition_variable m_timeoutCv;
    std::deque<Frame> m_queue;
    std::thread m_thread;
    std::thread m_timeoutThread;
    bool m_control, m_running, m_modeApplied, m_transitioning;
    unsigned long m_locationKey;
    unsigned short m_port;
    unsigned int m_heartbeatTimeout, m_rs422Timeout;
    std::string m_cachedPeer;
    std::chrono::steady_clock::time_point m_peerChecked;
};
} // namespace TA_IRS_App
