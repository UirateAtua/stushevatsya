#pragma once

#include <string>
#include <vector>

namespace sb {

enum class JsonType { Null, Bool, Number, String, Array, Object };

// Small read-only JSON tree. cJSON parses; our loader owns and validates the data.
struct JsonValue {
    JsonType type = JsonType::Null;
    bool boolean = false;
    double number = 0.0;
    std::string text;
    std::vector<JsonValue> items;       // Array elements or Object values
    std::vector<std::string> keys;      // Object keys, parallel to items

    bool is_null() const { return type == JsonType::Null; }
    bool is_bool() const { return type == JsonType::Bool; }
    bool is_number() const { return type == JsonType::Number; }
    bool is_string() const { return type == JsonType::String; }
    bool is_array() const { return type == JsonType::Array; }
    bool is_object() const { return type == JsonType::Object; }

    // Returns null when this is not an object or the key is absent.
    const JsonValue* member(const char* key) const;
};

bool json_parse(const std::string& text, JsonValue& out, std::string& error);
bool json_parse_file(const std::string& path, JsonValue& out, std::string& error);

}  // namespace sb
