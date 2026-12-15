#include "TisRestController.h"

#include "TisJsonConverter.h"
#include "TisJsonUtil.h"

#include "core/utilities/src/DebugUtil.h"

#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace
{
    template <typename T>
    std::string number(T value)
    {
        std::ostringstream out;
        out << value;
        return out.str();
    }

    std::string accepted()
    {
        std::vector<std::string> fields;
        fields.push_back(TA_IRS_App::TisJsonUtil::property("accepted", "true", true));
        return TA_IRS_App::TisJsonUtil::object(fields);
    }

    unsigned long checkedUnsigned(const std::map<std::string, std::string>& request,
                                  const char* key, unsigned long maximum, unsigned long defaultValue = 0)
    {
        const unsigned long value = TA_IRS_App::TisJsonUtil::parseUnsigned(request, key, defaultValue);
        if (value > maximum) throw std::invalid_argument(std::string("Invalid ") + key);
        return value;
    }
}

namespace TA_IRS_App
{
    TisRestController::TisRestController()
        : m_stisAgent(TA_Base_Bus::TISAgentAccessFactory::getInstance().getSTISAgent())
    {
    }

    std::string TisRestController::handle(const std::string& method, const std::string& path, const std::string& body,
                                          const std::string& sessionId, int& statusCode)
    {
        statusCode = 200;
        try
        {
            if (method == "GET" && path == "/health")
            {
                return TisJsonUtil::object({ TisJsonUtil::property("status", "ok") });
            }

            if (sessionId.empty())
            {
                return error(statusCode, 401, "Missing X-Transactive-Session-Id header");
            }

            if (method == "GET" && path == "/api/tis/stis/library-versions")
            {
                TA_Base_Core::TimeScheduleVersion schedule = m_stisAgent->getCurrentTrainTimeScheduleVersion();
                return TisJsonUtil::object({
                    TisJsonUtil::property("currentStis", number(m_stisAgent->getCurrentSTISMessageLibraryVersion()), true),
                    TisJsonUtil::property("nextStis", number(m_stisAgent->getNextSTISMessageLibraryVersion()), true),
                    TisJsonUtil::property("currentTtis", number(m_stisAgent->getCurrentTTISMessageLibraryVersion()), true),
                    TisJsonUtil::property("nextTtis", number(m_stisAgent->getNextTTISMessageLibraryVersion()), true),
                    TisJsonUtil::property("stationSynchronised", m_stisAgent->isStationLibrarySynchronisationComplete() ? "true" : "false", true),
                    TisJsonUtil::property("trainSynchronised", m_stisAgent->isTrainLibrarySynchronisationComplete() ? "true" : "false", true),
                    TisJsonUtil::property("timeScheduleVersion", number(schedule.version), true),
                    TisJsonUtil::property("timeScheduleKey", number(schedule.timeScheduleKey), true)
                });
            }

            if (method == "GET" && path == "/api/tis/stis/ratis")
            {
                TA_Base_Core::RATISMessageList_var data = m_stisAgent->getAllIncomingRATISMessages();
                return TisJsonConverter::toJson(data.in());
            }

            if (method == "GET" && path == "/api/tis/stis/ratis-vetting")
            {
                return TisJsonUtil::object({
                    TisJsonUtil::property("enabled", m_stisAgent->isRATISVettingOn() ? "true" : "false", true)
                });
            }

            std::string pathId = getPathId(path, "/api/tis/stis/ratis/");
            if (method == "GET" && !pathId.empty())
            {
                TA_Base_Core::RATISMessageDetails_var data =
                    m_stisAgent->getIncomingRATISMessage(std::strtol(pathId.c_str(), 0, 10));
                return TisJsonConverter::toJson(data.in());
            }

            const std::map<std::string, std::string> request = TisJsonUtil::parseFlatObject(body);

            if (method == "POST" && path == "/api/tis/stis/current-display/query")
            {
                TA_Base_Core::STISDestination destination = TisJsonConverter::toStisDestination(request);
                TA_Base_Core::CurrentDisplayingMessage_var data = m_stisAgent->getCurrentDisplayingMessage(destination);
                return TisJsonConverter::toJson(data.in());
            }

            if (method == "POST" && path == "/api/tis/stis/display/predefined")
            {
                TA_Base_Core::STISDestinationList destinations = TisJsonConverter::toStisDestinations(request);
                m_stisAgent->submitPredefinedDisplayRequest(
                    destinations,
                    TisJsonConverter::librarySection(TisJsonUtil::getString(request, "librarySection")),
                    static_cast<CORBA::UShort>(TisJsonUtil::parseUnsigned(request, "libraryVersion", 0)),
                    static_cast<CORBA::UShort>(TisJsonUtil::parseUnsigned(request, "messageTag", 0)),
                    TisJsonUtil::getString(request, "startTime").c_str(),
                    TisJsonUtil::getString(request, "endTime").c_str(),
                    static_cast<CORBA::UShort>(TisJsonUtil::parseUnsigned(request, "priority", 0)),
                    sessionId.c_str());
                return accepted();
            }

            if (method == "POST" && path == "/api/tis/stis/display/free-text")
            {
                TA_Base_Core::STISDestinationList destinations = TisJsonConverter::toStisDestinations(request);
                TA_Base_Core::DisplayAttributes display;
                display.fontType = static_cast<TA_Base_Core::ETTISLEDFontType>(checkedUnsigned(request, "fontType", 1));
                display.rowPosition = static_cast<TA_Base_Core::ETTISRowPosition>(checkedUnsigned(request, "rowPosition", 0));
                display.displayMode = TisJsonConverter::displayMode(TisJsonUtil::getString(request, "displayMode"));
                display.scrollSpeed = static_cast<TA_Base_Core::EScrollSpeed>(TisJsonUtil::parseUnsigned(request, "scrollSpeed", 0));
                display.repeatInterval = static_cast<CORBA::Short>(TisJsonUtil::parseUnsigned(request, "repeatInterval", 0));
                display.displayTime = static_cast<CORBA::Short>(TisJsonUtil::parseUnsigned(request, "displayTime", 0));
                display.justification = TisJsonConverter::justification(TisJsonUtil::getString(request, "justification"));

                TA_Base_Core::PlasmaAttributes plasma;
                plasma.fontType = static_cast<TA_Base_Core::EFontType>(TisJsonUtil::parseUnsigned(request, "plasmaFontType", 0));
                plasma.fontSize = static_cast<TA_Base_Core::EPlasmaFontSize>(TisJsonUtil::parseUnsigned(request, "plasmaFontSize", 0));
                plasma.fontColour = static_cast<TA_Base_Core::EPlasmaColour>(TisJsonUtil::parseUnsigned(request, "plasmaFontColour", 0));
                plasma.backgroundColour = static_cast<TA_Base_Core::EPlasmaColour>(TisJsonUtil::parseUnsigned(request, "plasmaBackgroundColour", 0));

                TA_Base_Core::LEDAttributes led;
                led.fontSize = static_cast<TA_Base_Core::ELEDFontSize>(TisJsonUtil::parseUnsigned(request, "ledFontSize", 0));
                led.intensity = static_cast<TA_Base_Core::ELEDIntensity>(TisJsonUtil::parseUnsigned(request, "ledIntensity", 0));
                led.fontColour = static_cast<TA_Base_Core::ELEDColour>(TisJsonUtil::parseUnsigned(request, "ledFontColour", 0));
                led.backgroundColour = static_cast<TA_Base_Core::ELEDColour>(TisJsonUtil::parseUnsigned(request, "ledBackgroundColour", 0));

                m_stisAgent->submitAdHocDisplayRequest(destinations,
                    TisJsonUtil::getString(request, "messageContent").c_str(),
                    TisJsonUtil::getString(request, "startTime").c_str(),
                    TisJsonUtil::getString(request, "endTime").c_str(),
                    static_cast<CORBA::UShort>(TisJsonUtil::parseUnsigned(request, "priority", 0)),
                    display, plasma, led, sessionId.c_str());
                return accepted();
            }

            if (method == "POST" && path == "/api/tis/stis/display/clear")
            {
                TA_Base_Core::STISDestinationList destinations = TisJsonConverter::toStisDestinations(request);
                m_stisAgent->submitClearRequest(destinations,
                    static_cast<CORBA::UShort>(TisJsonUtil::parseUnsigned(request, "upperPriority", 0)),
                    static_cast<CORBA::UShort>(TisJsonUtil::parseUnsigned(request, "lowerPriority", 0)),
                    sessionId.c_str());
                return accepted();
            }

            if (method == "POST" && path == "/api/tis/stis/pid/control")
            {
                m_stisAgent->submitPIDControlRequest(
                    TisJsonUtil::getString(request, "destination").c_str(),
                    TisJsonConverter::pidControl(TisJsonUtil::getString(request, "command")),
                    sessionId.c_str());
                return accepted();
            }

            if (method == "POST" && path == "/api/tis/stis/pid/lock")
            {
                m_stisAgent->setLockStatus(
                    TisJsonUtil::getString(request, "destination").c_str(),
                    TisJsonUtil::parseBool(request, "locked", true),
                    sessionId.c_str());
                return accepted();
            }

            if (method == "POST" && path == "/api/tis/stis/library/station/upgrade")
            {
                m_stisAgent->upgradePredefinedStationMessageLibrary(
                    static_cast<CORBA::UShort>(TisJsonUtil::parseUnsigned(request, "version", 0)), sessionId.c_str());
                return accepted();
            }

            if (method == "POST" && path == "/api/tis/stis/library/train/upgrade")
            {
                m_stisAgent->upgradePredefinedTrainMessageLibrary(
                    static_cast<CORBA::UShort>(TisJsonUtil::parseUnsigned(request, "version", 0)), sessionId.c_str());
                return accepted();
            }

            if (method == "POST" && path == "/api/tis/stis/ratis")
            {
                m_stisAgent->submitRATISDisplayRequest(
                    TisJsonUtil::getString(request, "messageContent").c_str(),
                    static_cast<CORBA::UShort>(TisJsonUtil::parseUnsigned(request, "priority", 0)),
                    TisJsonUtil::getString(request, "tag").c_str(),
                    TisJsonUtil::getString(request, "destination").c_str(),
                    TisJsonUtil::getString(request, "startTime").c_str(),
                    TisJsonUtil::getString(request, "endTime").c_str(),
                    TisJsonConverter::ratisMessageType(TisJsonUtil::getString(request, "type")),
                    TisJsonUtil::parseBool(request, "overridable", false),
                    TisJsonUtil::parseBool(request, "vetting", false),
                    sessionId.c_str());
                return accepted();
            }

            pathId = getPathId(path, "/api/tis/stis/ratis/", "/vetting-response");
            if (method == "POST" && !pathId.empty())
            {
                m_stisAgent->submitRATISVettingResponse(
                    std::strtol(pathId.c_str(), 0, 10),
                    TisJsonUtil::parseBool(request, "approved", false),
                    static_cast<CORBA::UShort>(TisJsonUtil::parseUnsigned(request, "priority", 0)),
                    TisJsonUtil::getString(request, "content").c_str(),
                    sessionId.c_str());
                return accepted();
            }

            if (method == "POST" && path == "/api/tis/stis/ratis-vetting")
            {
                m_stisAgent->setRATISVetting(TisJsonUtil::parseBool(request, "enabled", false), sessionId.c_str());
                return accepted();
            }

            return error(statusCode, 404, "Unknown endpoint");
        }
        catch (const std::invalid_argument& e)
        {
            return error(statusCode, 400, e.what());
        }
        catch (const CORBA::Exception&)
        {
            return error(statusCode, 502, "TISAgent CORBA call failed");
        }
        catch (const std::exception& e)
        {
            return error(statusCode, 500, e.what());
        }
        catch (...)
        {
            return error(statusCode, 500, "Unknown error");
        }
    }

    std::string TisRestController::error(int& statusCode, int code, const std::string& message)
    {
        statusCode = code;
        return TisJsonUtil::object({
            TisJsonUtil::property("error", message),
            TisJsonUtil::property("status", number(code), true)
        });
    }

    std::string TisRestController::getPathId(const std::string& path, const std::string& prefix, const std::string& suffix) const
    {
        if (path.size() <= prefix.size() + suffix.size()) return "";
        if (path.compare(0, prefix.size(), prefix) != 0) return "";
        if (!suffix.empty() && path.compare(path.size() - suffix.size(), suffix.size(), suffix) != 0) return "";
        const std::string value = path.substr(prefix.size(), path.size() - prefix.size() - suffix.size());
        return value.find('/') == std::string::npos ? value : "";
    }
}
