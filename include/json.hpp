// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// json.hpp - Small, dependency-free JSON value type, parser and serializer.
// Built without exceptions (devkitARM builds with -fno-exceptions).

#pragma once

#include <3ds/types.h>

#include <cstdio>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace forge {
namespace json {

class Value {
public:
    enum class Type : u8 {
        Null,
        Bool,
        Number,
        String,
        Array,
        Object,
    };

    using Member = std::pair<std::string, Value>;
    using ArrayType = std::vector<Value>;
    using ObjectType = std::vector<Member>;

private:
    Type m_type = Type::Null;
    bool m_bool = false;
    s64 m_number = 0;
    std::string m_string;
    ArrayType m_array;
    ObjectType m_object;

public:
    Value() = default;

    static Value makeNull();
    static Value makeBool(bool v);
    static Value makeNumber(s64 v);
    static Value makeString(const std::string& v);
    static Value makeArray();
    static Value makeObject();

    // ---- type queries -------------------------------------------------
    Type type() const { return m_type; }
    bool isNull() const { return m_type == Type::Null; }
    bool isBool() const { return m_type == Type::Bool; }
    bool isNumber() const { return m_type == Type::Number; }
    bool isString() const { return m_type == Type::String; }
    bool isArray() const { return m_type == Type::Array; }
    bool isObject() const { return m_type == Type::Object; }

    // ---- value access -------------------------------------------------
    bool asBool(bool def = false) const { return isBool() ? m_bool : def; }
    s64 asNumber(s64 def = 0) const { return isNumber() ? m_number : def; }
    const std::string& asString(const std::string& def = "") const;

    // ---- array access -------------------------------------------------
    size_t size() const;                    // array element count (0 otherwise)
    const Value* at(size_t index) const;    // null pointer when out of bounds

    // ---- object access ------------------------------------------------
    const Value* find(const std::string& key) const;  // null pointer when absent
    size_t memberCount() const;                       // key/value pairs (0 otherwise)
    const std::string& memberKey(size_t index) const;
    const Value& memberValue(size_t index) const;

    // ---- building -----------------------------------------------------
    bool set(const std::string& key, const Value& value);  // creates key; false if not an object
    bool append(const Value& value);                       // false if not an array
    Value& operator[](const std::string& key);             // creates key on demand
    const Value& operator[](size_t index) const;           // array index accessor (bounds checked)
    bool remove(const std::string& key);

    // ---- (de)serialization --------------------------------------------
    // Parses `src` (UTF-8). Returns false and fills `error` on failure.
    static bool parse(const std::string& src, Value& out, std::string& error);
    // Serializes with two-space indentation per level.
    std::string dump() const;

private:
    void writeString(std::string& out, const std::string& str) const;
    void writeIndent(std::string& out, int depth) const;
    void recurseDump(std::string& out, int depth) const;

    class Parser;
};

} // namespace json
} // namespace forge
