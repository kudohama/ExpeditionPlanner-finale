#pragma once
// Lightweight header-only JSON parser & writer for poe.ninja responses and plugin settings.
// Supports UTF-8 strings, numbers, booleans, null, arrays, objects.

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ExpJson {

struct Value;
using Object = std::map<std::string, Value>;
using Array  = std::vector<Value>;

struct Value {
    using Storage = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;
    Storage data{ nullptr };

    bool IsNull()   const { return std::holds_alternative<std::nullptr_t>(data); }
    bool IsBool()   const { return std::holds_alternative<bool>(data); }
    bool IsNumber() const { return std::holds_alternative<double>(data); }
    bool IsString() const { return std::holds_alternative<std::string>(data); }
    bool IsArray()  const { return std::holds_alternative<Array>(data); }
    bool IsObject() const { return std::holds_alternative<Object>(data); }

    bool AsBool(bool def = false) const {
        if (const auto* p = std::get_if<bool>(&data)) return *p;
        return def;
    }
    double AsNumber(double def = 0.0) const {
        if (const auto* p = std::get_if<double>(&data)) return *p;
        return def;
    }
    float AsFloat(float def = 0.0f) const {
        return static_cast<float>(AsNumber(def));
    }
    int AsInt(int def = 0) const {
        return static_cast<int>(AsNumber(def));
    }
    const std::string& AsString() const {
        static const std::string kEmpty;
        if (const auto* p = std::get_if<std::string>(&data)) return *p;
        return kEmpty;
    }
    const Array& AsArray() const {
        static const Array kEmpty;
        if (const auto* p = std::get_if<Array>(&data)) return *p;
        return kEmpty;
    }
    const Object& AsObject() const {
        static const Object kEmpty;
        if (const auto* p = std::get_if<Object>(&data)) return *p;
        return kEmpty;
    }

    const Value* Get(std::string_view key) const {
        const auto* obj = std::get_if<Object>(&data);
        if (!obj) return nullptr;
        auto it = obj->find(std::string(key));
        return (it != obj->end()) ? &it->second : nullptr;
    }
};

class Parser {
public:
    explicit Parser(std::string_view src) : m_src(src) {}

    bool Parse(Value& out) {
        SkipWs();
        if (!ParseValue(out)) return false;
        SkipWs();
        return true;
    }

private:
    std::string_view m_src;
    size_t m_pos = 0;

    void SkipWs() {
        while (m_pos < m_src.size()) {
            const unsigned char c = static_cast<unsigned char>(m_src[m_pos]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++m_pos;
            else break;
        }
    }

    bool Match(char c) {
        if (m_pos < m_src.size() && m_src[m_pos] == c) {
            ++m_pos;
            return true;
        }
        return false;
    }

    bool ParseValue(Value& out) {
        SkipWs();
        if (m_pos >= m_src.size()) return false;
        const char c = m_src[m_pos];
        if (c == '{') return ParseObject(out);
        if (c == '[') return ParseArray(out);
        if (c == '"') {
            std::string s;
            if (!ParseString(s)) return false;
            out.data = std::move(s);
            return true;
        }
        if (c == 't' && m_src.substr(m_pos, 4) == "true") {
            m_pos += 4;
            out.data = true;
            return true;
        }
        if (c == 'f' && m_src.substr(m_pos, 5) == "false") {
            m_pos += 5;
            out.data = false;
            return true;
        }
        if (c == 'n' && m_src.substr(m_pos, 4) == "null") {
            m_pos += 4;
            out.data = nullptr;
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) return ParseNumber(out);
        return false;
    }

    static void AppendUtf8(std::string& dst, uint32_t cp) {
        if (cp <= 0x7F) {
            dst.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            dst.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            dst.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            dst.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool ParseHex4(uint32_t& out) {
        if (m_pos + 4 > m_src.size()) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = m_src[m_pos++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (c - '0');
            else if (c >= 'a' && c <= 'f') v |= (c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (c - 'A' + 10);
            else return false;
        }
        out = v;
        return true;
    }

    bool ParseString(std::string& out) {
        if (!Match('"')) return false;
        out.clear();
        while (m_pos < m_src.size()) {
            const char c = m_src[m_pos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (m_pos >= m_src.size()) return false;
                const char esc = m_src[m_pos++];
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!ParseHex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF && m_pos + 2 <= m_src.size() &&
                            m_src[m_pos] == '\\' && m_src[m_pos + 1] == 'u') {
                            m_pos += 2;
                            uint32_t low = 0;
                            if (ParseHex4(low) && low >= 0xDC00 && low <= 0xDFFF) {
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                            }
                        }
                        AppendUtf8(out, cp);
                        break;
                    }
                    default: out.push_back(esc); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ParseNumber(Value& out) {
        const size_t start = m_pos;
        if (m_src[m_pos] == '-') ++m_pos;
        while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) ++m_pos;
        if (m_pos < m_src.size() && m_src[m_pos] == '.') {
            ++m_pos;
            while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) ++m_pos;
        }
        if (m_pos < m_src.size() && (m_src[m_pos] == 'e' || m_src[m_pos] == 'E')) {
            ++m_pos;
            if (m_pos < m_src.size() && (m_src[m_pos] == '+' || m_src[m_pos] == '-')) ++m_pos;
            while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) ++m_pos;
        }
        std::string buf(m_src.substr(start, m_pos - start));
        char* endPtr = nullptr;
        const double val = std::strtod(buf.c_str(), &endPtr);
        if (endPtr == buf.c_str()) return false;
        out.data = val;
        return true;
    }

    bool ParseArray(Value& out) {
        if (!Match('[')) return false;
        Array arr;
        SkipWs();
        if (Match(']')) {
            out.data = std::move(arr);
            return true;
        }
        while (true) {
            Value elem;
            if (!ParseValue(elem)) return false;
            arr.push_back(std::move(elem));
            SkipWs();
            if (Match(']')) {
                out.data = std::move(arr);
                return true;
            }
            if (!Match(',')) return false;
        }
    }

    bool ParseObject(Value& out) {
        if (!Match('{')) return false;
        Object obj;
        SkipWs();
        if (Match('}')) {
            out.data = std::move(obj);
            return true;
        }
        while (true) {
            SkipWs();
            std::string key;
            if (!ParseString(key)) return false;
            SkipWs();
            if (!Match(':')) return false;
            Value val;
            if (!ParseValue(val)) return false;
            obj.insert_or_assign(std::move(key), std::move(val));
            SkipWs();
            if (Match('}')) {
                out.data = std::move(obj);
                return true;
            }
            if (!Match(',')) return false;
        }
    }
};

inline bool Parse(std::string_view src, Value& out) {
    Parser p(src);
    return p.Parse(out);
}

inline std::string EscapeString(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:   out.push_back(c); break;
        }
    }
    out.push_back('"');
    return out;
}

}  // namespace ExpJson
