#include "json.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace opendm {

static void append_escaped(std::string& out, const std::string& s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

void JsonValue::dump_impl(std::string& out, int indent, int depth) const {
    auto pad = [&](int d) {
        if (indent >= 0) {
            out.push_back('\n');
            out.append(static_cast<size_t>(d * indent), ' ');
        }
    };
    switch (type_) {
        case Type::Null:
            out += "null";
            break;
        case Type::Bool:
            out += (bool_val_ ? "true" : "false");
            break;
        case Type::Int:
            out += std::to_string(int_val_);
            break;
        case Type::Double: {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.15g", double_val_);
            out += buf;
            break;
        }
        case Type::String:
            append_escaped(out, str_val_);
            break;
        case Type::Array:
            if (arr_val_.empty()) {
                out += "[]";
            } else {
                out.push_back('[');
                for (size_t i = 0; i < arr_val_.size(); ++i) {
                    if (i > 0) out.push_back(',');
                    pad(depth + 1);
                    arr_val_[i].dump_impl(out, indent, depth + 1);
                }
                pad(depth);
                out.push_back(']');
            }
            break;
        case Type::Object:
            if (obj_val_.empty()) {
                out += "{}";
            } else {
                out.push_back('{');
                bool first = true;
                for (const auto& kv : obj_val_) {
                    if (!first) out.push_back(',');
                    first = false;
                    pad(depth + 1);
                    append_escaped(out, kv.first);
                    out.push_back(':');
                    if (indent >= 0) out.push_back(' ');
                    kv.second.dump_impl(out, indent, depth + 1);
                }
                pad(depth);
                out.push_back('}');
            }
            break;
    }
}

std::string JsonValue::dump(int indent) const {
    std::string out;
    dump_impl(out, indent, 0);
    return out;
}

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : s_(src), pos_(0) {}

    bool parse_root(JsonValue& out, std::string& err) {
        skip_ws();
        if (!parse_value(out, err, 0)) return false;
        skip_ws();
        if (pos_ != s_.size()) {
            err = "Unexpected trailing characters at offset " + std::to_string(pos_);
            return false;
        }
        return true;
    }

private:
    const std::string& s_;
    size_t pos_;

    void skip_ws() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n')) {
            ++pos_;
        }
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool parse_hex4(uint32_t& val) {
        if (pos_ + 4 > s_.size()) return false;
        val = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s_[pos_++];
            val <<= 4;
            if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        return true;
    }

    bool parse_string(std::string& out, std::string& err) {
        if (pos_ >= s_.size() || s_[pos_] != '"') {
            err = "Expected '\"'";
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) {
                err = "Unescaped control char in JSON string";
                return false;
            }
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= s_.size()) {
                err = "Unterminated escape";
                return false;
            }
            char e = s_[pos_++];
            switch (e) {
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
                    if (!parse_hex4(cp)) {
                        err = "Invalid \\u escape";
                        return false;
                    }
                    if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 2 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                        pos_ += 2;
                        uint32_t low = 0;
                        if (!parse_hex4(low)) {
                            err = "Invalid UTF-16 surrogate";
                            return false;
                        }
                        if (low >= 0xDC00 && low <= 0xDFFF) {
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                        }
                    }
                    append_utf8(out, cp);
                    break;
                }
                default:
                    err = "Invalid escape sequence";
                    return false;
            }
        }
        err = "Unterminated string";
        return false;
    }

    bool parse_number(JsonValue& out, std::string& err) {
        size_t start = pos_;
        if (s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
            err = "Invalid number";
            return false;
        }
        if (s_[pos_] == '0') {
            ++pos_;
        } else {
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        bool is_float = false;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            is_float = true;
            ++pos_;
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                err = "Invalid decimal number";
                return false;
            }
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            is_float = true;
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                err = "Invalid exponent";
                return false;
            }
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        std::string num_str = s_.substr(start, pos_ - start);
        if (!is_float) {
            char* endp = nullptr;
            errno = 0;
            long long iv = std::strtoll(num_str.c_str(), &endp, 10);
            if (errno == 0 && endp == num_str.c_str() + num_str.size()) {
                out = JsonValue(static_cast<int64_t>(iv));
                return true;
            }
        }
        char* endp = nullptr;
        double dv = std::strtod(num_str.c_str(), &endp);
        out = JsonValue(dv);
        return true;
    }

    bool parse_value(JsonValue& out, std::string& err, int depth) {
        if (depth > 256) {
            err = "JSON nesting too deep";
            return false;
        }
        skip_ws();
        if (pos_ >= s_.size()) {
            err = "Unexpected end of JSON";
            return false;
        }
        char c = s_[pos_];
        if (c == 'n' && s_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out = JsonValue(nullptr);
            return true;
        }
        if (c == 't' && s_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out = JsonValue(true);
            return true;
        }
        if (c == 'f' && s_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out = JsonValue(false);
            return true;
        }
        if (c == '"') {
            std::string str;
            if (!parse_string(str, err)) return false;
            out = JsonValue(std::move(str));
            return true;
        }
        if (c == '[') {
            ++pos_;
            JsonValue::ArrayType arr;
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == ']') {
                ++pos_;
                out = JsonValue(std::move(arr));
                return true;
            }
            while (true) {
                JsonValue elem;
                if (!parse_value(elem, err, depth + 1)) return false;
                arr.push_back(std::move(elem));
                skip_ws();
                if (pos_ >= s_.size()) {
                    err = "Unterminated array";
                    return false;
                }
                if (s_[pos_] == ']') {
                    ++pos_;
                    out = JsonValue(std::move(arr));
                    return true;
                }
                if (s_[pos_] != ',') {
                    err = "Expected ',' or ']' in array";
                    return false;
                }
                ++pos_;
            }
        }
        if (c == '{') {
            ++pos_;
            JsonValue::ObjectType obj;
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == '}') {
                ++pos_;
                out = JsonValue(std::move(obj));
                return true;
            }
            while (true) {
                skip_ws();
                std::string key;
                if (!parse_string(key, err)) return false;
                skip_ws();
                if (pos_ >= s_.size() || s_[pos_] != ':') {
                    err = "Expected ':' after object key";
                    return false;
                }
                ++pos_;
                JsonValue val;
                if (!parse_value(val, err, depth + 1)) return false;
                obj[std::move(key)] = std::move(val);
                skip_ws();
                if (pos_ >= s_.size()) {
                    err = "Unterminated object";
                    return false;
                }
                if (s_[pos_] == '}') {
                    ++pos_;
                    out = JsonValue(std::move(obj));
                    return true;
                }
                if (s_[pos_] != ',') {
                    err = "Expected ',' or '}' in object";
                    return false;
                }
                ++pos_;
            }
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parse_number(out, err);
        }
        err = std::string("Unexpected token '") + c + "' at offset " + std::to_string(pos_);
        return false;
    }
};

bool JsonValue::parse(const std::string& input, JsonValue& out, std::string* err) {
    JsonParser parser(input);
    std::string local_err;
    if (!parser.parse_root(out, local_err)) {
        if (err) *err = local_err;
        return false;
    }
    return true;
}

} // namespace opendm
