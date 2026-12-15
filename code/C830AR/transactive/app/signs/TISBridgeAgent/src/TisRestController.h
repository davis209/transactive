#pragma once

#include <map>
#include <string>

#include "bus/signs_4669/TisManagerIDL/src/ISTISManagerCorbaDef.h"
#include "bus/signs_4669/tis_agent_access/src/TISAgentAccessFactory.h"
#include "core/naming/src/NamedObject.h"

namespace TA_IRS_App
{
    typedef TA_Base_Core::NamedObject<TA_Base_Bus::ISTISManagerCorbaDef,
        TA_Base_Bus::ISTISManagerCorbaDef_ptr,
        TA_Base_Bus::ISTISManagerCorbaDef_var> STISAgentNamedObject;

    class TisRestController
    {
    public:
        TisRestController();

        std::string handle(const std::string& method, const std::string& path, const std::string& body,
                           const std::string& sessionId, int& statusCode);

    private:
        std::string error(int& statusCode, int code, const std::string& message);
        std::string getPathId(const std::string& path, const std::string& prefix, const std::string& suffix = "") const;

        STISAgentNamedObject& m_stisAgent;
    };
}
