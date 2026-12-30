#pragma once

#define SET_RUNTIME_CONFIG(conf, val) RuntimeConfig.conf = val();
#define RESTORE_RUNTIME_CONFIG(conf, func) func(RuntimeConfig.conf);

namespace qxray::base
{
    struct qxrayRuntimeConfig
    {
        bool screenShotHideqxray = false;
    };
    inline base::qxrayRuntimeConfig RuntimeConfig = base::qxrayRuntimeConfig();
} // namespace qxray::base
