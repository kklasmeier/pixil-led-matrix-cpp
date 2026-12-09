// Regenerate tests/golden/draw_batch.jsonl using native DrawBatch packing.
// Usage: ./build/release/regen_draw_batch_goldens [in.jsonl] > out.jsonl
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "emit/draw_batch.h"
#include "util/json.h"

using namespace pixil;

namespace {

Value from_json(const json::Node& n) {
    switch (n.type) {
        case json::Node::Type::Null: return Value::none();
        case json::Node::Type::Bool: return Value::boolean(n.b);
        case json::Node::Type::Int: return Value::integer(n.i);
        case json::Node::Type::Float: return Value::real(n.d);
        case json::Node::Type::String: return Value::str(n.s);
        default: throw std::runtime_error("unsupported golden arg");
    }
}

std::string to_hex(const std::vector<uint8_t>& bytes, size_t from) {
    std::string out;
    char buf[3];
    for (size_t i = from; i < bytes.size(); ++i) {
        std::snprintf(buf, sizeof buf, "%02x", bytes[i]);
        out += buf;
    }
    return out;
}

std::string json_escape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '\\' || c == '"') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

std::string arg_json(const json::Node& n) {
    switch (n.type) {
        case json::Node::Type::Null: return "null";
        case json::Node::Type::Bool: return n.b ? "true" : "false";
        case json::Node::Type::Int: return std::to_string(n.i);
        case json::Node::Type::Float: {
            std::ostringstream os;
            os.precision(17);
            os << n.d;
            return os.str();
        }
        case json::Node::Type::String: return std::string("\"") + json_escape(n.s) + "\"";
        default: return "null";
    }
}

}  // namespace

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "tests/golden/draw_batch.jsonl";
    std::ifstream in(path);
    if (!in) {
        std::cerr << "missing " << path << "\n";
        return 1;
    }
    DrawBatch batch;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        json::Node rec = json::parse(line);
        const std::string id = rec.get("id")->s;
        if (id == "batch") {
            std::string b64 = base64_encode(batch.bytes().data(), batch.bytes().size());
            std::cout << "{\"id\":\"batch\",\"b64\":\"" << b64 << "\"}\n";
            continue;
        }
        std::vector<Value> args;
        std::ostringstream args_json;
        args_json << "[";
        bool first = true;
        for (const auto& a : rec.get("args")->items) {
            if (!first) args_json << ",";
            first = false;
            args_json << arg_json(a);
            args.push_back(from_json(a));
        }
        args_json << "]";
        const std::string cmd = rec.get("cmd")->s;
        const size_t before = batch.bytes().size();
        std::cout << "{\"id\":\"" << json_escape(id) << "\",\"cmd\":\"" << json_escape(cmd)
                  << "\",\"args\":" << args_json.str();
        try {
            bool appended = batch.append(cmd, args);
            if (appended) {
                std::cout << ",\"hex\":\"" << to_hex(batch.bytes(), before) << "\"}\n";
            } else {
                // Off-panel / empty shape: legacy emitted no bytes; keep as empty hex.
                std::cout << ",\"hex\":\"\"}\n";
            }
        } catch (const std::exception&) {
            std::cout << ",\"error\":\"ValueError\"}\n";
        }
    }
    return 0;
}
