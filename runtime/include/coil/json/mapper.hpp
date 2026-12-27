// coil.json: Jackson's ObjectMapper and its tree of JsonNodes, over the JSON
// reader and writer of <coil/web/web.hpp>. Included by programs that name them.
#pragma once

#include <coil/web/web.hpp>

#include <unordered_map>

namespace coil {
namespace json {

namespace detail {

using V = web::JsonValue;

// Failures are the checked exception JsonProcessingException.
[[noreturn]] inline void fail(const String &message) { throw Panic("JsonProcessingException: " + message); }

inline V parse(const String &text) {
    try {
        return web::JsonParser(text).parse();
    } catch (const web::JsonError &e) {
        fail(e.message());
    }
}

inline bool blank(const String &text) { return text.find_first_not_of(" \t\r\n") == String::npos; }

inline void write_value(web::JsonWriter &w, const V &v) {
    switch (v.kind) {
    case V::NUL: w.raw("null"); break;
    case V::BOOL: w.raw(v.boolean ? "true" : "false"); break;
    case V::NUMBER: w.raw(v.text); break;
    case V::STRING: w.string(v.text); break;
    case V::ARRAY:
        w.begin_array();
        for (const V &e : v.items) write_value(w, e);
        w.end_array();
        break;
    case V::OBJECT:
        w.begin_object();
        for (const auto &m : v.members) {
            w.key(m.first);
            write_value(w, m.second);
        }
        w.end_object();
        break;
    }
}

inline String compact(const V &v) {
    web::JsonWriter w;
    write_value(w, v);
    return w.out;
}

// Jackson's DefaultPrettyPrinter, applied to compact JSON: each property of an
// object on its own line, arrays on one.
inline String pretty(const String &in) {
    String out;
    std::vector<bool> objects; // the open brackets
    std::size_t depth = 0;     // open objects
    auto line = [&] { out += "\n" + String(2 * depth, ' '); };
    for (std::size_t i = 0; i < in.size(); i++) {
        char c = in[i];
        if (c == '"') {
            std::size_t start = i;
            for (i++; in[i] != '"'; i++) {
                if (in[i] == '\\') i++;
            }
            out.append(in, start, i + 1 - start);
        } else if ((c == '{' || c == '[') && i + 1 < in.size() && in[i + 1] == (c == '{' ? '}' : ']')) {
            out += c == '{' ? "{ }" : "[ ]";
            i++;
        } else if (c == '{') {
            out += c;
            objects.push_back(true);
            depth++;
            line();
        } else if (c == '[') {
            out += "[ ";
            objects.push_back(false);
        } else if (c == '}') {
            objects.pop_back();
            depth--;
            line();
            out += c;
        } else if (c == ']') {
            objects.pop_back();
            out += " ]";
        } else if (c == ',') {
            out += c;
            if (objects.back()) line();
            else out += ' ';
        } else if (c == ':') {
            out += " : ";
        } else {
            out += c;
        }
    }
    return out;
}

// Of a repeated key, a tree keeps the last value, where the first one stood.
inline void unique_keys(V &v) {
    for (V &e : v.items) unique_keys(e);
    for (auto &m : v.members) unique_keys(m.second);
    if (v.members.size() < 2) return;
    std::unordered_map<String, std::size_t> seen;
    std::vector<std::pair<String, V>> kept;
    for (auto &m : v.members) {
        auto found = seen.emplace(m.first, kept.size());
        if (found.second) kept.push_back(std::move(m));
        else kept[found.first->second].second = std::move(m.second);
    }
    v.members = std::move(kept);
}

inline bool same(const V &a, const V &b) {
    if (a.kind != b.kind || a.boolean != b.boolean || a.text != b.text || a.items.size() != b.items.size() ||
        a.members.size() != b.members.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.items.size(); i++) {
        if (!same(a.items[i], b.items[i])) return false;
    }
    std::unordered_map<String, const V *> other;
    for (const auto &m : b.members) other.emplace(m.first, &m.second);
    for (const auto &m : a.members) {
        auto found = other.find(m.first);
        if (found == other.end() || !same(m.second, *found->second)) return false;
    }
    return true;
}

inline std::uint32_t hash(const V &v) {
    std::uint32_t h = static_cast<std::uint32_t>(v.kind) * 31u + (v.boolean ? 1u : 0u);
    h = h * 31u + static_cast<std::uint32_t>(rt::jhash(v.text));
    for (const V &e : v.items) h = h * 31u + hash(e);
    for (const auto &m : v.members) h += static_cast<std::uint32_t>(rt::jhash(m.first)) * 31u ^ hash(m.second);
    return h;
}

// The whole of text as a number, spaces around it aside.
inline bool number(const String &text, double &out) {
    String t = boot::detail::trim(text);
    if (t.empty()) return false;
    char *end = nullptr;
    out = std::strtod(t.c_str(), &end);
    return end == t.c_str() + t.size();
}

} // namespace detail

// An immutable JSON value. Copies share it, so reading a tree costs nothing
// extra; ObjectNode and ArrayNode copy what they change while it is shared.
class JsonNode : public Object {
public:
    static constexpr const char *coil_qualified = "coil.json.JsonNode";

