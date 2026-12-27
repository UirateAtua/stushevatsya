#include "assets/json.h"

#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>
#include <unordered_set>
#include <utility>

#include "cJSON.h"

namespace sb {
namespace {

constexpr unsigned kMaxJsonDepth = 128u;

bool has_excessive_json_depth(const std::string& text) {
    unsigned depth = 0u;
    bool in_string = false;
    bool escaped = false;
    for (const char ch : text) {
        if (in_string) {
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                in_string = false;
            }
            continue;
        }
        if (ch == '"') {
            in_string = true;
        } else if (ch == '{' || ch == '[') {
            ++depth;
            if (depth > kMaxJsonDepth) return true;
        } else if ((ch == '}' || ch == ']') && depth > 0u) {
            --depth;
        }
    }
    return false;
}

bool convert_value(const cJSON* source, JsonValue& out, std::string& error, unsigned depth) {
    if (depth > kMaxJsonDepth) {
        error = "JSON nesting exceeds the maximum depth of " + std::to_string(kMaxJsonDepth);
        return false;
    }
    out = JsonValue{};
    if (cJSON_IsNull(source)) {
        out.type = JsonType::Null;
    } else if (cJSON_IsBool(source)) {
        out.type = JsonType::Bool;
        out.boolean = cJSON_IsTrue(source) != 0;
    } else if (cJSON_IsNumber(source)) {
        out.type = JsonType::Number;
        out.number = source->valuedouble;
    } else if (cJSON_IsString(source)) {
        out.type = JsonType::String;
        out.text = source->valuestring != nullptr ? source->valuestring : "";
    } else if (cJSON_IsArray(source)) {
        out.type = JsonType::Array;
        for (const cJSON* item = source->child; item != nullptr; item = item->next) {
            JsonValue child;
            if (!convert_value(item, child, error, depth + 1u)) return false;
            out.items.push_back(std::move(child));
        }
    } else if (cJSON_IsObject(source)) {
        out.type = JsonType::Object;
        std::unordered_set<std::string> seen_keys;
        for (const cJSON* item = source->child; item != nullptr; item = item->next) {
            if (item->string == nullptr) {
                error = "object key is not a string";
                return false;
            }
            const std::string key = item->string;
            if (!seen_keys.emplace(key).second) {
                error = "duplicate object key: " + key;
                return false;
            }
            JsonValue child;
            if (!convert_value(item, child, error, depth + 1u)) return false;
            out.keys.push_back(key);
            out.items.push_back(std::move(child));
        }
    } else {
        error = "unsupported JSON value";
        return false;
    }
    return true;
}

}  // namespace

const JsonValue* JsonValue::member(const char* key) const {
    if (type != JsonType::Object || key == nullptr) return nullptr;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        if (keys[i] == key) return &items[i];
    }
    return nullptr;
}

bool json_parse(const std::string& text, JsonValue& out, std::string& error) {
    out = JsonValue{};
    error.clear();
    if (text.size() > 64u * 1024u * 1024u) {
        error = "JSON file is too large";
        return false;
    }
    // cJSON parses recursively, so reject excessive nesting before entering
    // its parser rather than relying only on the later tree conversion limit.
    if (has_excessive_json_depth(text)) {
        error = "JSON nesting exceeds the maximum depth of " + std::to_string(kMaxJsonDepth);
        return false;
    }
    const char* end = nullptr;
    cJSON* root = cJSON_ParseWithLengthOpts(text.data(), text.size(), &end, 0);
    if (root == nullptr) {
        const char* parse_end = cJSON_GetErrorPtr();
        if (end != nullptr) parse_end = end;
        std::size_t offset = 0;
        if (parse_end != nullptr && parse_end >= text.data() && parse_end <= text.data() + text.size()) {
            offset = static_cast<std::size_t>(parse_end - text.data());
        }
        error = "malformed JSON near byte " + std::to_string(offset);
        return false;
    }
    const bool ok = convert_value(root, out, error, 0u);
    cJSON_Delete(root);
    if (!ok) return false;
    const char* const text_end = text.data() + text.size();
    if (end == nullptr || end < text.data() || end > text_end) {
        error = "malformed JSON";
        return false;
    }
    const char* cursor = end;
    while (cursor < text_end && (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n')) {
        ++cursor;
    }
    if (cursor != text_end) {
        out = JsonValue{};
        error = "trailing characters after JSON value";
        return false;
    }
    return true;
}

bool json_parse_file(const std::string& path, JsonValue& out, std::string& error) {
    out = JsonValue{};
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        error = "could not open " + path;
        return false;
    }
    const std::streamoff length = file.tellg();
    constexpr std::streamoff kMaxJsonBytes = 64ll * 1024ll * 1024ll;
    if (length < 0 || length > kMaxJsonBytes) {
        error = "JSON file is too large or could not be measured: " + path;
        return false;
    }
    file.seekg(0, std::ios::beg);
    std::string contents(static_cast<std::size_t>(length), '\0');
    if (!contents.empty()) file.read(contents.data(), length);
    if (!file) {
        error = "could not read " + path;
        return false;
    }
    return json_parse(contents, out, error);
}

}  // namespace sb
