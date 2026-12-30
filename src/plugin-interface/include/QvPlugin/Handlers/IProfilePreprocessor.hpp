#pragma once

#include "QvPlugin/Common/CommonTypes.hpp"

namespace qxrayPlugin::Profile
{
    class IProfilePreprocessor
    {
      public:
        IProfilePreprocessor() = default;
        virtual ~IProfilePreprocessor() = default;
        virtual ProfileContent PreprocessProfile(const ProfileContent &) = 0;
    };
} // namespace qxrayPlugin::Profile