    JsonNode() = default; // missing
    explicit JsonNode(detail::V v) : v_(std::make_shared<detail::V>(std::move(v))) {}

    static JsonNode coil_tree(const detail::V &v) {
        detail::V copy = v;
        detail::unique_keys(copy);
        return JsonNode(std::move(copy));
    }

    Nullable<JsonNode> get(const Nullable<String> &name) {
        const String &n = name.get("fieldName");
        if (v_) {
            for (auto &m : v_->members) {
                if (m.first == n) return child(m.second);
            }
        }
        return null;
    }
    Nullable<JsonNode> get(const Nullable<Int> &index) {
        Int i = index.get("index");
        if (v_ && i >= 0 && static_cast<std::size_t>(i) < v_->items.size()) return child(v_->items[static_cast<std::size_t>(i)]);
        return null;
    }
    Nullable<JsonNode> path(const Nullable<String> &name) { return or_missing(get(name)); }
    Nullable<JsonNode> path(const Nullable<Int> &index) { return or_missing(get(index)); }
    Nullable<Boolean> has(const Nullable<String> &name) { return !get(name).is_null(); }
    Nullable<Boolean> has(const Nullable<Int> &index) { return !get(index).is_null(); }
    Nullable<Int> size() {
        return static_cast<Int>(!v_ ? 0 : v_->kind == detail::V::OBJECT ? v_->members.size() : v_->items.size());
    }
    Nullable<Boolean> isEmpty() { return size().unchecked() == 0; }

    Nullable<Boolean> isMissingNode() { return !v_; }
    Nullable<Boolean> isNull() { return is(detail::V::NUL); }
    Nullable<Boolean> isObject() { return is(detail::V::OBJECT); }
    Nullable<Boolean> isArray() { return is(detail::V::ARRAY); }
    Nullable<Boolean> isTextual() { return is(detail::V::STRING); }
    Nullable<Boolean> isNumber() { return is(detail::V::NUMBER); }
    Nullable<Boolean> isBoolean() { return is(detail::V::BOOL); }

    Nullable<String> asText() {
        if (is(detail::V::STRING) || is(detail::V::NUMBER)) return v_->text;
        if (is(detail::V::BOOL)) return String(v_->boolean ? "true" : "false");
        return String(is(detail::V::NUL) ? "null" : "");
    }
    Nullable<String> asText(const Nullable<String> &otherwise) {
        return !v_ || v_->kind == detail::V::NUL ? otherwise : asText();
    }
    Nullable<Int> asInt() { return asInt(Nullable<Int>(Int(0))); }
    Nullable<Int> asInt(const Nullable<Int> &otherwise) {
        if (is(detail::V::BOOL)) return Int(v_->boolean ? 1 : 0);
        if (is(detail::V::NUMBER) && v_->text.find_first_of(".eE") == String::npos) {
            return static_cast<Int>(std::strtoll(v_->text.c_str(), nullptr, 10));
        }
        double d = 0;
        if ((is(detail::V::NUMBER) || is(detail::V::STRING)) && detail::number(v_->text, d)) return rt::float_to_int(d);
        return otherwise;
    }
    Nullable<Double> asDouble() { return asDouble(Nullable<Double>(Double(0))); }
    Nullable<Double> asDouble(const Nullable<Double> &otherwise) {
        if (is(detail::V::BOOL)) return Double(v_->boolean ? 1 : 0);
        double d = 0;
        if ((is(detail::V::NUMBER) || is(detail::V::STRING)) && detail::number(v_->text, d)) return Double(d);
        return otherwise;
    }
    Nullable<Boolean> asBoolean() { return asBoolean(Nullable<Boolean>(false)); }
    Nullable<Boolean> asBoolean(const Nullable<Boolean> &otherwise) {
        if (is(detail::V::BOOL)) return v_->boolean;
        if (is(detail::V::NUMBER) && v_->text.find_first_of(".eE") == String::npos) {
            return v_->text.find_first_not_of("-0") != String::npos;
        }
        if (is(detail::V::STRING)) {
            String t = boot::detail::trim(v_->text);
            if (t == "true") return true;
            if (t == "false") return false;
        }
        return otherwise;
    }

