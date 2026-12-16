#include "TrainVoiceReadService.h"
#include "TrainVoiceAccessFactory.h"
#include "ITrainVoiceFrameSink.h"
#include "json.hpp"
#include "core/utilities/src/DebugUtil.h"
#include <map>
#include <cstdlib>
#include <limits>
#include <cerrno>

namespace
{
    bool validCallId(const std::string& id)
    {
        if (id.size() != 36) return false;
        for (size_t i = 0; i < id.size(); ++i)
        {
            if (i == 8 || i == 13 || i == 18 || i == 23) { if (id[i] != '-') return false; }
            else if (!((id[i] >= '0' && id[i] <= '9') || (id[i] >= 'a' && id[i] <= 'f'))) return false;
        }
        return true;
    }
    bool safeText(const std::string& text, size_t maxLength)
    {
        if (text.empty() || text.size() > maxLength) return false;
        for (size_t i = 0; i < text.size(); ++i)
            if (text[i] == '\\' || static_cast<unsigned char>(text[i]) < 0x20 || text[i] == 0x7f) return false;
        return true;
    }

}

namespace TA_IRS_App
{
    std::string TrainVoiceReadService::handle(const std::string& method, const std::string& path,
                                               const std::string& body, int& status)
    {
        if (method == "GET" && path == "/health")
        {
            status = m_transport && m_transport->ready() ? 200 : 503;
            return status == 200 ? "{\"status\":\"ok\"}" : "{\"status\":\"starting\",\"reason\":\"train communication not ready\"}";
        }
        try
        {
            if (method == "POST" && path == "/internal/train-voice/forward-frame")
            {
                if (!m_frameSink)
                {
                    status = 503;
                    return "{\"error\":\"DataPoint service unavailable\"}";
                }
                const auto input = nlohmann::json::parse(body);
                if (!input.is_object() || !input.contains("frameBytes") || !input["frameBytes"].is_array() ||
                    input["frameBytes"].size() > 65535 || !input.contains("sourceIp") ||
                    !input["sourceIp"].is_string() || !input.contains("ageMs") ||
                    !input["ageMs"].is_number_unsigned() || input["ageMs"].get<uint64_t>() > 86400000)
                {
                    status = 400;
                    return "{\"error\":\"invalid forwarded frame\"}";
                }
                std::vector<uint8_t> bytes;
                for (const auto &item : input["frameBytes"])
                {
                    if (!item.is_number_unsigned() || item.get<uint64_t>() > 255)
                    {
                        status = 400;
                        return "{\"error\":\"invalid frame byte\"}";
                    }
                    bytes.push_back(static_cast<uint8_t>(item.get<unsigned int>()));
                }
                std::string error;
                if (!m_frameSink->receiveForwardedFrame(bytes, input["sourceIp"].get<std::string>(),
                                                        input["ageMs"].get<unsigned int>(), error))
                {
                    status = error == "invalid heartbeat or RS422 frame" ? 400 : 503;
                    return nlohmann::json({{"error", error}}).dump();
                }
                status = 202;
                return "{\"status\":\"queued\"}";
            }
            if (method == "GET" && path == "/api/train-voice/dva-messages")
            {
                const std::vector<TrainDvaMessage> messages = TrainVoiceAccessFactory::getInstance().getTrainDvaMessages();
                nlohmann::json values = nlohmann::json::array();
                for (const auto& message : messages)
                {
                    nlohmann::json item = {{"messageId", message.messageId}, {"label", message.label},
                        {"selectable", message.messageId >= 0 && message.messageId <= 255}};
                    item["libraryVersion"] = message.hasLibraryVersion ? nlohmann::json(message.libraryVersion) : nlohmann::json(nullptr);
                    values.push_back(item);
                }
                status = 200;
                return nlohmann::json({{"messages", values}}).dump();
            }
            if (method == "GET" && (path == "/api/train-voice/heartbeat" || path == "/api/train-voice/md-di" || path == "/api/train-voice/md-rs422"))
            {
                if (!m_transport)
                {
                    status = 503;
                    return "{\"error\":\"train transport unavailable\"}";
                }
                const uint8_t type = path == "/api/train-voice/heartbeat" ? 0x08 : (path == "/api/train-voice/md-di" ? 0x09 : 0x0d);
                const std::vector<TrainRawMessage> messages = m_transport->rawMessages(type);
                nlohmann::json result = nlohmann::json::array();
                for (const auto& item : messages)
                    result.push_back({{"trainId", item.trainId}, {"sourceDeviceId", (static_cast<unsigned int>(item.sourceType) << 8) | item.sourceIndex},
                        {"sourceIp", item.sourceIp}, {"receivedAtUnixMs", item.receivedAtUnixMs}, {"data", item.data}});
                status = 200;
                return nlohmann::json({{"messages", result}}).dump();
            }
            const std::string requestsPath = "/api/train-voice/call-requests";
            if (method == "GET" && path == requestsPath)
            {
                const std::vector<TrainVoiceCallRequest> rows = TrainVoiceAccessFactory::getInstance().getPendingRequests();
                nlohmann::json values = nlohmann::json::array();
                for (std::vector<TrainVoiceCallRequest>::const_iterator it = rows.begin(); it != rows.end(); ++it)
                    values.push_back({{"requestId", std::to_string(it->requestId)}, {"trainId", it->trainId},
                        {"requestType", it->requestType}, {"sourceDeviceId", it->sourceDeviceId},
                        {"deviceType", (it->sourceDeviceId >> 8) & 0xff}, {"deviceIndex", it->sourceDeviceId & 0xff},
                        {"receivedAt", it->receivedAt}});
                status = 200;
                return nlohmann::json({{"requests", values}}).dump();
            }
            const std::string requestPrefix = requestsPath + "/";
            if (method == "DELETE" && path.compare(0, requestPrefix.size(), requestPrefix) == 0)
            {
                const std::string id = path.substr(requestPrefix.size());
                if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos)
                {
                    status = 400;
                    return "{\"error\":\"invalid requestId\"}";
                }
                char* end = 0;
                errno = 0;
                const unsigned long long requestId = std::strtoull(id.c_str(), &end, 10);
                if (errno == ERANGE || end == id.c_str() || *end || requestId == 0)
                {
                    status = 400;
                    return "{\"error\":\"invalid requestId\"}";
                }
                TrainVoiceAccessFactory::getInstance().removePendingRequest(requestId);
                status = 204;
                return "";
            }
            const std::string callsPath = "/api/train-voice/active-calls";
            if (method == "POST" && path == callsPath)
            {
                const nlohmann::json input = nlohmann::json::parse(body);
                if (!input.is_object() || !input.contains("callId") || !input["callId"].is_string() ||
                    !input.contains("trainId") || !input["trainId"].is_number_unsigned() ||
                    !input.contains("carId") || !input["carId"].is_number_unsigned() ||
                    !input.contains("deviceKey") || !input["deviceKey"].is_number_unsigned() ||
                    !input.contains("audioFunction") || !input["audioFunction"].is_number_unsigned() ||
                    !input.contains("sipExtension") || !input["sipExtension"].is_string() ||
                    !input.contains("sipCallId") || !input["sipCallId"].is_string() ||
                    !input.contains("clientId") || !input["clientId"].is_string())
                {
                    status = 400;
                    return "{\"error\":\"missing or invalid call fields\"}";
                }
                TrainVoiceCall call;
                call.callId = input["callId"].get<std::string>();
                call.sipExtension = input["sipExtension"].get<std::string>();
                call.sipCallId = input["sipCallId"].get<std::string>();
                call.clientId = input["clientId"].get<std::string>();
                const uint64_t trainId = input["trainId"].get<uint64_t>();
                const uint64_t carId = input["carId"].get<uint64_t>();
                const uint64_t deviceKey = input["deviceKey"].get<uint64_t>();
                const uint64_t function = input["audioFunction"].get<uint64_t>();
                if (!validCallId(call.callId) || trainId > 255 || carId == 0 || carId > 0xffffffffULL ||
                    deviceKey == 0 || deviceKey > 0xffffffffULL ||
                    (function != 2 && function != 4 && function != 6 && function != 10 && function != 11) ||
                    !safeText(call.sipExtension, 64) || !safeText(call.sipCallId, 255) || !safeText(call.clientId, 128))
                {
                    status = 400;
                    return "{\"error\":\"invalid call fields\"}";
                }
                call.trainId = static_cast<unsigned long>(trainId);
                call.carId = static_cast<unsigned long>(carId);
                call.deviceKey = static_cast<unsigned long>(deviceKey);
                call.audioFunction = static_cast<unsigned long>(function);
                if (!TrainVoiceAccessFactory::getInstance().addActiveCall(call))
                {
                    status = 409;
                    return "{\"error\":\"callId already exists with different content\"}";
                }
                status = 200;
                return nlohmann::json({{"callId", call.callId}, {"status", "active"}}).dump();
            }
            const std::string callPrefix = callsPath + "/";
            if (method == "DELETE" && path.compare(0, callPrefix.size(), callPrefix) == 0)
            {
                const std::string callId = path.substr(callPrefix.size());
                if (!validCallId(callId))
                {
                    status = 400;
                    return "{\"error\":\"invalid callId\"}";
                }
                TrainVoiceAccessFactory::getInstance().removeActiveCall(callId);
                status = 204;
                return "";
            }
            const std::string prefix = "/api/train-voice/trains/";
            if (method == "POST" && path.compare(0, prefix.size(), prefix) == 0)
            {
                const size_t slash = path.find('/', prefix.size());
                const std::string id = path.substr(prefix.size(), slash == std::string::npos ? std::string::npos : slash - prefix.size());
                char* end = 0;
                const unsigned long trainId = std::strtoul(id.c_str(), &end, 10);
                if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos || end == id.c_str() || *end || trainId > 255 || slash == std::string::npos)
                {
                    status = 400;
                    return "{\"error\":\"invalid train ID\"}";
                }
                const std::string action = path.substr(slash);
                if (action != "/audio-requests" && action != "/live-text" && action != "/md-commands" && action != "/pi-commands")
                {
                    status = 404;
                    return "{\"error\":\"unknown endpoint\"}";
                }
                const nlohmann::json request = nlohmann::json::parse(body);
                if (!request.is_object() || !request.contains("carId") || !request["carId"].is_number_unsigned())
                {
                    status = 400;
                    return "{\"error\":\"carId required\"}";
                }
                const uint64_t carValue = request["carId"].get<uint64_t>();
                if (carValue == 0 || carValue > (std::numeric_limits<unsigned long>::max)())
                {
                    status = 400;
                    return "{\"error\":\"invalid carId\"}";
                }
                const unsigned long carId = static_cast<unsigned long>(carValue);
                const std::vector<TrainVoiceDevice> devices = TrainVoiceAccessFactory::getInstance().getDevices();
                const TrainVoiceDevice* target = 0;
                for (std::vector<TrainVoiceDevice>::const_iterator it = devices.begin(); it != devices.end(); ++it)
                {
                    if (it->carId != carId || it->deviceType != "TCCU") continue;
                    if (target)
                    {
                        status = 409;
                        return "{\"error\":\"multiple TCCU devices\"}";
                    }
                    target = &*it;
                }
                if (!target || target->ipAddress.empty() || target->controlPort == 0 || target->controlPort > 65535 ||
                    target->protocolDeviceId > 65535 || target->trainId > 255)
                {
                    status = 404;
                    return "{\"error\":\"TCCU configuration unavailable\"}";
                }
                if (!m_transport || !m_transport->ready())
                {
                    status = 503;
                    return "{\"error\":\"train transport unavailable\"}";
                }
                TrainFrame frame = {};
                frame.sourceTrainId = 0;
                frame.destinationTrainId = static_cast<uint8_t>(target->trainId);
                frame.sourceDevice[0] = 1;
                frame.sourceDevice[1] = 0x80;
                frame.destinationDevice[0] = static_cast<uint8_t>(target->protocolDeviceId & 0xff);
                frame.destinationDevice[1] = static_cast<uint8_t>(target->protocolDeviceId >> 8);
                std::string error;
                if (action == "/pi-commands")
                {
                    if (!request.contains("command") || !request["command"].is_number_unsigned() ||
                        request["command"].get<uint64_t>() > 255 ||
                        !TrainProtocol::setPiCommand(frame, static_cast<uint8_t>(request["command"].get<uint64_t>()), error))
                    {
                        status = 400;
                        return "{\"error\":\"invalid PI command\"}";
                    }
                    if (!m_transport->send(frame, target->ipAddress, static_cast<unsigned short>(target->controlPort), error))
                    {
                        status = 503;
                        return nlohmann::json({{"error", error}}).dump();
                    }
                    status = 202;
                    return "{\"status\":\"SENT\",\"confirmed\":false}";
                }
                if (action == "/md-commands")
                {
                    if (!request.contains("do0") || !request["do0"].is_number_unsigned() ||
                        !request.contains("do1") || !request["do1"].is_number_unsigned() ||
                        request["do0"].get<uint64_t>() > 255 || request["do1"].get<uint64_t>() > 255)
                    {
                        status = 400;
                        return "{\"error\":\"do0 and do1 must be bytes\"}";
                    }
                    TrainProtocol::setMdCommand(frame, static_cast<uint8_t>(request["do0"].get<uint64_t>()),
                        static_cast<uint8_t>(request["do1"].get<uint64_t>()));
                    if (!m_transport->send(frame, target->ipAddress, static_cast<unsigned short>(target->controlPort), error))
                    {
                        status = 503;
                        return nlohmann::json({{"error", error}}).dump();
                    }
                    status = 202;
                    return "{\"status\":\"SENT\",\"confirmed\":false}";
                }
                if (action == "/live-text")
                {
                    if (!request.contains("text") || !request["text"].is_string())
                    {
                        status = 400;
                        return "{\"error\":\"text required\"}";
                    }
                    const std::string text = request["text"].get<std::string>();
                    if (!TrainProtocol::setLiveText(frame, std::vector<uint8_t>(text.begin(), text.end()), error))
                    {
                        status = 400;
                        return nlohmann::json({{"error", error}}).dump();
                    }
                    frame.destinationDevice[0] = 0xff;
                    frame.destinationDevice[1] = 0xff;
                    const TrainRequestManager::WaitResult sent = m_transport->sendLiveText(frame, target->ipAddress,
                        static_cast<unsigned short>(target->controlPort), error);
                    if (sent == TrainRequestManager::TimedOut)
                    {
                        status = 504;
                        return "{\"error\":\"live text acknowledgement timeout; outcome unknown\"}";
                    }
                    if (sent != TrainRequestManager::Completed)
                    {
                        status = 503;
                        return nlohmann::json({{"error", error.empty() ? "train transport unavailable" : error}})
                            .dump();
                    }
                    status = 200;
                    return "{\"status\":\"ACKNOWLEDGED\",\"confirmed\":true}";
                }
                if (!request.contains("function") || !request["function"].is_number_unsigned() ||
                    !request.contains("start") || !request["start"].is_boolean() ||
                    (request.contains("additional") && !request["additional"].is_number_unsigned()))
                {
                    status = 400;
                    return "{\"error\":\"function and start required\"}";
                }
                const uint64_t function = request["function"].get<uint64_t>();
                const uint64_t additional = request.contains("additional") ? request["additional"].get<uint64_t>() : 0;
                if (function > 255 || additional > 255 || !TrainProtocol::setAudioRequest(frame,
                    static_cast<uint8_t>(function), request["start"].get<bool>(), static_cast<uint8_t>(additional), error))
                {
                    status = 400;
                    return "{\"error\":\"invalid audio request\"}";
                }
                TrainFrame reply = {};
                const TrainRequestManager::WaitResult result = m_transport->request(frame, target->ipAddress,
                    static_cast<unsigned short>(target->controlPort), reply, error);
                if (result == TrainRequestManager::TimedOut)
                {
                    status = 504;
                    return "{\"error\":\"train response timeout; outcome unknown\"}";
                }
                if (result != TrainRequestManager::Completed)
                {
                    status = 503;
                    return "{\"error\":\"train request unavailable\"}";
                }
                uint8_t replyFunction, replyResult;
                std::string calleeInfo;
                if (!TrainProtocol::parseAudioReply(reply, replyFunction, replyResult, calleeInfo, error) || replyResult > 1)
                {
                    status = 502;
                    return "{\"error\":\"invalid train response\"}";
                }
                status = 200;
                nlohmann::json response = {{"trainId", target->trainId}, {"carId", carId}, {"function", replyFunction},
                    {"result", replyResult == 1 ? "PROCEED" : "REJECTED"}, {"calleeInfo", calleeInfo}};
                return response.dump();
            }
            if (method == "GET" && path == "/api/train-voice/trains")
            {
                const std::vector<TrainVoiceDevice> devices = TrainVoiceAccessFactory::getInstance().getDevices();
                nlohmann::json trains = nlohmann::json::array();
                std::map<unsigned long, size_t> trainIndexes;
                std::map<unsigned long, std::pair<size_t, size_t> > carIndexes;
                for (std::vector<TrainVoiceDevice>::const_iterator it = devices.begin(); it != devices.end(); ++it)
                {
                    if (trainIndexes.find(it->trainId) == trainIndexes.end())
                    {
                        trainIndexes[it->trainId] = trains.size();
                        trains.push_back({{"trainId", it->trainId}, {"trainName", it->trainName}, {"cars", nlohmann::json::array()}});
                    }
                    const size_t ti = trainIndexes[it->trainId];
                    if (it->carId == 0) continue;
                    if (carIndexes.find(it->carId) == carIndexes.end())
                    {
                        const size_t ci = trains[ti]["cars"].size();
                        carIndexes[it->carId] = std::make_pair(ti, ci);
                        trains[ti]["cars"].push_back({{"carId", it->carId}, {"carName", it->carName},
                            {"position", it->carPosition}, {"devices", nlohmann::json::array()}});
                    }
                    const size_t ci = carIndexes[it->carId].second;
                    if (it->deviceKey == 0) continue;
                    trains[ti]["cars"][ci]["devices"].push_back({{"deviceKey", it->deviceKey},
                        {"deviceType", it->deviceType}, {"deviceName", it->deviceName},
                        {"protocolDeviceId", it->protocolDeviceId}, {"sipExtension", it->sipExtension}});
                }
                status = 200;
                return nlohmann::json({{"trains", trains}}).dump();
            }
            if (method == "GET" && path == "/api/train-voice/active-calls")
            {
                const std::vector<TrainVoiceCall> calls = TrainVoiceAccessFactory::getInstance().getActiveCalls();
                nlohmann::json values = nlohmann::json::array();
                for (std::vector<TrainVoiceCall>::const_iterator it = calls.begin(); it != calls.end(); ++it)
                    values.push_back({{"callId", it->callId}, {"trainId", it->trainId}, {"carId", it->carId},
                        {"deviceKey", it->deviceKey}, {"audioFunction", it->audioFunction}, {"sipExtension", it->sipExtension},
                        {"sipCallId", it->sipCallId}, {"clientId", it->clientId}, {"startedAt", it->startedAt}});
                status = 200;
                return nlohmann::json({{"calls", values}}).dump();
            }
        }
        catch (const nlohmann::json::exception&)
        {
            status = 400;
            return "{\"error\":\"invalid JSON request\"}";
        }
        catch (...)
        {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "TrainVoiceAgent database query failed");
            status = 503;
            return "{\"error\":\"database unavailable\"}";
        }
        status = 503;
        return "{\"error\":\"train service unavailable\"}";
    }
}
