#pragma once
#include "base/models/ProtocolObjectModels.hpp"

// GUI TOOLS
#define RED(obj)                                                                                                                                     \
    {                                                                                                                                                \
        auto _temp = obj->palette();                                                                                                                 \
        _temp.setColor(QPalette::Text, Qt::red);                                                                                                     \
        obj->setPalette(_temp);                                                                                                                      \
    }

#define BLACK(obj) obj->setPalette(QWidget::palette());

// The built-in protocol plugin uses the same protocol models as the core
// serializers instead of maintaining a second, drifting copy.
using namespace qxray::base::objects::protocol;
