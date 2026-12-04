#include "../src/TrainRestServer.h"
#include "../src/httplib.h"
#include <cassert>
#include <chrono>
#include <thread>
#include <stdexcept>

class FakeService : public TA_IRS_App::ITrainVoiceService
{
public:
    std::string handle(const std::string&, const std::string& path, const std::string&, int& status)
    { status = path == "/error" ? 503 : 200; return "{\"ok\":true}"; }
};

int main()
{
    FakeService service;
    TA_IRS_App::TrainRestController controller(&service);
    bool invalid = false;
    try { TA_IRS_App::TrainRestServer bad("127.0.0.1", 46750, controller, "*"); }
    catch (const std::invalid_argument&) { invalid = true; }
    assert(invalid);
    TA_IRS_App::TrainRestServer server("127.0.0.1", 46750, controller,
        "https://web.example:8443, http://localhost:3000");
    server.start();
    httplib::Client client("127.0.0.1", 46750);
    client.set_connection_timeout(1, 0);
    httplib::Result ready;
    for (int i = 0; i < 100; ++i)
    {
        ready = client.Get("/health");
        if (ready) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    assert(ready && ready->status == 200);
    httplib::Headers allowed = {{"Origin", "https://web.example:8443"},
        {"Access-Control-Request-Method", "POST"}, {"Access-Control-Request-Headers", "content-type, authorization"}};
    auto preflight = client.Options("/api/train-voice/trains/1/audio-requests", allowed);
    assert(preflight && preflight->status == 204);
    assert(preflight->get_header_value("Access-Control-Allow-Origin") == "https://web.example:8443");
    assert(preflight->get_header_value_count("Access-Control-Allow-Origin") == 1);
    assert(preflight->get_header_value("Access-Control-Allow-Methods").find("POST") != std::string::npos);
    assert(preflight->get_header_value("Access-Control-Allow-Headers").find("Authorization") != std::string::npos);
    assert(preflight->get_header_value("Vary") == "Origin");
    assert(preflight->get_header_value("Access-Control-Allow-Credentials").empty());
    auto response = client.Get("/health", {{"Origin", "http://localhost:3000"}});
    assert(response && response->status == 200 && response->get_header_value("Access-Control-Allow-Origin") == "http://localhost:3000");
    response = client.Get("/error", {{"Origin", "https://web.example:8443"}});
    assert(response && response->status == 503 && response->get_header_value("Access-Control-Allow-Origin") == "https://web.example:8443");
    response = client.Post("/oversized", {{"Origin", "https://web.example:8443"}}, std::string(1024 * 1024 + 1, 'a'), "application/json");
    assert(response && response->status == 413 && response->get_header_value("Access-Control-Allow-Origin") == "https://web.example:8443");
    preflight = client.Options("/health", {{"Origin", "https://untrusted.example"}, {"Access-Control-Request-Method", "POST"}});
    assert(preflight && preflight->status == 403 && preflight->get_header_value("Access-Control-Allow-Origin").empty());
    response = client.Get("/health", {{"Origin", "https://web.example:8444"}});
    assert(response && response->status == 200 && response->get_header_value("Access-Control-Allow-Origin").empty());
    server.terminateAndWait();
    TA_IRS_App::TrainRestServer defaultCors("127.0.0.1", 46751, controller);
    defaultCors.start();
    httplib::Client defaultClient("127.0.0.1", 46751);
    for (int i = 0; i < 100; ++i)
    {
        response = defaultClient.Options("/health", allowed);
        if (response) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    assert(response && response->status == 204 && response->get_header_value("Access-Control-Allow-Origin") == "*");
    assert(response->get_header_value("Access-Control-Allow-Credentials").empty());
    response = defaultClient.Get("/health", {{"Origin", "https://another.example"}});
    assert(response && response->status == 200 && response->get_header_value("Access-Control-Allow-Origin") == "*");
    response = defaultClient.Get("/health", {{"Origin", "null"}});
    assert(response && response->status == 200 && response->get_header_value("Access-Control-Allow-Origin") == "*");
    response = defaultClient.Get("/health");
    assert(response && response->status == 200 && response->get_header_value("Access-Control-Allow-Origin").empty());
    defaultCors.terminateAndWait();
    return 0;
}
