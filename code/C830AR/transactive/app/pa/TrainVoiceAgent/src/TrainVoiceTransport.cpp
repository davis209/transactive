#include "TrainVoiceTransport.h"
#include "TrainEventConverter.h"
#include "TrainEventPublisher.h"
#include "TrainVoiceAccessFactory.h"
#include "ITrainVoiceFrameSink.h"
#include "core/utilities/src/DebugUtil.h"
#include <algorithm>
#include <exception>
#include <iomanip>
#include <sstream>

namespace TA_IRS_App
{
    TrainVoiceTransport::TrainVoiceTransport(TrainEventPublisher& publisher, const std::string& bindAddress, unsigned short port)
        : TA_Base_Core::Thread("TrainVoiceUdp"), m_publisher(publisher), m_bindAddress(bindAddress), m_port(port),
          m_running(true), m_ready(false), m_sendWaiters(0), m_kafkaPublishingEnabled(true), m_requests(std::chrono::seconds(60)) {}
    TrainVoiceTransport::~TrainVoiceTransport() { terminateAndWait(); }
    void TrainVoiceTransport::setKafkaPublishingEnabled(bool enabled)
    {
        std::lock_guard<std::mutex> guard(m_publisherLock);
        m_kafkaPublishingEnabled = enabled;
    }
    bool TrainVoiceTransport::ready() const { return m_ready && m_running; }
    void TrainVoiceTransport::terminate()
    {
        m_running = false;
        m_ready = false;
        m_requests.cancelAll();
        std::lock_guard<std::mutex> guard(m_liveTextLock);
        m_liveTextCondition.notify_all();
    }
    void TrainVoiceTransport::run()
    {
        while (m_running)
        {
            {
                std::lock_guard<std::mutex> guard(m_publisherLock);
                m_publisher.poll();
            }
            if (!m_ready)
            {
                std::string error;
                {
                    std::lock_guard<std::mutex> guard(m_socketLock);
                    m_ready = m_socket.open(m_bindAddress, m_port, error);
                }
                if (!m_ready)
                {
                    LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Train UDP bind failed: %s", error.c_str());
                    TA_Base_Core::Thread::sleep(1000);
                    continue;
                }
            }
            std::vector<uint8_t> bytes;
            std::string source, error;
            uint16_t sourcePort = 0;
            bool received = false;
            {
                std::lock_guard<std::mutex> guard(m_socketLock);
                received = m_socket.receive(bytes, source, sourcePort, 50, error);
            }
            if (received && m_running)
            {
                std::ostringstream hex;
                const size_t loggedBytes = (std::min)(bytes.size(), static_cast<size_t>(256));
                for (size_t i = 0; i < loggedBytes; ++i)
                    hex << (i == 0 ? "" : " ") << std::uppercase << std::hex << std::setw(2)
                        << std::setfill('0') << static_cast<unsigned int>(bytes[i]);
                LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugDebug,
                    "Train UDP received: source=%s:%u length=%u bytes=%s%s", source.c_str(),
                    static_cast<unsigned int>(sourcePort), static_cast<unsigned int>(bytes.size()),
                    hex.str().c_str(), bytes.size() > loggedBytes ? " ... (truncated)" : "");
                try { handleFrame(bytes, source); }
                catch (const std::exception& ex)
                { LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Train UDP processing failed: source=%s error=%s", source.c_str(), ex.what()); }
                catch (...)
                { LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Train UDP processing failed: source=%s unknown exception", source.c_str()); }
            }
            else if (!error.empty())
            {
                LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Train UDP receive failed: %s", error.c_str());
                m_ready = false;
            }
            while (m_sendWaiters > 0 && m_running) TA_Base_Core::Thread::sleep(1);
        }
        std::lock_guard<std::mutex> guard(m_socketLock);
        m_socket.close();
    }
    TrainRequestManager::WaitResult TrainVoiceTransport::request(const TrainFrame& requestFrame, const std::string& ip,
        unsigned short port, TrainFrame& reply, std::string& error)
    {
        error.clear();
        if (requestFrame.type != 0x01 || requestFrame.data.size() != 4)
        {
            error = "Invalid audio request";
            return TrainRequestManager::Cancelled;
        }
        if (!ready())
        {
            error = "Train transport unavailable";
            return TrainRequestManager::Cancelled;
        }
        TrainRequestManager::TicketPtr ticket = m_requests.reserve(requestFrame.destinationTrainId, requestFrame.data[0], requestFrame.destinationDevice);
        if (!ticket)
        {
            error = "No sequence available";
            return TrainRequestManager::Cancelled;
        }
        TrainFrame frame = requestFrame;
        frame.sequence = ticket->sequence;
        std::vector<uint8_t> bytes;
        if (!TrainProtocol::encode(frame, bytes, error))
        {
            m_requests.cancel(ticket);
            return TrainRequestManager::Cancelled;
        }
        ++m_sendWaiters;
        {
            std::lock_guard<std::mutex> guard(m_socketLock);
            --m_sendWaiters;
            if (!ready() || !m_socket.send(ip, port, bytes, error))
            {
                m_requests.cancel(ticket);
                if (error.empty())
                    error = "Train transport unavailable";
                return TrainRequestManager::Cancelled;
            }
        }
        return m_requests.wait(ticket, std::chrono::seconds(5), reply);
    }
    bool TrainVoiceTransport::send(const TrainFrame& input, const std::string& ip, unsigned short port, std::string& error)
    {
        if (input.type != 0x04 && input.type != 0x25 && input.type != 0x0a)
        {
            error = "Unsupported unacknowledged message";
            return false;
        }
        if (!ready())
        {
            error = "Train transport unavailable";
            return false;
        }
        TrainRequestManager::TicketPtr ticket = m_requests.reserve(input.destinationTrainId, 0, input.destinationDevice);
        if (!ticket)
        {
            error = "No sequence available";
            return false;
        }
        TrainFrame frame = input;
        frame.sequence = ticket->sequence;
        std::vector<uint8_t> bytes;
        if (!TrainProtocol::encode(frame, bytes, error))
        {
            m_requests.cancel(ticket);
            return false;
        }
        bool sent = false;
        ++m_sendWaiters;
        {
            std::lock_guard<std::mutex> guard(m_socketLock);
            --m_sendWaiters;
            if (ready()) sent = m_socket.send(ip, port, bytes, error);
            else error = "Train transport unavailable";
        }
        m_requests.cancel(ticket);
        return sent;
    }
    TrainRequestManager::WaitResult TrainVoiceTransport::sendLiveText(const TrainFrame& frame, const std::string& ip,
        unsigned short port, std::string& error)
    {
        if (frame.type != 0x25)
        {
            error = "Invalid live text request";
            return TrainRequestManager::Cancelled;
        }
        std::lock_guard<std::mutex> serial(m_liveTextSerial);
        std::unique_lock<std::mutex> guard(m_liveTextLock);
        m_liveTextWaiting = true;
        m_liveTextAcknowledged = false;
        m_liveTextSentAt = std::chrono::steady_clock::now();
        if (!send(frame, ip, port, error))
        {
            m_liveTextWaiting = false;
            return TrainRequestManager::Cancelled;
        }
        m_liveTextCondition.wait_for(guard, std::chrono::seconds(5),
                                     [this] { return m_liveTextAcknowledged || !m_running; });
        TrainRequestManager::WaitResult result = m_liveTextAcknowledged ? TrainRequestManager::Completed :
            (m_running ? TrainRequestManager::TimedOut : TrainRequestManager::Cancelled);
        m_liveTextWaiting = false;
        return result;
    }
    std::vector<TrainRawMessage> TrainVoiceTransport::rawMessages(uint8_t type)
    {
        std::lock_guard<std::mutex> guard(m_rawLock);
        std::vector<TrainRawMessage> result;
        for (const auto& item : m_rawMessages) if (item.second.type == type) result.push_back(item.second);
        return result;
    }
    void TrainVoiceTransport::handleFrame(const std::vector<uint8_t>& bytes, const std::string& sourceIp)
    {
        const std::chrono::steady_clock::time_point receivedAt = std::chrono::steady_clock::now();
        TrainFrame frame;
        std::string error;
        if (!TrainProtocol::decode(bytes, frame, error))
        {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                "Train UDP frame decode failed: source=%s error=%s", sourceIp.c_str(), error.c_str());
            return;
        }
        if (frame.type == 0x26)
        {
            std::lock_guard<std::mutex> guard(m_liveTextLock);
            if (m_liveTextWaiting && receivedAt >= m_liveTextSentAt)
            {
                m_liveTextAcknowledged = true;
                m_liveTextCondition.notify_all();
            }
            return;
        }
        if (frame.type == 0x08 || frame.type == 0x09 || frame.type == 0x0d)
        {
            if (m_frameSink && (frame.type == 0x08 || frame.type == 0x0d))
            {
                try { m_frameSink->receiveUdpFrame(bytes, sourceIp); }
                catch (...) { LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Failed to queue train DataPoint frame: source=%s", sourceIp.c_str()); }
            }
            TrainRawMessage item;
            item.trainId = frame.sourceTrainId;
            item.type = frame.type;
            item.sourceIndex = frame.sourceDevice[0];
            item.sourceType = frame.sourceDevice[1];
            item.sourceIp = sourceIp;
            item.receivedAtUnixMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            item.data = frame.data;
            item.frameBytes = bytes;
            const std::string key = std::to_string(item.trainId) + ":" + sourceIp + ":" + std::to_string(item.sourceIndex) + ":" + std::to_string(item.sourceType) + ":" + std::to_string(item.type);
            std::lock_guard<std::mutex> guard(m_rawLock);
            m_rawMessages[key] = item;
            return;
        }
        if (frame.destinationDevice[0] != 1 || frame.destinationDevice[1] != 0x80)
        {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                "Train UDP destination device mismatch: source=%s type=0x%02X sequence=%u destination=0x%02X%02X",
                sourceIp.c_str(), static_cast<unsigned int>(frame.type), static_cast<unsigned int>(frame.sequence),
                static_cast<unsigned int>(frame.destinationDevice[1]), static_cast<unsigned int>(frame.destinationDevice[0]));
            return;
        }
        try
        {
            const std::vector<TrainVoiceDevice> devices = TrainVoiceAccessFactory::getInstance().getDevices();
            bool known = false;
            for (std::vector<TrainVoiceDevice>::const_iterator it = devices.begin(); it != devices.end(); ++it)
                if (it->deviceType == "TCCU" && it->ipAddress == sourceIp)
                {
                    known = true;
                    break;
                }
            if (!known)
            {
                LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                    "Train UDP source is not a configured TCCU: source=%s type=0x%02X sequence=%u",
                    sourceIp.c_str(), static_cast<unsigned int>(frame.type), static_cast<unsigned int>(frame.sequence));
                return;
            }
            if (frame.type == 0x02)
            {
                const TrainRequestManager::ReplyResult result = m_requests.receive(frame);
                if (result == TrainRequestManager::Invalid)
                {
                    uint8_t function, replyResult;
                    std::string calleeInfo;
                    TrainProtocol::parseAudioReply(frame, function, replyResult, calleeInfo, error);
                    LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                        "Train UDP audio reply invalid: source=%s sequence=%u error=%s",
                        sourceIp.c_str(), static_cast<unsigned int>(frame.sequence), error.c_str());
                    return;
                }
                if (result == TrainRequestManager::Unmatched)
                {
                    LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                        "Train UDP audio reply unmatched: source=%s train=%u sequence=%u",
                        sourceIp.c_str(), static_cast<unsigned int>(frame.sourceTrainId), static_cast<unsigned int>(frame.sequence));
                    return;
                }
                if (result != TrainRequestManager::ResetEvent) return;
            }
            std::string eventType, payload;
            if (!TrainEventConverter::convert(frame, eventType, payload, error))
            {
                LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                    "Train UDP event conversion failed: source=%s type=0x%02X sequence=%u error=%s",
                    sourceIp.c_str(), static_cast<unsigned int>(frame.type), static_cast<unsigned int>(frame.sequence), error.c_str());
                return;
            }
            if (eventType == "DriverCallRequested" || (eventType == "PassengerIntercomStateChanged" && frame.data[0] == 1))
            {
                const uint8_t expectedType = eventType == "DriverCallRequested" ? 0x01 : 0x03;
                if (frame.sourceDevice[1] != expectedType || frame.sourceDevice[0] == 0 || frame.sourceDevice[0] == 255)
                {
                    LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Invalid source device for train call request");
                    return;
                }
                const unsigned long sourceId = (static_cast<unsigned long>(frame.sourceDevice[1]) << 8) | frame.sourceDevice[0];
                try { TrainVoiceAccessFactory::getInstance().addPendingRequest(frame.sourceTrainId,
                    eventType == "DriverCallRequested" ? "DRIVER" : "PASSENGER", sourceId); }
                catch (...) { LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Failed to save pending train call request"); }
            }
            {
                std::lock_guard<std::mutex> guard(m_publisherLock);
                if (m_kafkaPublishingEnabled) m_publisher.publish(eventType, payload);
            }
        }
        catch (const std::exception& ex)
        { LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Train UDP event processing failed: source=%s type=0x%02X sequence=%u error=%s", sourceIp.c_str(), static_cast<unsigned int>(frame.type), static_cast<unsigned int>(frame.sequence), ex.what()); }
        catch (...) { LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Train UDP event processing failed: source=%s type=0x%02X sequence=%u unknown exception", sourceIp.c_str(), static_cast<unsigned int>(frame.type), static_cast<unsigned int>(frame.sequence)); }
    }
}
