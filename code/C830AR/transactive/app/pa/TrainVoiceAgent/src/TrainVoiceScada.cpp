#include "TrainVoiceScada.h"
#include "TrainProtocol.h"
#include "TrainVoiceBitMapping.h"
#include "TrainVoiceAccessFactory.h"
#include "TrainVoiceForwardClient.h"
#include "json.hpp"
#include "bus/generic_agent/src/IEntity.h"
#include "bus/scada/datapoint_library/src/DataPoint.h"
#include "bus/scada/datapoint_library/src/DataPointFactory.h"
#include "bus/scada/datapoint_library/src/DataPointState.h"
#include "bus/scada/DataPointAgentCorbaDef_Impl/src/DataPointAccessCorbaDef_Impl.h"
#include "core/data_access_interface/entity_access/src/DataPointEntityData.h"
#include "core/data_access_interface/entity_access/src/EntityAccessFactory.h"
#include "core/utilities/src/DebugUtil.h"
#include "core/utilities/src/Hostname.h"
#include <boost/pointer_cast.hpp>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <limits>

namespace
{
std::string shortHostname(std::string name)
{
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    while (!name.empty() && name.back() == '.')
        name.pop_back();
    return name.substr(0, name.find('.'));
}
bool parseAddress(const std::string &address, unsigned long &car, unsigned int &bit)
{
    const size_t dot = address.find('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 == address.size() ||
        address.find('.', dot + 1) != std::string::npos ||
        address.find_first_not_of("0123456789.") != std::string::npos)
        return false;
    try
    {
        const unsigned long long c = std::stoull(address.substr(0, dot));
        const unsigned long long b = std::stoull(address.substr(dot + 1));
        if (!c || c > (std::numeric_limits<unsigned long>::max)() || b > 152)
            return false;
        car = static_cast<unsigned long>(c);
        bit = static_cast<unsigned int>(b);
        return true;
    }
    catch (...)
    {
        return false;
    }
}
} // namespace

