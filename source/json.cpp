// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// json.cpp

#include "json.hpp"

#include <cstdlib>

namespace forge {
namespace json {

// ---------------------------------------------------------------------------
// Value construction helpers
// ---------------------------------------------------------------------------

Value Value::makeNull() { return Value(); }

Value Value::makeBool(bool v) {
    Value out;
    out.m_type = Type::Bool;
    out.m_bool = v;
    return out;
}

Value Value::makeNumber(s64 v) {
    Value out;
    out.m_type = Type::Number;
    out.m_number = v;
    return out;
}

Value Value::makeString(const std::string& v) {
    Value out;
    out.m_type = Type::String;
    out.m_string = v;
    return out;
}

Value Value::makeArray() {
    Value out;
    out.m_type = Type::Array;
    return out;
}

Value Value::makeObject() {
    Value out;
    out.m_type = Type::Object;
    return out;
}

const std::string& Value::asString(const std::string& def) const {
    return isString() ? m_string : def;
}

size_t Value::size() const {
    return isArray() ? m_array.size() : 0;
}

const Value* Value::at(size_t index) const {
    if (!isArray() || index >= m_array.size())
        return nullptr;
    return &m_array[index];
}

const Value* Value::find(const std::string& key) const {
    if (!isObject())
        return nullptr;
    for (const Member& member : m_object) {
        if (member.first == key)
            return &member.second;
    }
    return nullptr;
}

size_t Value::memberCount() const {
    return isObject() ? m_object.size() : 0;
}

const std::string& Value::memberKey(size_t index) const {
    static const std::string s_empty;
    if (!isObject() || index >= m_object.size())
        return s_empty;
    return m_object[index].first;
}

const Value& Value::memberValue(size_t index) const {
    static const Value s_null;
    if (!isObject() || index >= m_object.size())
        return s_null;
    return m_object[index].second;
}

bool Value::set(const std::string& key, const Value& value) {
    if (!isObject())
        return false;
    for (Member& member : m_object) {
        if (member.first == key) {
            member.second = value;
            return true;
        }
    }
    m_object.push_back(Member(key, value));
    return true;
}

bool Value::append(const Value& value) {
    if (!isArray())
        return false;
    m_array.push_back(value);
    return true;
}

Value& Value::operator[](const std::string& key) {
    if (!isObject()) {
        // Re-purpose this value as an object so chained building works.
        m_type = Type::Object;
        m_array.clear();
        m_bool = false;
        m_number = 0;
        m_string.clear();
    }
    for (Member& member : m_object) {
        if (member.first == key)
            return member.second;
    }
    m_object.push_back(Member(key, Value()));
    return m_object.back().second;
}

const Value& Value::operator[](size_t index) const {
    static const Value s_null;
    if (!isArray() || index >= m_array.size())
        return s_null;
    return m_array[index];
}

bool Value::remove(const std::string& key) {
    if (!isObject())
        return false;
    for (size_t i = 0; i < m_object.size(); ++i) {
        if (m_object[i].first == key) {
            m_object.erase(m_object.begin() + i);
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Serialization
// ---------------------------------------------------------------------------

void Value::writeString(std::string& out, const std::string& str) const {
    out.push_back('"');
    for (size_t i = 0; i < str.size(); ++i) {
        unsigned char c = (unsigned char)str[i];
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", (unsigned)c);
                    out += buf;
                } else {
                    out.push_back((char)c);
                }
                break;
        }
    }
    out.push_back('"');
}

void Value::writeIndent(std::string& out, int depth) const {
    for (int i = 0; i < depth; ++i)
        out += "  ";
}

std::string Value::dump() const {
    std::string out;
    recurseDump(out, 0);
    out.push_back('\n');
    return out;
}

void Value::recurseDump(std::string& out, int depth) const {
    switch (m_type) {
        case Type::Null:
            out += "null";
            break;
        case Type::Bool:
            out += m_bool ? "true" : "false";
            break;
        case Type::Number: {
            char buf[32];
            snprintf(buf, sizeof(buf), "%lld", (long long)m_number);
            out += buf;
            break;
        }
        case Type::String:
            writeString(out, m_string);
            break;
        case Type::Array: {
            if (m_array.empty()) {
                out += "[]";
                break;
            }
            out += "[\n";
            for (size_t i = 0; i < m_array.size(); ++i) {
                writeIndent(out, depth + 1);
                m_array[i].recurseDump(out, depth + 1);
                if (i + 1 < m_array.size())
                    out.push_back(',');
                out.push_back('\n');
            }
            writeIndent(out, depth);
            out.push_back(']');
            break;
        }
        case Type::Object: {
            if (m_object.empty()) {
                out += "{}";
                break;
            }
            out += "{\n";
            for (size_t i = 0; i < m_object.size(); ++i) {
                writeIndent(out, depth + 1);
                writeString(out, m_object[i].first);
                out += ": ";
                m_object[i].second.recurseDump(out, depth + 1);
                if (i + 1 < m_object.size())
                    out.push_back(',');
                out.push_back('\n');
            }
            writeIndent(out, depth);
            out.push_back('}');
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// Parser
// ---------------------------------------------------------------------------

class Value::Parser {
public:
    Parser(const std::string& src) : m_src(src) {}

    bool run(Value& out, std::string& error) {
        skipWhitespace();
        if (!parseValue(out, 0)) {
            error = message;
            return false;
        }
        skipWhitespace();
        if (m_pos < m_src.size()) {
            error = describe("trailing data after JSON document");
            return false;
        }
        return true;
    }

private:
    const std::string& m_src;
    size_t m_pos = 0;
    std::string message;

    std::string describe(const char* what) const {
        char buf[96];
        snprintf(buf, sizeof(buf), "JSON error at offset %zu: %s", m_pos, what);
        return std::string(buf);
    }

    bool fail(const char* what) {
        if (message.empty())
            message = describe(what);
        return false;
    }

    static bool isWs(char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    }

    void skipWhitespace() {
        while (m_pos < m_src.size() && isWs(m_src[m_pos]))
            ++m_pos;
    }

    bool peek(char& c) {
        if (m_pos >= m_src.size())
            return false;
        c = m_src[m_pos];
        return true;
    }

    bool consume(char c) {
        if (m_pos < m_src.size() && m_src[m_pos] == c) {
            ++m_pos;
            return true;
        }
        return false;
    }

    bool parseValue(Value& out, int depth) {
        if (depth > 32)
            return fail("nesting too deep");
        skipWhitespace();
        char c;
        if (!peek(c))
            return fail("unexpected end of input");
        switch (c) {
            case '{': return parseObject(out, depth);
            case '[': return parseArray(out, depth);
            case '"': {
                std::string s;
                if (!parseString(s))
                    return false;
                out = Value::makeString(s);
                return true;
            }
            case 't':
            case 'f': return parseBool(out);
            case 'n': return parseNull(out);
            default: return parseNumber(out);
        }
    }

    bool parseObject(Value& out, int depth) {
        if (!consume('{'))
            return fail("expected '{'");
        out = Value::makeObject();
        skipWhitespace();
        if (consume('}'))
            return true;
        while (true) {
            skipWhitespace();
            char c;
            if (!peek(c) || c != '"')
                return fail("expected object key string");
            std::string key;
            if (!parseString(key))
                return false;
            skipWhitespace();
            if (!consume(':'))
                return fail("expected ':' in object");
            Value child;
            if (!parseValue(child, depth + 1))
                return false;
            out.set(key, child);
            skipWhitespace();
            if (consume(','))
                continue;
            if (consume('}'))
                return true;
            return fail("expected ',' or '}' in object");
        }
    }

    bool parseArray(Value& out, int depth) {
        if (!consume('['))
            return fail("expected '['");
        out = Value::makeArray();
        skipWhitespace();
        if (consume(']'))
            return true;
        while (true) {
            Value child;
            if (!parseValue(child, depth + 1))
                return false;
            out.append(child);
            skipWhitespace();
            if (consume(','))
                continue;
            if (consume(']'))
                return true;
            return fail("expected ',' or ']' in array");
        }
    }

    static void appendUtf8(std::string& out, unsigned cp) {
        if (cp < 0x80) {
            out.push_back((char)cp);
        } else if (cp < 0x800) {
            out.push_back((char)(0xC0 | (cp >> 6)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back((char)(0xE0 | (cp >> 12)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else {
            out.push_back((char)(0xF0 | (cp >> 18)));
            out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        }
    }

    bool parseHex4(unsigned& value) {
        if (m_pos + 4 > m_src.size())
            return fail("truncated \\u escape");
        value = 0;
        for (int i = 0; i < 4; ++i) {
            char c = m_src[m_pos++];
            value <<= 4;
            if (c >= '0' && c <= '9')
                value |= (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f')
                value |= (unsigned)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F')
                value |= (unsigned)(c - 'A' + 10);
            else
                return fail("invalid hex digit in \\u escape");
        }
        return true;
    }

    bool parseString(std::string& out) {
        if (!consume('"'))
            return fail("expected '\"'");
        std::string s;
        while (m_pos < m_src.size()) {
            char c = m_src[m_pos++];
            if (c == '"') {
                out = s;
                return true;
            }
            if (c == '\\') {
                if (m_pos >= m_src.size())
                    return fail("truncated escape sequence");
                char e = m_src[m_pos++];
                switch (e) {
                    case '"': s.push_back('"'); break;
                    case '\\': s.push_back('\\'); break;
                    case '/': s.push_back('/'); break;
                    case 'b': s.push_back('\b'); break;
                    case 'f': s.push_back('\f'); break;
                    case 'n': s.push_back('\n'); break;
                    case 'r': s.push_back('\r'); break;
                    case 't': s.push_back('\t'); break;
                    case 'u': {
                        unsigned cp = 0;
                        if (!parseHex4(cp))
                            return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF && m_pos + 1 < m_src.size() &&
                            m_src[m_pos] == '\\' && m_src[m_pos + 1] == 'u') {
                            m_pos += 2;
                            unsigned lo = 0;
                            if (!parseHex4(lo))
                                return false;
                            if (lo >= 0xDC00 && lo <= 0xDFFF)
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            else
                                appendUtf8(s, 0xFFFD); // lone high surrogate
                        }
                        appendUtf8(s, cp);
                        break;
                    }
                    default:
                        return fail("unknown escape sequence");
                }
                continue;
            }
            s.push_back(c);
        }
        return fail("unterminated string");
    }

    bool parseBool(Value& out) {
        if (m_src.compare(m_pos, 4, "true") == 0) {
            m_pos += 4;
            out = Value::makeBool(true);
            return true;
        }
        if (m_src.compare(m_pos, 5, "false") == 0) {
            m_pos += 5;
            out = Value::makeBool(false);
            return true;
        }
        return fail("invalid literal");
    }

    bool parseNull(Value& out) {
        if (m_src.compare(m_pos, 4, "null") == 0) {
            m_pos += 4;
            out = Value::makeNull();
            return true;
        }
        return fail("invalid literal");
    }

    bool parseNumber(Value& out) {
        size_t start = m_pos;
        if (m_pos < m_src.size() && m_src[m_pos] == '-')
            ++m_pos;
        bool digits = false;
        while (m_pos < m_src.size() && m_src[m_pos] >= '0' && m_src[m_pos] <= '9') {
            ++m_pos;
            digits = true;
        }
        if (!digits)
            return fail("expected value");
        std::string slice = m_src.substr(start, m_pos - start);
        // Only integer magnitudes are meaningful for this project's needs.
        out = Value::makeNumber((s64)strtoll(slice.c_str(), nullptr, 10));
        return true;
    }
};

bool Value::parse(const std::string& src, Value& out, std::string& error) {
    out = Value::makeNull();
    Parser parser(src);
    return parser.run(out, error);
}

} // namespace json
} // namespace forge
