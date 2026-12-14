#include "TrainEventPublisher.h"
#include "json.hpp"
#include "core/utilities/src/DebugUtil.h"
#if defined(USE_LIBRDKAFKA)
#include <rdkafka.h>
#endif

namespace TA_IRS_App
{
#if defined(USE_LIBRDKAFKA)
    namespace
    {
        void deliveryReport(rd_kafka_t*, const rd_kafka_message_t* message, void*)
        {
            std::string eventType = "unknown";
            try
            {
                if (message->payload != 0 && message->len != 0)
                {
                    const char* begin = static_cast<const char*>(message->payload);
                    const nlohmann::json envelope = nlohmann::json::parse(begin, begin + message->len);
                    if (envelope.contains("eventType") && envelope["eventType"].is_string())
                        eventType = envelope["eventType"].get<std::string>();
                }
            }
            catch (const nlohmann::json::exception&) {}
            const char* topic = message->rkt ? rd_kafka_topic_name(message->rkt) : "unknown";
            if (message->err == RD_KAFKA_RESP_ERR_NO_ERROR)
                LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugInfo,
                            "Kafka delivery succeeded: topic=%s eventType=%s partition=%d offset=%lld",
                            topic, eventType.c_str(), static_cast<int>(message->partition),
                            static_cast<long long>(message->offset));
            else if (message->err == RD_KAFKA_RESP_ERR__PURGE_INFLIGHT)
                LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                            "Kafka delivery outcome unknown: topic=%s eventType=%s reason=%s",
                            topic, eventType.c_str(), rd_kafka_message_errstr(message));
            else
                LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                            "Kafka delivery failed: topic=%s eventType=%s reason=%s",
                            topic, eventType.c_str(), rd_kafka_message_errstr(message));
        }
    }
#endif
    TrainEventPublisher::TrainEventPublisher(const std::string& servers, const std::string& prefix)
        : m_topic((prefix.empty() ? "trainvoice" : prefix) + ".events"), m_producer(0)
    {
#if defined(USE_LIBRDKAFKA)
        if (servers.empty()) return;
        char error[512] = {0};
        rd_kafka_conf_t* conf = rd_kafka_conf_new();
        if (rd_kafka_conf_set(conf, "bootstrap.servers", servers.c_str(), error, sizeof(error)) != RD_KAFKA_CONF_OK)
        {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Kafka configuration failed: %s", error);
            rd_kafka_conf_destroy(conf);
            return;
        }
        rd_kafka_conf_set_dr_msg_cb(conf, deliveryReport);
        m_producer = rd_kafka_new(RD_KAFKA_PRODUCER, conf, error, sizeof(error));
        if (m_producer == 0)
        {
            rd_kafka_conf_destroy(conf);
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError, "Kafka producer creation failed: %s", error);
        }
#else
        (void)servers;
#endif
    }
    TrainEventPublisher::~TrainEventPublisher()
    {
#if defined(USE_LIBRDKAFKA)
        if (m_producer != 0)
        {
            rd_kafka_t* producer = static_cast<rd_kafka_t*>(m_producer);
            if (rd_kafka_flush(producer, 5000) != RD_KAFKA_RESP_ERR_NO_ERROR)
            {
                LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                            "Kafka shutdown flush timed out: topic=%s remaining=%d",
                            m_topic.c_str(), rd_kafka_outq_len(producer));
                rd_kafka_purge(producer, RD_KAFKA_PURGE_F_QUEUE | RD_KAFKA_PURGE_F_INFLIGHT);
                rd_kafka_poll(producer, 0);
            }
            rd_kafka_destroy(producer);
        }
#endif
    }
    void TrainEventPublisher::poll()
    {
#if defined(USE_LIBRDKAFKA)
        if (m_producer != 0) rd_kafka_poll(static_cast<rd_kafka_t*>(m_producer), 0);
#endif
    }
    bool TrainEventPublisher::publish(const std::string& eventType, const std::string& payloadJson)
    {
        if (eventType.empty() || m_producer == 0)
        {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                        "Kafka enqueue failed: topic=%s eventType=%s reason=%s", m_topic.c_str(), eventType.c_str(),
                        eventType.empty() ? "empty event type" : "producer unavailable");
            return false;
        }
        try
        {
            nlohmann::json envelope;
            envelope["eventType"] = eventType;
            envelope["payload"] = nlohmann::json::parse(payloadJson);
            const std::string value = envelope.dump();
#if defined(USE_LIBRDKAFKA)
            const char emptyKey = '\0';
            rd_kafka_resp_err_t result = rd_kafka_producev(
                static_cast<rd_kafka_t*>(m_producer), RD_KAFKA_V_TOPIC(m_topic.c_str()),
                RD_KAFKA_V_MSGFLAGS(RD_KAFKA_MSG_F_COPY), RD_KAFKA_V_KEY(&emptyKey, 0),
                RD_KAFKA_V_VALUE(const_cast<char*>(value.data()), value.size()), RD_KAFKA_V_END);
            if (result == RD_KAFKA_RESP_ERR_NO_ERROR)
                LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugInfo,
                            "Kafka enqueue succeeded: topic=%s eventType=%s",
                            m_topic.c_str(), eventType.c_str());
            else
                LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                            "Kafka enqueue failed: topic=%s eventType=%s reason=%s",
                            m_topic.c_str(), eventType.c_str(), rd_kafka_err2str(result));
            rd_kafka_poll(static_cast<rd_kafka_t*>(m_producer), 0);
            return result == RD_KAFKA_RESP_ERR_NO_ERROR;
#else
            return false;
#endif
        }
        catch (const nlohmann::json::exception& ex)
        {
            LOG_GENERIC(SourceInfo, TA_Base_Core::DebugUtil::DebugError,
                        "Kafka enqueue failed: topic=%s eventType=%s reason=invalid JSON: %s",
                        m_topic.c_str(), eventType.c_str(), ex.what());
            return false;
        }
    }
}
