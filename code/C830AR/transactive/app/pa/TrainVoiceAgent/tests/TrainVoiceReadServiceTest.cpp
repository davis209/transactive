#include "../src/TrainVoiceReadService.h"
#include "../src/TrainVoiceAccessFactory.h"
#include "../src/ITrainVoiceFrameSink.h"
#include "../src/json.hpp"
#include <cassert>
#include <stdexcept>
#include <map>

namespace TA_IRS_App
{
    static bool failQuery = false;
    static std::vector<TrainDvaMessage> storedDvaMessages;
    static std::map<std::string, TrainVoiceCall> storedCalls;
    static std::map<unsigned long long, TrainVoiceCallRequest> storedRequests;
    TrainVoiceAccessFactory& TrainVoiceAccessFactory::getInstance() { static TrainVoiceAccessFactory factory; return factory; }
    std::vector<TrainDvaMessage> TrainVoiceAccessFactory::getTrainDvaMessages()
    {
        if (failQuery) throw std::runtime_error("db failed");
        return storedDvaMessages;
    }
    std::vector<TrainVoiceDevice> TrainVoiceAccessFactory::getDevices()
    {
        if (failQuery) throw std::runtime_error("db failed");
        TrainVoiceDevice device = {};
        device.trainId = 1; device.trainName = "Train 1"; device.carId = 2; device.carName = "Car 2";
        device.carPosition = 1; device.deviceKey = 3; device.deviceType = "PI"; device.sipExtension = "1002";
        TrainVoiceDevice tccu = device; tccu.deviceKey = 4; tccu.deviceType = "TCCU"; tccu.protocolDeviceId = 0x0201;
        tccu.ipAddress = "127.0.0.1"; tccu.controlPort = 61001;
        TrainVoiceDevice empty = {}; empty.trainId = 4; empty.trainName = "Train 4";
        return {device, tccu, empty};
    }
    std::vector<TrainVoiceCall> TrainVoiceAccessFactory::getActiveCalls() {
        std::vector<TrainVoiceCall> calls;
        for (std::map<std::string, TrainVoiceCall>::const_iterator i = storedCalls.begin(); i != storedCalls.end(); ++i) calls.push_back(i->second);
        return calls;
    }
    bool TrainVoiceAccessFactory::addActiveCall(const TrainVoiceCall& c) {
        if (failQuery) throw std::runtime_error("db failed");
        std::map<std::string, TrainVoiceCall>::const_iterator it = storedCalls.find(c.callId);
        if (it == storedCalls.end()) { storedCalls[c.callId] = c; return true; }
        const TrainVoiceCall& old = it->second;
        return old.trainId == c.trainId && old.carId == c.carId && old.deviceKey == c.deviceKey &&
            old.audioFunction == c.audioFunction && old.sipExtension == c.sipExtension && old.sipCallId == c.sipCallId && old.clientId == c.clientId;
    }
    void TrainVoiceAccessFactory::removeActiveCall(const std::string& id) {
        if (failQuery) throw std::runtime_error("db failed");
        storedCalls.erase(id);
    }
    std::vector<TrainVoiceCallRequest> TrainVoiceAccessFactory::getPendingRequests() {
        std::vector<TrainVoiceCallRequest> requests;
        for (std::map<unsigned long long, TrainVoiceCallRequest>::const_iterator it = storedRequests.begin(); it != storedRequests.end(); ++it) requests.push_back(it->second);
        return requests;
    }
    void TrainVoiceAccessFactory::removePendingRequest(unsigned long long id) { storedRequests.erase(id); }
}

class FakeFrameSink : public TA_IRS_App::ITrainVoiceFrameSink
{
public:
    std::vector<uint8_t> bytes; std::string source; unsigned int age = 0; bool accept = true;
    void receiveUdpFrame(const std::vector<uint8_t>&, const std::string&) {}
    bool receiveForwardedFrame(const std::vector<uint8_t>& value, const std::string& ip, unsigned int ageMs, std::string& error)
    { bytes = value; source = ip; age = ageMs; if (!accept) error = "not control or queue unavailable"; return accept; }
};

