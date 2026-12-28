// Minimal JSON / JSONC value type with parser and serializer (portable).
// Supports // and /* */ comments and trailing commas when parsing.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace tn {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : type_(Type::Bool), bool_(b) {}
    Json(int i) : type_(Type::Number), num_(i) {}
    Json(double d) : type_(Type::Number), num_(d) {}
    Json(const char* s) : type_(Type::String), str_(s) {}
    Json(std::string s) : type_(Type::String), str_(std::move(s)) {}

    static Json MakeArray() { Json j; j.type_ = Type::Array; return j; }
    static Json MakeObject() { Json j; j.type_ = Type::Object; return j; }

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool(bool def = false) const { return isBool() ? bool_ : def; }
    double asNumber(double def = 0) const { return isNumber() ? num_ : def; }
    // The nearest there is, for a number too big for an int.
    int asInt(int def = 0) const {
        if (!isNumber()) return def;
        return num_ >= 2147483647.0 ? 2147483647 : num_ > -2147483648.0 ? static_cast<int>(num_) : -2147483647 - 1;
    }
    std::string asString(const std::string& def = std::string()) const { return isString() ? str_ : def; }

    // Object access. Missing keys return a shared null value.
    const Json& operator[](const std::string& key) const;
    bool has(const std::string& key) const;
    Json& set(const std::string& key, Json value);
    size_t objectSize() const { return keys_.size(); }
    const std::string& keyAt(size_t i) const { return keys_[i]; }
    const Json& valueAt(size_t i) const { return values_[i]; }

    // Array access.
    const Json& at(size_t i) const;
    size_t size() const { return isArray() ? values_.size() : (isObject() ? keys_.size() : 0); }
    void push(Json value);

    static bool Parse(const std::string& text, Json& out, std::string* error = nullptr);
    std::string Dump(int indent = 2) const;

private:
    friend class JsonParser;
    void DumpTo(std::string& out, int indent, int depth) const;

    Type type_ = Type::Null;
    bool bool_ = false;
    double num_ = 0;
    std::string str_;
    std::vector<std::string> keys_;   // object keys (parallel to values_)
    std::vector<Json> values_;        // object values or array elements
};

}  // namespace tn