    Nullable<util::List<String>> fieldNames() {
        util::List<String> names;
        if (v_) {
            for (const auto &m : v_->members) names.add(m.first);
        }
        return names;
    }
    Nullable<util::List<JsonNode>> elements() {
        util::List<JsonNode> out;
        if (v_) {
            for (auto &e : v_->items) out.add(child(e));
            for (auto &m : v_->members) out.add(child(m.second));
        }
        return out;
    }
    Nullable<String> toPrettyString() { return detail::pretty(coil_str()); }

    void coil_json(web::JsonWriter &w) const {
        if (v_) detail::write_value(w, *v_);
        else w.raw("null");
    }
    String coil_str() const { return v_ ? detail::compact(*v_) : String(); }
    bool coil_eq(const JsonNode &o) const { return !v_ || !o.v_ ? v_ == o.v_ : detail::same(*v_, *o.v_); }
    Int coil_hash() const { return v_ ? static_cast<std::int32_t>(detail::hash(*v_)) : 0; }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<JsonNode> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

    const detail::V *value() const { return v_.get(); }

protected:
    // Before a change: the tree is this object's own.
    detail::V &own() {
        if (v_.use_count() != 1) v_ = std::make_shared<detail::V>(*v_);
        return *v_;
    }
    template <class T>
    static detail::V value_of(const T &x) {
        web::JsonWriter w;
        web::write(w, x);
        return detail::parse(w.out);
    }
    static detail::V value_of(const NullT &) { return {}; }
    static detail::V value_of(const Nullable<JsonNode> &n) {
        return n.is_null() || !n.unchecked().v_ ? detail::V() : *n.unchecked().v_;
    }

private:
    JsonNode child(detail::V &v) const {
        JsonNode n;
        n.v_ = std::shared_ptr<detail::V>(v_, &v);
        return n;
    }
    static JsonNode or_missing(const Nullable<JsonNode> &n) { return n.is_null() ? JsonNode() : n.unchecked(); }
    bool is(detail::V::Kind k) const { return v_ && v_->kind == k; }

    std::shared_ptr<detail::V> v_;
};

class ObjectNode : public JsonNode {
public:
    static constexpr const char *coil_qualified = "coil.json.ObjectNode";

    ObjectNode() : JsonNode(of(detail::V::OBJECT)) {}
    static ObjectNode coil_tree(const detail::V &v) {
        if (v.kind != detail::V::OBJECT) web::detail::json_mismatch(coil_qualified, v);
        ObjectNode n;
        static_cast<JsonNode &>(n) = JsonNode::coil_tree(v);
        return n;
    }

    template <class T>
    void put(const Nullable<String> &name, const T &x) {
        store(name.get("fieldName"), value_of(x));
    }
    void set(const Nullable<String> &name, const Nullable<JsonNode> &x) { store(name.get("fieldName"), value_of(x)); }
    void putNull(const Nullable<String> &name) { store(name.get("fieldName"), detail::V()); }
    void remove(const Nullable<String> &name) {
        const String &n = name.get("fieldName");
        auto &members = own().members;
        for (std::size_t i = 0; i < members.size(); i++) {
            if (members[i].first == n) {
                members.erase(members.begin() + static_cast<std::ptrdiff_t>(i));
                return;
            }
        }
    }

private:
    static detail::V of(detail::V::Kind k) {
        detail::V v;
        v.kind = k;
        return v;
    }
    void store(const String &name, detail::V v) {
        detail::V &mine = own();
        for (auto &m : mine.members) {
            if (m.first == name) {
                m.second = std::move(v);
                return;
            }
        }
        mine.members.emplace_back(name, std::move(v));
    }
};

class ArrayNode : public JsonNode {
public:
    static constexpr const char *coil_qualified = "coil.json.ArrayNode";

    ArrayNode() : JsonNode(of()) {}
    static ArrayNode coil_tree(const detail::V &v) {
        if (v.kind != detail::V::ARRAY) web::detail::json_mismatch(coil_qualified, v);
        ArrayNode n;
        static_cast<JsonNode &>(n) = JsonNode::coil_tree(v);
        return n;
    }

