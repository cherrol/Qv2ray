#pragma once
#include "base/qxrayBase.hpp"
namespace qxray::core::connection::connectionIO
{
    CONFIGROOT ConvertConfigFromFile(const QString &sourceFilePath, bool importComplex);
} // namespace qxray::core::connection::connectionIO

using namespace qxray::core::connection;
using namespace qxray::core::connection::connectionIO;
