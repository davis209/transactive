#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "TrainVoiceForwardClient.h"
#include "httplib.h"
namespace TA_IRS_App
{
int postTrainVoiceFrame(const std::string &host, unsigned short port, const std::string &body)
{
    httplib::Client client(host, port);
    client.set_connection_timeout(1, 0);
    client.set_read_timeout(1, 0);
    client.set_write_timeout(1, 0);
    const auto result = client.Post("/internal/train-voice/forward-frame", body, "application/json");
    return result ? result->status : 0;
}
} // namespace TA_IRS_App