class FakeTransport : public TA_IRS_App::ITrainVoiceTransport
{
public:
    TA_IRS_App::TrainFrame sent = {};
    TA_IRS_App::TrainRequestManager::WaitResult liveResult = TA_IRS_App::TrainRequestManager::Completed;
    std::vector<TA_IRS_App::TrainRawMessage> storedRaw;
    bool ready() const { return true; }
    bool send(const TA_IRS_App::TrainFrame& frame, const std::string&, unsigned short, std::string&) { sent = frame; return true; }
    TA_IRS_App::TrainRequestManager::WaitResult sendLiveText(const TA_IRS_App::TrainFrame& frame, const std::string&, unsigned short, std::string&) { sent = frame; return liveResult; }
    std::vector<TA_IRS_App::TrainRawMessage> rawMessages(uint8_t type) { std::vector<TA_IRS_App::TrainRawMessage> out; for (const auto& item : storedRaw) if (item.type == type) out.push_back(item); return out; }
    TA_IRS_App::TrainRequestManager::WaitResult request(const TA_IRS_App::TrainFrame& frame, const std::string&, unsigned short,
        TA_IRS_App::TrainFrame& reply, std::string&) {
        sent = frame; reply.type = 2; reply.data = {frame.data[0], 1, 49, 50, 51, 52, 53, 54, 0}; return TA_IRS_App::TrainRequestManager::Completed;
    }
};

