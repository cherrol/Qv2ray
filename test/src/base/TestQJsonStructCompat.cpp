#include "3rdparty/QJsonStruct/QJsonStruct.hpp"

#include <QJsonArray>
#include <QJsonObject>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

namespace
{
    struct Child
    {
        QString always = QStringLiteral("child");
        int omittedWhenDefault = 7;
        QList<QString> values;

        JSONSTRUCT_COMPARE(Child, always, omittedWhenDefault, values)
        JSONSTRUCT_REGISTER(Child, A(always), F(omittedWhenDefault, values))
    };

    struct Base
    {
        QString baseText;
        bool baseFlag = false;

        JSONSTRUCT_COMPARE(Base, baseText, baseFlag)
        JSONSTRUCT_REGISTER(Base, F(baseText, baseFlag))
    };

    struct Derived : Base
    {
        int localValue = 0;
        Child child;

        JSONSTRUCT_COMPARE(Derived, localValue, child)
        JSONSTRUCT_REGISTER(Derived, F(localValue, child), B(Base))
    };
} // namespace

SCENARIO("Legacy plain-struct JSON declarations retain their persistence contract", "[QJsonStructCompat]")
{
    GIVEN("a legacy model with A and F fields")
    {
        Child child;
        child.omittedWhenDefault = 9;
        child.values = { QStringLiteral("first"), QStringLiteral("second") };

        THEN("F fields at their defaults are omitted and A fields are always present")
        {
            Child defaultsModel;
            const auto defaults = defaultsModel.toJson();
            REQUIRE(defaults.value(QStringLiteral("always")).toString() == QStringLiteral("child"));
            REQUIRE_FALSE(defaults.contains(QStringLiteral("omittedWhenDefault")));
            REQUIRE_FALSE(defaults.contains(QStringLiteral("values")));

            const auto customized = child.toJson();
            REQUIRE(customized.value(QStringLiteral("omittedWhenDefault")).toInt() == 9);
            REQUIRE(customized.value(QStringLiteral("values")).toArray() == QJsonArray({ QStringLiteral("first"), QStringLiteral("second") }));
        }

        THEN("unknown input fields survive a load and serialize round trip")
        {
            QJsonObject input = child.toJson();
            input.insert(QStringLiteral("futureField"), QJsonObject{ { QStringLiteral("enabled"), true } });
            input.insert(QStringLiteral("omittedWhenDefault"), 42);
            const auto restored = Child::fromJson(input);
            REQUIRE(restored.omittedWhenDefault == 42);
            REQUIRE(restored.values == child.values);
            const auto output = restored.toJson();
            REQUIRE(output.value(QStringLiteral("futureField")).toObject().value(QStringLiteral("enabled")).toBool());
            REQUIRE(output.value(QStringLiteral("always")).toString() == QStringLiteral("child"));
            REQUIRE(output.value(QStringLiteral("omittedWhenDefault")).toInt() == 42);
        }
    }

    GIVEN("a legacy model that composes a base declaration")
    {
        Derived value;
        value.baseText = QStringLiteral("from-base");
        value.localValue = 17;
        value.child.values = { QStringLiteral("nested") };

        THEN("base, local and nested fields all round trip and unknown fields remain")
        {
            QJsonObject input = value.toJson();
            REQUIRE(input.value(QStringLiteral("baseText")).toString() == QStringLiteral("from-base"));
            REQUIRE(input.value(QStringLiteral("localValue")).toInt() == 17);
            REQUIRE(input.value(QStringLiteral("child")).toObject().value(QStringLiteral("always")).toString() == QStringLiteral("child"));
            input.insert(QStringLiteral("preserved"), QStringLiteral("value"));
            const auto restored = Derived::fromJson(input);
            REQUIRE(restored.baseText == value.baseText);
            REQUIRE(restored.localValue == 17);
            REQUIRE(restored.child.omittedWhenDefault == 7);
            REQUIRE(restored.child.values == value.child.values);
            REQUIRE(restored.toJson().value(QStringLiteral("preserved")).toString() == QStringLiteral("value"));
        }

        THEN("an absent optional field falls back to the default rather than the previous value")
        {
            Derived restored;
            restored.localValue = 99;
            restored.baseFlag = true;
            restored.loadJson(QJsonObject{});
            REQUIRE(restored.localValue == 0);
            REQUIRE_FALSE(restored.baseFlag);
            REQUIRE(restored.child.omittedWhenDefault == 7);
        }
    }
}
