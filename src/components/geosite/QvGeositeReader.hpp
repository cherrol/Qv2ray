#pragma once
#include "base/qxrayBase.hpp"

namespace qxray::components::geosite
{
    QStringList ReadGeoSiteFromFile(const QString &filepath);
} // namespace qxray::components::geosite

using namespace qxray::components;
using namespace qxray::components::geosite;