int main()
{
    TA_IRS_App::TrainVoiceReadService service;
    int status = 0;
    FakeFrameSink sink;
    TA_IRS_App::TrainVoiceReadService forwarded(0, &sink);
    forwarded.handle("POST", "/internal/train-voice/forward-frame", "{\"frameBytes\":[2,255],\"sourceIp\":\"10.0.0.1\",\"ageMs\":12}", status);
    assert(status == 202 && sink.bytes == std::vector<uint8_t>({2,255}) && sink.source == "10.0.0.1" && sink.age == 12);
    forwarded.handle("POST", "/internal/train-voice/forward-frame", "{\"frameBytes\":[256],\"sourceIp\":\"x\",\"ageMs\":0}", status); assert(status == 400);
    sink.accept = false;
    forwarded.handle("POST", "/internal/train-voice/forward-frame", "{\"frameBytes\":[2],\"sourceIp\":\"x\",\"ageMs\":0}", status); assert(status == 503);
    nlohmann::json dva = nlohmann::json::parse(service.handle("GET", "/api/train-voice/dva-messages", "", status));
    assert(status == 200 && dva["messages"].empty());
    TA_IRS_App::storedDvaMessages.push_back({12, "Test", true, 3});
    TA_IRS_App::storedDvaMessages.push_back({300, "Out of range", false, 0});
    TA_IRS_App::storedDvaMessages.push_back({-1, "Negative", true, 0});
    TA_IRS_App::storedDvaMessages.push_back({0, "Minimum", true, 0});
    TA_IRS_App::storedDvaMessages.push_back({255, "Maximum", true, 0});
    TA_IRS_App::storedDvaMessages.push_back({256, "Above maximum", true, 0});
    dva = nlohmann::json::parse(service.handle("GET", "/api/train-voice/dva-messages", "", status));
    assert(status == 200 && dva["messages"].size() == 6);
    assert(dva["messages"][0]["messageId"] == 12 && dva["messages"][0]["libraryVersion"] == 3 && dva["messages"][0]["selectable"] == true);
    assert(dva["messages"][1]["libraryVersion"].is_null() && dva["messages"][1]["selectable"] == false);
    assert(dva["messages"][2]["messageId"] == -1 && dva["messages"][2]["selectable"] == false);
    assert(dva["messages"][3]["selectable"] == true && dva["messages"][4]["selectable"] == true && dva["messages"][5]["selectable"] == false);
    TA_IRS_App::failQuery = true;
    service.handle("GET", "/api/train-voice/dva-messages", "", status); assert(status == 503);
    TA_IRS_App::failQuery = false;
    nlohmann::json result = nlohmann::json::parse(service.handle("GET", "/api/train-voice/trains", "", status));
    assert(status == 200 && result["trains"].size() == 2);
    assert(result["trains"][0]["cars"][0]["devices"][0]["sipExtension"] == "1002");
    assert(result["trains"][1]["cars"].empty());
    service.handle("GET", "/health", "", status); assert(status == 503);
    service.handle("GET", "/api/train-voice/active-calls", "", status); assert(status == 200);
    TA_IRS_App::TrainVoiceCallRequest pending = {};
    pending.requestId = 9007199254740993ULL; pending.trainId = 1; pending.sourceDeviceId = 0x0302; pending.requestType = "PASSENGER";
    TA_IRS_App::storedRequests[pending.requestId] = pending;
    result = nlohmann::json::parse(service.handle("GET", "/api/train-voice/call-requests", "", status));
    assert(status == 200 && result["requests"][0]["requestId"] == "9007199254740993" && result["requests"][0]["deviceIndex"] == 2);
    service.handle("DELETE", "/api/train-voice/call-requests/9007199254740993", "", status); assert(status == 204);
    service.handle("DELETE", "/api/train-voice/call-requests/9007199254740993", "", status); assert(status == 204);
    service.handle("DELETE", "/api/train-voice/call-requests/18446744073709551616", "", status); assert(status == 400);
    const std::string callId = "550e8400-e29b-41d4-a716-446655440000";
    const std::string callBody = "{\"callId\":\"" + callId + "\",\"trainId\":1,\"carId\":2,\"deviceKey\":3,\"audioFunction\":10,\"sipExtension\":\"1002\",\"sipCallId\":\"sip-1\",\"clientId\":\"web-1\"}";
    service.handle("POST", "/api/train-voice/active-calls", callBody, status); assert(status == 200);
    service.handle("POST", "/api/train-voice/active-calls", callBody, status); assert(status == 200);
    nlohmann::json conflicting = nlohmann::json::parse(callBody); conflicting["carId"] = 8;
    service.handle("POST", "/api/train-voice/active-calls", conflicting.dump(), status); assert(status == 409);
    result = nlohmann::json::parse(service.handle("GET", "/api/train-voice/active-calls", "", status));
    assert(status == 200 && result["calls"].size() == 1 && result["calls"][0]["callId"] == callId);
    service.handle("DELETE", "/api/train-voice/active-calls/" + callId, "", status); assert(status == 204);
    service.handle("DELETE", "/api/train-voice/active-calls/" + callId, "", status); assert(status == 204);
    service.handle("DELETE", "/api/train-voice/active-calls/not-a-uuid", "", status); assert(status == 400);
    conflicting["callId"] = "550e8400-e29b-41d4-a716-44665544000A";
    service.handle("POST", "/api/train-voice/active-calls", conflicting.dump(), status); assert(status == 400);
    conflicting["callId"] = callId; conflicting["sipCallId"] = "bad\\value";
    service.handle("POST", "/api/train-voice/active-calls", conflicting.dump(), status); assert(status == 400);
    TA_IRS_App::failQuery = true;
    service.handle("POST", "/api/train-voice/active-calls", callBody, status); assert(status == 503);
    service.handle("DELETE", "/api/train-voice/active-calls/" + callId, "", status); assert(status == 503);
    TA_IRS_App::failQuery = false;
    FakeTransport transport;
    TA_IRS_App::TrainVoiceReadService control(&transport);
    control.handle("POST", "/api/train-voice/trains/0/md-commands", "{\"carId\":2,\"do0\":0,\"do1\":0}", status); assert(status == 202 && transport.sent.destinationTrainId == 1);
    control.handle("POST", "/api/train-voice/trains/255/md-commands", "{\"carId\":2,\"do0\":0,\"do1\":0}", status); assert(status == 202 && transport.sent.destinationTrainId == 1);
    control.handle("POST", "/api/train-voice/trains/256/md-commands", "{\"carId\":2,\"do0\":0,\"do1\":0}", status); assert(status == 400);
    result = nlohmann::json::parse(control.handle("POST", "/api/train-voice/trains/1/audio-requests",
        "{\"carId\":2,\"function\":10,\"start\":true,\"additional\":1}", status));
    assert(status == 200 && result["result"] == "PROCEED" && transport.sent.data[0] == 10);
    assert(result["calleeInfo"] == "123456");
    control.handle("POST", "/api/train-voice/trains/1/audio-requests", "{\"carId\":2,\"function\":4,\"start\":true,\"additional\":12}", status);
    assert(status == 200 && transport.sent.data[0] == 4 && transport.sent.data[2] == 12);
    result = nlohmann::json::parse(control.handle("POST", "/api/train-voice/trains/99/audio-requests",
        "{\"carId\":2,\"function\":10,\"start\":true,\"additional\":1}", status));
    assert(status == 200 && result["trainId"] == 1 && transport.sent.destinationTrainId == 1);
    result = nlohmann::json::parse(control.handle("POST", "/api/train-voice/trains/1/live-text",
        "{\"carId\":2,\"text\":\"Hello\"}", status));
    assert(status == 200 && transport.sent.destinationDevice[0] == 0xff && transport.sent.destinationDevice[1] == 0xff && transport.sent.type == 0x25 && transport.sent.data[0] == 5);
    control.handle("POST", "/api/train-voice/trains/1/live-text", "{\"carId\":2,\"text\":\"\"}", status);
    assert(status == 200 && transport.sent.data[0] == 0);
    control.handle("POST", "/api/train-voice/trains/1/live-text", "{\"carId\":2,\"text\":\"\\u4e2d\"}", status);
    assert(status == 200 && transport.sent.data == std::vector<uint8_t>({3, 0xe4, 0xb8, 0xad}));
    transport.liveResult = TA_IRS_App::TrainRequestManager::TimedOut;
    control.handle("POST", "/api/train-voice/trains/1/live-text", "{\"carId\":2,\"text\":\"hello\"}", status);
    assert(status == 504);
    transport.liveResult = TA_IRS_App::TrainRequestManager::Completed;
    control.handle("POST", "/api/train-voice/trains/1/live-text", "{\"carId\":2,\"text\":\"" + std::string(256, 'a') + "\"}", status);
    assert(status == 400);
    control.handle("POST", "/api/train-voice/trains/1/md-commands", "{\"carId\":2,\"do0\":128,\"do1\":2}", status);
    assert(status == 202 && transport.sent.type == 0x0a && transport.sent.data == std::vector<uint8_t>({128, 2, 0}));
    control.handle("POST", "/api/train-voice/trains/1/md-commands", "{\"carId\":2,\"do0\":256,\"do1\":0}", status);
    assert(status == 400);
    control.handle("POST", "/api/train-voice/trains/1/pi-commands", "{\"carId\":2,\"command\":1}", status);
    assert(status == 202 && transport.sent.type == 0x04 && transport.sent.data == std::vector<uint8_t>({1, 0}));
    assert(transport.sent.destinationDevice[0] == 1 && transport.sent.destinationDevice[1] == 2);
    for (int command : {0, 2, 3, 10}) {
        control.handle("POST", "/api/train-voice/trains/1/pi-commands", "{\"carId\":2,\"command\":" + std::to_string(command) + "}", status);
        assert(status == 202 && transport.sent.data[0] == command);
    }
    control.handle("POST", "/api/train-voice/trains/1/pi-commands", "{\"carId\":2,\"command\":4}", status);
    assert(status == 400);
    control.handle("POST", "/api/train-voice/trains/1/pi-commands", "{\"carId\":2,\"command\":256}", status);
    assert(status == 400);
    control.handle("POST", "/api/train-voice/trains/1/train-information", "{}", status); assert(status == 404);
    result = nlohmann::json::parse(control.handle("GET", "/api/train-voice/md-di", "", status)); assert(status == 200 && result["messages"].empty());
    TA_IRS_App::TrainRawMessage raw = {}; raw.type = 0x09; raw.trainId = 1; raw.sourceIndex = 2; raw.sourceType = 2;
    raw.sourceIp = "127.0.0.1"; raw.receivedAtUnixMs = 123456789; raw.data = {0, 255}; raw.frameBytes = {2, 3};
    transport.storedRaw.push_back(raw);
    result = nlohmann::json::parse(control.handle("GET", "/api/train-voice/md-di", "", status));
    assert(status == 200 && result["messages"].size() == 1 && result["messages"][0]["data"][1] == 255 && result["messages"][0]["receivedAtUnixMs"] == 123456789);
    assert(!result["messages"][0].contains("frameBytes"));
    result = nlohmann::json::parse(control.handle("GET", "/api/train-voice/md-rs422", "", status)); assert(status == 200 && result["messages"].empty());
    raw.type = 0x08; raw.data = {4, 5, 6}; transport.storedRaw.push_back(raw);
    result = nlohmann::json::parse(control.handle("GET", "/api/train-voice/heartbeat", "", status));
    assert(status == 200 && result["messages"].size() == 1 && result["messages"][0]["data"][0] == 4);
    assert(!result["messages"][0].contains("frameBytes"));
    raw.type = 0x0d; transport.storedRaw.push_back(raw);
    result = nlohmann::json::parse(control.handle("GET", "/api/train-voice/md-rs422", "", status));
    assert(status == 200 && result["messages"].size() == 1 && !result["messages"][0].contains("frameBytes"));
    TA_IRS_App::failQuery = true;
    service.handle("GET", "/api/train-voice/trains", "", status); assert(status == 503);
    return 0;
}
