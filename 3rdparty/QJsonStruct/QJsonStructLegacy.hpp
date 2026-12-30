#pragma once
#include "QJsonStructLegacyMacros.hpp"
// Plain-struct compatibility API for existing qxray models after the Qt 6 migration.
// New code may use QJS_PROP / QJS_FUNCTION; these macros retain the serialized schema and value semantics.
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#error "QJsonStruct requires Qt 6.0 or newer."
#endif

#define QJSL_FOREACH_CALL_FUNC(func, ...) QJSL_FOR_EACH(func, __VA_ARGS__)

/// macro to define an operator==
#define ___JSONSTRUCT_DEFAULT_COMPARE_IMPL(x) (this->x == ___another___instance__.x) &&
#define JSONSTRUCT_COMPARE(CLASS, ...)                                                                                                               \
    bool operator==(const CLASS &___another___instance__) const                                                                                      \
    {                                                                                                                                                \
        return QJSL_FOR_EACH(___JSONSTRUCT_DEFAULT_COMPARE_IMPL, __VA_ARGS__) true;                                                                       \
    }

// ============================================================================================
// Load JSON IMPL
#define ___DESERIALIZE_FROM_JSON_CONVERT_B_FUNC_IMPL(name) name::loadJson(___json_object_);
#define ___DESERIALIZE_FROM_JSON_CONVERT_A_FUNC(name) ___DESERIALIZE_FROM_JSON_CONVERT_F_FUNC(name)
#define ___DESERIALIZE_FROM_JSON_CONVERT_B_FUNC(...) _3X_QJSL_FOR_EACH(___DESERIALIZE_FROM_JSON_CONVERT_B_FUNC_IMPL, __VA_ARGS__)
#define ___DESERIALIZE_FROM_JSON_CONVERT_F_FUNC(name)                                                                                                \
    if (___json_object_.toObject().contains(#name))                                                                                                  \
    {                                                                                                                                                \
        JsonStructHelper::Deserialize(this->name, ___json_object_.toObject()[#name]);                                                                \
    }                                                                                                                                                \
    else                                                                                                                                             \
    {                                                                                                                                                \
        this->name = ___qjsonstruct_default_check.name;                                                                                              \
    }

// ============================================================================================
// To JSON IMPL
#define ___SERIALIZE_TO_JSON_CONVERT_F_FUNC(name)                                                                                                    \
    {                                                                                                                                                \
        const auto ___serialized_value_ = JsonStructHelper::Serialize(name);                                                                         \
        if (___serialized_value_.isObject())                                                                                                         \
        {                                                                                                                                            \
            if (!___serialized_value_.toObject().isEmpty())                                                                                          \
                ___json_object_.insert(#name, ___serialized_value_);                                                                                 \
            else                                                                                                                                     \
                ___json_object_.remove(#name);                                                                                                       \
        }                                                                                                                                            \
        else if (!(___qjsonstruct_default_check.name == this->name))                                                                                 \
        {                                                                                                                                            \
            ___json_object_.insert(#name, ___serialized_value_);                                                                                     \
        }                                                                                                                                            \
        else                                                                                                                                         \
        {                                                                                                                                            \
            ___json_object_.remove(#name);                                                                                                           \
        }                                                                                                                                            \
    }
#define ___SERIALIZE_TO_JSON_CONVERT_A_FUNC(name) ___json_object_.insert(#name, JsonStructHelper::Serialize(name));
#define ___SERIALIZE_TO_JSON_CONVERT_B_FUNC_IMPL(name) JsonStructHelper::MergeJson(___json_object_, name::toJson());
#define ___SERIALIZE_TO_JSON_CONVERT_B_FUNC(...) _3X_QJSL_FOR_EACH(___SERIALIZE_TO_JSON_CONVERT_B_FUNC_IMPL, __VA_ARGS__)

// ============================================================================================
// Load JSON Wrapper
#define ___DESERIALIZE_FROM_JSON_CONVERT_FUNC_DECL_A(...) _2X_QJSL_FOR_EACH(___DESERIALIZE_FROM_JSON_CONVERT_A_FUNC, __VA_ARGS__)
#define ___DESERIALIZE_FROM_JSON_CONVERT_FUNC_DECL_F(...) _2X_QJSL_FOR_EACH(___DESERIALIZE_FROM_JSON_CONVERT_F_FUNC, __VA_ARGS__)
#define ___DESERIALIZE_FROM_JSON_CONVERT_FUNC_DECL_B(...) _2X_QJSL_FOR_EACH(___DESERIALIZE_FROM_JSON_CONVERT_B_FUNC, __VA_ARGS__)
#define ___DESERIALIZE_FROM_JSON_EXTRACT_B_F(name_option) ___DESERIALIZE_FROM_JSON_CONVERT_FUNC_DECL_##name_option

// ============================================================================================
// To JSON Wrapper
#define ___SERIALIZE_TO_JSON_CONVERT_FUNC_DECL_A(...) _2X_QJSL_FOR_EACH(___SERIALIZE_TO_JSON_CONVERT_A_FUNC, __VA_ARGS__)
#define ___SERIALIZE_TO_JSON_CONVERT_FUNC_DECL_F(...) _2X_QJSL_FOR_EACH(___SERIALIZE_TO_JSON_CONVERT_F_FUNC, __VA_ARGS__)
#define ___SERIALIZE_TO_JSON_CONVERT_FUNC_DECL_B(...) _2X_QJSL_FOR_EACH(___SERIALIZE_TO_JSON_CONVERT_B_FUNC, __VA_ARGS__)
#define ___SERIALIZE_TO_JSON_EXTRACT_B_F(name_option) ___SERIALIZE_TO_JSON_CONVERT_FUNC_DECL_##name_option

// ============================================================================================
#define JSONSTRUCT_REGISTER_NOCOPYMOVE(___class_type_, ...)                                                                                          \
    QJsonObject ___jsonstruct_raw_object_;                                                                                                           \
                                                                                                                                                     \
    void loadJson(const QJsonValue &___json_object_)                                                                                                 \
    {                                                                                                                                                \
        ___class_type_ ___qjsonstruct_default_check;                                                                                                 \
        ___jsonstruct_raw_object_ = ___json_object_.toObject();                                                                                      \
        QJSL_FOR_EACH(___DESERIALIZE_FROM_JSON_EXTRACT_B_F, __VA_ARGS__);                                                                        \
    }                                                                                                                                                \
    [[nodiscard]] const QJsonObject toJson() const                                                                                                   \
    {                                                                                                                                                \
        ___class_type_ ___qjsonstruct_default_check;                                                                                                 \
        QJsonObject ___json_object_ = ___jsonstruct_raw_object_;                                                                                     \
        QJSL_FOR_EACH(___SERIALIZE_TO_JSON_EXTRACT_B_F, __VA_ARGS__);                                                                            \
        return ___json_object_;                                                                                                                      \
    }

#define JSONSTRUCT_REGISTER(___class_type_, ...)                                                                                                     \
    JSONSTRUCT_REGISTER_NOCOPYMOVE(___class_type_, __VA_ARGS__);                                                                                     \
    [[nodiscard]] static auto fromJson(const QJsonValue &___json_object_)                                                                            \
    {                                                                                                                                                \
        ___class_type_ _t;                                                                                                                           \
        _t.loadJson(___json_object_);                                                                                                                \
        return _t;                                                                                                                                   \
    }
