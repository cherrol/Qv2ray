#pragma once

namespace qxray::components::autolaunch
{
    bool GetLaunchAtLoginStatus();
    void SetLaunchAtLoginStatus(bool enable);
} // namespace qxray::components::autolaunch

using namespace qxray::components;
using namespace qxray::components::autolaunch;