    template <class T>
    void add(const T &x) {
        push(value_of(x));
    }
    void add(const Nullable<JsonNode> &x) { push(value_of(x)); }
    void addNull() { push(detail::V()); }
    void remove(const Nullable<Int> &index) {
        auto &items = own().items;
        std::size_t i = rt::check_index(index, items.size());
        items.erase(items.begin() + static_cast<std::ptrdiff_t>(i));
    }

private:
    static detail::V of() {
        detail::V v;
        v.kind = detail::V::ARRAY;
        return v;
    }
    void push(detail::V v) { own().items.push_back(std::move(v)); }
};

// new TypeReference<List<Movie>>() {}: names the type to read.
template <class T>
class TypeReference : public virtual Poly {
public:
    TypeReference *coil_clone() const override = 0;
};

class ObjectWriter : public Object {
public:
    static constexpr const char *coil_qualified = "coil.json.ObjectWriter";

    explicit ObjectWriter(bool indent = false) : indent_(indent) {}
    Nullable<String> writeValueAsString(const Nullable<Any> &value) {
        web::JsonWriter w;
        web::write(w, value);
        return indent_ ? detail::pretty(w.out) : w.out;
    }

    String coil_str() const { return "ObjectWriter"; }
    bool coil_eq(const ObjectWriter &o) const { return indent_ == o.indent_; }
    Int coil_hash() const { return indent_; }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<ObjectWriter> &o) { return !o.is_null() && coil_eq(o.unchecked()); }

private:
    bool indent_;
};

// Has no settings, so it is a value that threads need no lock for.
class ObjectMapper : public Object {
public:
    static constexpr const char *coil_qualified = "coil.json.ObjectMapper";

    Nullable<String> writeValueAsString(const Nullable<Any> &value) { return ObjectWriter().writeValueAsString(value); }
    Nullable<ObjectWriter> writerWithDefaultPrettyPrinter() { return ObjectWriter(true); }

    template <class T>
    Nullable<T> readValue(const Nullable<String> &content, const Nullable<lang::Class<T>> &) {
        return read_text<T>(content);
    }
    template <class T>
    Nullable<T> readValue(const Nullable<String> &content, const Nullable<TypeReference<T>, true> &) {
        return read_text<T>(content);
    }

    Nullable<JsonNode> readTree(const Nullable<String> &content) {
        const String &text = need(content);
        if (detail::blank(text)) return JsonNode();
        detail::V v = detail::parse(text);
        detail::unique_keys(v);
        return JsonNode(std::move(v));
    }
    Nullable<JsonNode> valueToTree(const Nullable<Any> &value) {
        if (value.is_null()) return null;
        return readTree(writeValueAsString(value));
    }
    template <class T>
    Nullable<T> treeToValue(const Nullable<JsonNode> &node, const Nullable<lang::Class<T>> &) {
        Nullable<T> out;
        if (node.is_null() || !node.unchecked().value()) return out;
        read_into(*node.unchecked().value(), out, nullptr);
        return out;
    }

    Nullable<ObjectNode> createObjectNode() { return ObjectNode(); }
    Nullable<ArrayNode> createArrayNode() { return ArrayNode(); }

    String coil_str() const { return "ObjectMapper"; }
    bool coil_eq(const ObjectMapper &) const { return true; }
    Int coil_hash() const { return 0; }
    Nullable<String> toString() { return coil_str(); }
    Nullable<Int> hashCode() { return coil_hash(); }
    Nullable<Boolean> equals(const Nullable<ObjectMapper> &o) { return !o.is_null(); }

private:
    static const String &need(const Nullable<String> &content) {
        if (content.is_null()) throw Panic("IllegalArgumentException: argument \"content\" is null");
        return content.unchecked();
    }
    template <class T>
    static Nullable<T> read_text(const Nullable<String> &content) {
        const String &text = need(content);
        if (detail::blank(text)) detail::fail("No content to map due to end-of-input");
        detail::V v = detail::parse(text);
        Nullable<T> out;
        read_into(v, out, &text);
        return out;
    }
    // text: the document v was parsed from, for the line and column.
    template <class T>
    static void read_into(const detail::V &v, Nullable<T> &out, const String *text) {
        try {
            web::read(v, out);
        } catch (const web::JsonError &e) {
            String message = e.message();
            if (text && e.at != String::npos) {
                std::size_t line = 1, start = 0;
                for (std::size_t i = 0; i < e.at; i++) {
                    if ((*text)[i] == '\n') {
                        line++;
                        start = i + 1;
                    }
                }
                message += " at [line: " + rt::str(static_cast<Int>(line)) +
                           ", column: " + rt::str(static_cast<Int>(e.at - start + 1)) + "]";
            }
            detail::fail(message);
        } catch (const Panic &e) { // a setter's own failure, wrapped as Jackson does
            detail::fail(e.what());
        }
    }
};

} // namespace json

template <class T>
struct is_poly<json::TypeReference<T>> : std::true_type {};

} // namespace coil
