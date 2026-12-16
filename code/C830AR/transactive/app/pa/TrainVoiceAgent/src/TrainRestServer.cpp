#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "httplib.h"
#include "TrainRestServer.h"
#include "core/utilities/src/DebugUtil.h"
#include <stdexcept>

namespace
{
    std::set<std::string> parseCorsOrigins(const std::string& value)
    {
        std::set<std::string> result;
        size_t start = 0;
        while (start < value.size())
        {
            const size_t comma = value.find(',', start);
            std::string origin = value.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            const size_t first = origin.find_first_not_of(" \t"), last = origin.find_last_not_of(" \t");
            if (first == std::string::npos) throw std::invalid_argument("Empty CORS origin");
            origin = origin.substr(first, last - first + 1);
            const size_t prefix = origin.compare(0, 7, "http://") == 0 ? 7 :
                                  origin.compare(0, 8, "https://") == 0 ? 8 : 0;
            if (prefix == 0 || origin.size() == prefix || origin.find_first_of(" \t\r\n/?#@*", prefix) != std::string::npos)
                throw std::invalid_argument("Invalid CORS origin: expected http(s)://host[:port]");
            result.insert(origin);
            if (comma == std::string::npos) break;
            start = comma + 1;
            if (start == value.size()) throw std::invalid_argument("Empty CORS origin");
        }
        return result;
    }
}

namespace TA_IRS_App
{
    TrainRestServer::TrainRestServer(const std::string& bindAddress, unsigned short port, TrainRestController& controller,
                                     const std::string& corsOrigins)
        : TA_Base_Core::Thread("TrainVoiceRestServer"), m_port(port), m_bindAddress(bindAddress), m_controller(controller),
          m_corsAllowAll(corsOrigins.empty()), m_corsOrigins(parseCorsOrigins(corsOrigins)), m_server(new httplib::Server())
    {
        const auto isCorsAllowed = [this](const httplib::Request& request) -> bool {
            const std::string origin = request.get_header_value("Origin");
            return !origin.empty() && (m_corsAllowAll || m_corsOrigins.find(origin) != m_corsOrigins.end());
        };
        m_server->set_pre_routing_handler([](const httplib::Request& request, httplib::Response&) {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugInfo,
                "TrainVoiceAgent REST request received: client=%s method=%s path=%s",
                request.remote_addr.c_str(), request.method.c_str(), request.path.c_str());
            return httplib::Server::HandlerResponse::Unhandled;
        });
        m_server->set_logger([](const httplib::Request& request, const httplib::Response& response) {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugInfo,
                "TrainVoiceAgent REST response: client=%s method=%s path=%s status=%d",
                request.remote_addr.c_str(), request.method.c_str(), request.path.c_str(), response.status);
        });
        m_server->set_post_routing_handler([this, isCorsAllowed](const httplib::Request& request, httplib::Response& response) {
            response.set_header("Vary", "Origin");
            if (!isCorsAllowed(request)) return;
            response.set_header("Access-Control-Allow-Origin", m_corsAllowAll ? "*" : request.get_header_value("Origin"));
            response.set_header("Access-Control-Allow-Methods", "GET, POST, DELETE, OPTIONS");
            response.set_header("Access-Control-Allow-Headers", "Content-Type, Authorization");
            response.set_header("Access-Control-Max-Age", "600");
        });
        m_server->Options(".*", [isCorsAllowed](const httplib::Request& request, httplib::Response& response) {
            response.status = isCorsAllowed(request) ? 204 : 403;
        });
        const auto handler = [this](const httplib::Request& request, httplib::Response& response) {
            int status = 200;
            const std::string body = m_controller.handle(request.method, request.target, request.body, status);
            response.status = status;
            response.set_content(body, "application/json");
        };
        m_server->Get(".*", handler);
        m_server->Post(".*", handler);
        m_server->Delete(".*", handler);
        m_server->set_payload_max_length(1024 * 1024);
    }
    TrainRestServer::~TrainRestServer()
    {
        terminate();
        delete m_server;
    }
    void TrainRestServer::run()
    {
        if (!m_server->listen(m_bindAddress.c_str(), m_port))
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "TrainVoiceAgent REST listen failed on %u", m_port);
    }
    void TrainRestServer::terminate() { if (m_server != 0) m_server->stop(); }
}