namespace TA_IRS_App
{
TrainVoiceScada::TrainVoiceScada(TA_Base_Bus::IDataPointAgent *agent)
    : m_agent(agent), m_factory(new TA_Base_Bus::DataPointFactory(agent)), m_bulk(0), m_access(0), m_control(false),
      m_running(false), m_modeApplied(false), m_transitioning(false), m_locationKey(0), m_port(0),
      m_heartbeatTimeout(15), m_rs422Timeout(30)
{
}
TrainVoiceScada::~TrainVoiceScada()
{
    stop();
    delete m_factory;
}

TA_Base_Bus::IEntity *TrainVoiceScada::createEntity(TA_Base_Core::IEntityDataPtr data)
{
    if (!data || data->getType() != TA_Base_Core::DataPointEntityData::getStaticType())
        return 0;
    TA_Base_Core::DataPointEntityDataPtr config = boost::dynamic_pointer_cast<TA_Base_Core::DataPointEntityData>(data);
    TA_Base_Bus::DataPoint *point = m_factory->createDataPoint(config);
    if (!point)
        return 0;
    std::lock_guard<std::mutex> guard(m_lock);
    m_points[point->getEntityKey()] = point;
    unsigned long car = 0;
    unsigned int bit = 0;
    if (point->getDataPointDataType() != TA_Base_Bus::DPT_BOOLEAN ||
        !parseAddress(point->getDataPointAddress(), car, bit))
        LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                    "Invalid Boolean train DataPoint address/type: key=%lu address=%s", point->getEntityKey(),
                    point->getDataPointAddress().c_str());
    else
    {
        Address address(car, bit);
        if (m_addresses.count(address))
        {
            // Mark both entries unusable rather than arbitrarily updating one.
            m_addresses[address].data = 0;
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Duplicate train DataPoint address: %s",
                        point->getDataPointAddress().c_str());
        }
        else
            m_addresses[address] = Point{point, false, false, false};
    }
    return point;
}
TA_Base_Bus::DataPoint *TrainVoiceScada::getDataPoint(unsigned long key)
{
    std::lock_guard<std::mutex> guard(m_lock);
    const auto it = m_points.find(key);
    return it == m_points.end() ? 0 : it->second;
}
void TrainVoiceScada::getAllDataPoints(std::map<unsigned long, TA_Base_Bus::DataPoint *> &points)
{
    std::lock_guard<std::mutex> guard(m_lock);
    points = m_points;
}
TA_Base_Bus::DataPointFactory *TrainVoiceScada::getDataPointFactory()
{
    return m_factory;
}
void TrainVoiceScada::start(const std::string &name, unsigned long location, unsigned short port,
                            unsigned int heartbeat, unsigned int rs422)
{
    m_locationKey = location;
    m_port = port;
    m_heartbeatTimeout = heartbeat;
    m_rs422Timeout = rs422;
    m_bulk = new TA_Base_Bus::DataPointAgentCorbaDef_Impl(name, m_agent);
    m_access = new TA_Base_Bus::DataPointAccessCorbaDef_Impl(name, m_agent);
    {
        std::lock_guard<std::mutex> guard(m_lock);
        m_running = true;
        m_modeApplied = false;
    }
    m_thread = std::thread(&TrainVoiceScada::worker, this);
    m_timeoutThread = std::thread(&TrainVoiceScada::timeoutWorker, this);
}
void TrainVoiceScada::stop()
{
    {
        std::lock_guard<std::mutex> guard(m_lock);
        m_running = false;
        m_queue.clear();
    }
    m_cv.notify_all();
    m_timeoutCv.notify_all();
    if (m_thread.joinable())
        m_thread.join();
    if (m_timeoutThread.joinable())
        m_timeoutThread.join();
    delete m_access;
    m_access = 0;
    delete m_bulk;
    m_bulk = 0;
}
void TrainVoiceScada::setPoint(Point &point, bool value, bool quality)
{
    if (!point.data)
        return;
    if (point.initialized && point.lastValue == value && point.quality == quality)
        return;
    TA_Base_Bus::DpValue v(point.data->getDataPointDataType(), point.data->getEnumLabelsMap(),
                           point.data->getBooleanLabels());
    v.setBoolean(value);
    TA_Base_Bus::DataPointState state(v, static_cast<unsigned long>(std::time(0)),
                                      quality ? TA_Base_Bus::QUALITY_GOOD_NO_SPECIFIC_REASON
                                              : TA_Base_Bus::QUALITY_BAD_NOT_CONNECTED);
    point.data->updateFieldState(state);
    point.lastValue = value;
    point.quality = quality;
    point.initialized = true;
}
void TrainVoiceScada::setControl(bool control)
{
    std::lock_guard<std::mutex> transitionGuard(m_modeLock);
    {
        std::lock_guard<std::mutex> guard(m_lock);
        if (m_running && m_modeApplied && m_control == control)
            return;
        m_transitioning = true;
        m_control = false;
        m_queue.clear();
        m_lastReceived.clear();
    }
    for (auto &entry : m_points)
    {
        if (control)
            entry.second->setToControlMode();
        else
            entry.second->setToMonitorMode();
    }
    if (m_bulk)
    {
        if (control)
            m_bulk->setToControl();
        else
            m_bulk->setToMonitor();
    }
    if (m_access)
    {
        if (control)
            m_access->setToControl();
        else
            m_access->setToMonitor();
    }
    if (control)
        for (auto &entry : m_addresses)
            if (entry.second.data)
            {
                entry.second.initialized = false;
                setPoint(entry.second, entry.second.lastValue, false);
            }
    {
        std::lock_guard<std::mutex> guard(m_lock);
        m_control = control;
        m_modeApplied = m_running;
        m_transitioning = false;
    }
}
bool TrainVoiceScada::enqueue(const std::vector<uint8_t> &bytes, const std::string &sourceIp, bool forwarded,
                              unsigned int ageMs)
{
    std::lock_guard<std::mutex> guard(m_lock);
    if (!m_running || !m_modeApplied || m_transitioning || (forwarded && !m_control))
        return false;
    if (m_queue.size() >= 256)
        return false;
    m_queue.push_back(
        Frame{bytes, sourceIp, forwarded, std::chrono::steady_clock::now() - std::chrono::milliseconds(ageMs)});
    m_cv.notify_one();
    return true;
}
void TrainVoiceScada::receiveUdpFrame(const std::vector<uint8_t> &bytes, const std::string &sourceIp)
{
    if (!enqueue(bytes, sourceIp, false))
        LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                    "Train DataPoint frame queue unavailable or full: source=%s", sourceIp.c_str());
}
bool TrainVoiceScada::receiveForwardedFrame(const std::vector<uint8_t> &bytes, const std::string &sourceIp,
                                            unsigned int ageMs, std::string &error)
{
    TrainFrame frame;
    std::string decodeError;
    if (!TrainProtocol::decode(bytes, frame, decodeError) ||
        !((frame.type == 0x08 && frame.data.size() == 6) || (frame.type == 0x0d && frame.data.size() == 17)))
    {
        error = "invalid heartbeat or RS422 frame";
        return false;
    }
    const unsigned int timeout = frame.type == 0x08 ? m_heartbeatTimeout : m_rs422Timeout;
    if (ageMs >= timeout * 1000U)
    {
        error = "forwarded frame expired";
        return false;
    }
    if (!enqueue(bytes, sourceIp, true, ageMs))
    {
        error = "not control or queue unavailable";
        return false;
    }
    return true;
}
std::string TrainVoiceScada::findPeer()
{
    const auto now = std::chrono::steady_clock::now();
    if (!m_cachedPeer.empty() && now - m_peerChecked < std::chrono::seconds(60))
        return m_cachedPeer;
    m_cachedPeer.clear();
    m_peerChecked = now;
    TA_Base_Core::IEntityDataList servers =
        TA_Base_Core::EntityAccessFactory::getInstance().getEntitiesOfTypeAtLocation("Server", m_locationKey, false);
    std::vector<std::unique_ptr<TA_Base_Core::IEntityData>> owned;
    for (auto server : servers)
        owned.emplace_back(server);
    std::vector<std::string> addresses;
    for (const auto &server : owned)
        if (server)
            addresses.push_back(server->getAddress());
    if (addresses.size() != 2 || shortHostname(addresses[0]).empty() || shortHostname(addresses[1]).empty())
        return "";
    const std::string local = shortHostname(TA_Base_Core::Hostname::getHostname());
    const bool first = shortHostname(addresses[0]) == local, second = shortHostname(addresses[1]) == local;
    if (first == second)
        return "";
    m_cachedPeer = first ? addresses[1] : addresses[0];
    return m_cachedPeer;
}
void TrainVoiceScada::worker()
{
    for (;;)
    {
        Frame frame;
        bool hasFrame = false;
        {
            std::unique_lock<std::mutex> lock(m_lock);
            m_cv.wait_for(lock, std::chrono::milliseconds(500), [this] { return !m_running || !m_queue.empty(); });
            if (!m_running)
                break;
            if (!m_queue.empty())
            {
                frame = std::move(m_queue.front());
                m_queue.pop_front();
                hasFrame = true;
            }
        }
        try
        {
            if (hasFrame)
                process(frame);
        }
        catch (const std::exception &ex)
        {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Train DataPoint processing failed: %s",
                        ex.what());
        }
        catch (...)
        {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                        "Train DataPoint processing failed: unknown exception");
        }
    }
}
void TrainVoiceScada::timeoutWorker()
{
    for (;;)
    {
        {
            std::unique_lock<std::mutex> lock(m_lock);
            if (m_timeoutCv.wait_for(lock, std::chrono::milliseconds(500), [this] { return !m_running; }))
                break;
        }
        try
        {
            expire();
        }
        catch (const std::exception &ex)
        {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                        "Train DataPoint timeout processing failed: %s", ex.what());
        }
        catch (...)
        {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                        "Train DataPoint timeout processing failed: unknown exception");
        }
    }
}
void TrainVoiceScada::process(const Frame &input)
{
    TrainFrame frame;
    std::string error;
    if (!TrainProtocol::decode(input.bytes, frame, error) ||
        !((frame.type == 0x08 && frame.data.size() == 6) || (frame.type == 0x0d && frame.data.size() == 17)))
    {
        LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Invalid train DataPoint frame: source=%s",
                    input.sourceIp.c_str());
        return;
    }
    bool control;
    {
        std::lock_guard<std::mutex> guard(m_lock);
        control = m_control;
    }
    if (!control)
    {
        if (input.forwarded)
            return;
        const std::string peer = findPeer();
        if (peer.empty())
        {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Cannot identify peer TrainVoiceAgent server");
            return;
        }
        const auto age =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - input.received)
                .count();
        const unsigned int timeout = frame.type == 0x08 ? m_heartbeatTimeout : m_rs422Timeout;
        if (age >= static_cast<long long>(timeout) * 1000)
        {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                        "Train DataPoint frame expired before forwarding");
            return;
        }
        const std::string body =
            nlohmann::json({{"frameBytes", input.bytes}, {"sourceIp", input.sourceIp}, {"ageMs", age}}).dump();
        const int result = postTrainVoiceFrame(peer, m_port, body);
        if (result != 202)
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                        "Train DataPoint forwarding failed: peer=%s status=%d", peer.c_str(), result);
        return;
    }
    const unsigned int deviceId = (static_cast<unsigned int>(frame.sourceDevice[1]) << 8) | frame.sourceDevice[0];
    const auto devices = TrainVoiceAccessFactory::getInstance().getDevices();
    unsigned long carId = 0;
    unsigned int matches = 0;
    for (const auto &device : devices)
        if (device.deviceKey && device.protocolDeviceId == deviceId)
        {
            carId = device.carId;
            ++matches;
        }
    if (matches != 1)
    {
        LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                    "Train DataPoint source device mapping failed: device=%u matches=%u", deviceId, matches);
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const unsigned int timeout = frame.type == 0x08 ? m_heartbeatTimeout : m_rs422Timeout;
    if (now - input.received >= std::chrono::seconds(timeout))
        return;
    std::lock_guard<std::mutex> guard(m_lock);
    if (!m_control)
        return;
    const auto previous = m_lastReceived.find(Stream(carId, frame.type));
    if (previous != m_lastReceived.end() && input.received <= previous->second)
        return;
    m_lastReceived[Stream(carId, frame.type)] = input.received;
    const unsigned int first = frame.type == 0x08 ? 0 : 17;
    const unsigned int last = frame.type == 0x08 ? 16 : 152;
    for (unsigned int bit = first; bit <= last; ++bit)
    {
        auto it = m_addresses.find(Address(carId, bit));
        if (it == m_addresses.end() || !it->second.data)
            continue;
        bool value = false;
        if (trainVoiceBitValue(frame, bit, value))
            setPoint(it->second, value, true);
    }
}
void TrainVoiceScada::expire()
{
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> guard(m_lock);
    if (!m_control)
        return;
    for (auto &entry : m_addresses)
    {
        Point &point = entry.second;
        if (!point.data || !point.quality)
            continue;
        const unsigned char type = entry.first.second <= 16 ? 0x08 : 0x0d;
        const auto it = m_lastReceived.find(Stream(entry.first.first, type));
        const unsigned int timeout = type == 0x08 ? m_heartbeatTimeout : m_rs422Timeout;
        if (it == m_lastReceived.end() || now - it->second >= std::chrono::seconds(timeout))
            setPoint(point, point.lastValue, false);
    }
}
} // namespace TA_IRS_App
