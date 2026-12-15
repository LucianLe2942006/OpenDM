#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace opendm {

class JsonValue {
public:
    enum class Type { Null, Bool, Int, Double, String, Array, Object };

    using ArrayType = std::vector<JsonValue>;
    using ObjectType = std::map<std::string, JsonValue>;

    JsonValue() : type_(Type::Null) {}
    JsonValue(std::nullptr_t) : type_(Type::Null) {}
    JsonValue(bool b) : type_(Type::Bool), bool_val_(b) {}
    JsonValue(int i) : type_(Type::Int), int_val_(i) {}
    JsonValue(int64_t i) : type_(Type::Int), int_val_(i) {}
    JsonValue(uint64_t i) : type_(Type::Int), int_val_(static_cast<int64_t>(i)) {}
    JsonValue(uint32_t i) : type_(Type::Int), int_val_(static_cast<int64_t>(i)) {}
    JsonValue(double d) : type_(Type::Double), double_val_(d) {}
    JsonValue(const char* s) : type_(Type::String), str_val_(s ? s : "") {}
    JsonValue(std::string s) : type_(Type::String), str_val_(std::move(s)) {}
    JsonValue(ArrayType a) : type_(Type::Array), arr_val_(std::move(a)) {}
    JsonValue(ObjectType o) : type_(Type::Object), obj_val_(std::move(o)) {}

    static JsonValue make_array() { return JsonValue(ArrayType{}); }
    static JsonValue make_object() { return JsonValue(ObjectType{}); }

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_number() const { return type_ == Type::Int || type_ == Type::Double; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    bool as_bool(bool def = false) const {
        return type_ == Type::Bool ? bool_val_ : def;
    }
    int64_t as_int(int64_t def = 0) const {
        if (type_ == Type::Int) return int_val_;
        if (type_ == Type::Double) return static_cast<int64_t>(double_val_);
        return def;
    }
    uint64_t as_uint64(uint64_t def = 0) const {
        if (type_ == Type::Int) return static_cast<uint64_t>(int_val_);
        if (type_ == Type::Double && double_val_ >= 0.0) return static_cast<uint64_t>(double_val_);
        return def;
    }
    double as_double(double def = 0.0) const {
        if (type_ == Type::Double) return double_val_;
        if (type_ == Type::Int) return static_cast<double>(int_val_);
        return def;
    }
    const std::string& as_string() const {
        static const std::string empty;
        return type_ == Type::String ? str_val_ : empty;
    }
    std::string as_string(const std::string& def) const {
        return type_ == Type::String ? str_val_ : def;
    }
    const ArrayType& as_array() const {
        static const ArrayType empty;
        return type_ == Type::Array ? arr_val_ : empty;
    }
    ArrayType& as_array_mut() { return arr_val_; }
    const ObjectType& as_object() const {
        static const ObjectType empty;
        return type_ == Type::Object ? obj_val_ : empty;
    }
    ObjectType& as_object_mut() { return obj_val_; }

    const JsonValue& get(const std::string& key) const {
        static const JsonValue null_val;
        if (type_ != Type::Object) return null_val;
        auto it = obj_val_.find(key);
        return it != obj_val_.end() ? it->second : null_val;
    }

    bool has(const std::string& key) const {
        return type_ == Type::Object && obj_val_.find(key) != obj_val_.end();
    }

    void set(const std::string& key, JsonValue val) {
        if (type_ != Type::Object) {
            type_ = Type::Object;
            obj_val_.clear();
        }
        obj_val_[key] = std::move(val);
    }

    void push_back(JsonValue val) {
        if (type_ != Type::Array) {
            type_ = Type::Array;
            arr_val_.clear();
        }
        arr_val_.push_back(std::move(val));
    }

    std::string dump(int indent = -1) const;
    static bool parse(const std::string& input, JsonValue& out, std::string* err = nullptr);

private:
    Type type_ = Type::Null;
    bool bool_val_ = false;
    int64_t int_val_ = 0;
    double double_val_ = 0.0;
    std::string str_val_;
    ArrayType arr_val_;
    ObjectType obj_val_;

    void dump_impl(std::string& out, int indent, int depth) const;
};

} // namespace opendm
