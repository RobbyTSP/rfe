#include "rfe/ModelLoader.hpp"
#include "rfe/Logger.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>

namespace rfe {

void Model::destroy(const VulkanContext& ctx) {
    for (auto& p : primitives) {
        p.mesh.destroy(ctx);
    }
    primitives.clear();
    totalVertices = 0;
    totalTriangles = 0;
}

namespace {

// Minimal dependency-free recursive-descent JSON parser for glTF 2.0
struct JsonVal {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool bVal = false;
    double nVal = 0.0;
    std::string sVal;
    std::vector<JsonVal> aVal;
    std::map<std::string, JsonVal> oVal;

    bool isObj() const { return type == Type::Object; }
    bool isArr() const { return type == Type::Array; }
    bool isNum() const { return type == Type::Number; }
    bool isStr() const { return type == Type::String; }

    const JsonVal* get(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        auto it = oVal.find(key);
        return (it != oVal.end()) ? &it->second : nullptr;
    }
    int asInt(int def = -1) const {
        if (type != Type::Number || !std::isfinite(nVal)) return def;
        if (nVal < static_cast<double>(std::numeric_limits<int>::min()) ||
            nVal > static_cast<double>(std::numeric_limits<int>::max())) {
            return def;
        }
        return static_cast<int>(std::llround(nVal));
    }
    bool asUint64(uint64_t& out) const {
        if (type != Type::Number || !std::isfinite(nVal) || nVal < 0.0) return false;
        constexpr double kMaxExactDoubleInt = 9007199254740992.0; // 2^53
        if (nVal > kMaxExactDoubleInt) return false;
        out = static_cast<uint64_t>(std::llround(nVal));
        return true;
    }
    float asFloat(float def = 0.0f) const { return (type == Type::Number) ? static_cast<float>(nVal) : def; }
    std::string asStr(const std::string& def = "") const { return (type == Type::String) ? sVal : def; }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : s_(src) {}

    bool parse(JsonVal& out) {
        skipWs();
        if (!parseValue(out)) return false;
        skipWs();
        return true;
    }

private:
    static constexpr int kMaxDepth = 128;

    struct DepthGuard {
        int& d;
        explicit DepthGuard(int& depth) : d(depth) { ++d; }
        ~DepthGuard() { --d; }
    };

    const std::string& s_;
    size_t p_ = 0;
    int depth_ = 0;

    void skipWs() {
        while (p_ < s_.size() && (s_[p_] == ' ' || s_[p_] == '\t' || s_[p_] == '\r' || s_[p_] == '\n')) ++p_;
    }

    bool parseValue(JsonVal& out) {
        if (depth_ >= kMaxDepth) return false;
        DepthGuard guard(depth_);
        skipWs();
        if (p_ >= s_.size()) return false;
        char c = s_[p_];
        if (c == '{') return parseObject(out);
        if (c == '[') return parseArray(out);
        if (c == '"') { out.type = JsonVal::Type::String; return parseString(out.sVal); }
        if (c == 't' && s_.compare(p_, 4, "true") == 0)  { p_ += 4; out.type = JsonVal::Type::Bool; out.bVal = true; return true; }
        if (c == 'f' && s_.compare(p_, 5, "false") == 0) { p_ += 5; out.type = JsonVal::Type::Bool; out.bVal = false; return true; }
        if (c == 'n' && s_.compare(p_, 4, "null") == 0)  { p_ += 4; out.type = JsonVal::Type::Null; return true; }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parseNumber(out);
        return false;
    }

    bool parseString(std::string& out) {
        if (p_ >= s_.size() || s_[p_] != '"') return false;
        ++p_;
        out.clear();
        while (p_ < s_.size()) {
            char c = s_[p_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (p_ >= s_.size()) return false;
                char e = s_[p_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u':
                        if (p_ + 4 > s_.size()) return false;
                        p_ += 4;
                        out.push_back('?');
                        break;
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parseNumber(JsonVal& out) {
        size_t start = p_;
        if (s_[p_] == '-') ++p_;
        while (p_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[p_]))) ++p_;
        if (p_ < s_.size() && s_[p_] == '.') {
            ++p_;
            while (p_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[p_]))) ++p_;
        }
        if (p_ < s_.size() && (s_[p_] == 'e' || s_[p_] == 'E')) {
            ++p_;
            if (p_ < s_.size() && (s_[p_] == '+' || s_[p_] == '-')) ++p_;
            while (p_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[p_]))) ++p_;
        }
        try {
            out.type = JsonVal::Type::Number;
            out.nVal = std::stod(s_.substr(start, p_ - start));
            return true;
        } catch (...) {
            return false;
        }
    }

    bool parseArray(JsonVal& out) {
        ++p_; // '['
        out.type = JsonVal::Type::Array;
        out.aVal.clear();
        skipWs();
        if (p_ < s_.size() && s_[p_] == ']') { ++p_; return true; }
        while (p_ < s_.size()) {
            JsonVal elem;
            if (!parseValue(elem)) return false;
            out.aVal.push_back(std::move(elem));
            skipWs();
            if (p_ < s_.size() && s_[p_] == ',') { ++p_; continue; }
            if (p_ < s_.size() && s_[p_] == ']') { ++p_; return true; }
            return false;
        }
        return false;
    }

    bool parseObject(JsonVal& out) {
        ++p_; // '{'
        out.type = JsonVal::Type::Object;
        out.oVal.clear();
        skipWs();
        if (p_ < s_.size() && s_[p_] == '}') { ++p_; return true; }
        while (p_ < s_.size()) {
            skipWs();
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (p_ >= s_.size() || s_[p_] != ':') return false;
            ++p_;
            JsonVal val;
            if (!parseValue(val)) return false;
            out.oVal[std::move(key)] = std::move(val);
            skipWs();
            if (p_ < s_.size() && s_[p_] == ',') { ++p_; continue; }
            if (p_ < s_.size() && s_[p_] == '}') { ++p_; return true; }
            return false;
        }
        return false;
    }
};

std::vector<uint8_t> decodeBase64(const std::string& b64) {
    static const int8_t kDec[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };
    std::vector<uint8_t> out;
    out.reserve((b64.size() * 3) / 4);
    uint32_t val = 0;
    int bits = -8;
    for (unsigned char c : b64) {
        if (c == '=') break;
        int8_t d = kDec[c];
        if (d < 0) continue;
        val = (val << 6) + static_cast<uint32_t>(d);
        bits += 6;
        if (bits >= 0) {
            out.push_back(static_cast<uint8_t>((val >> bits) & 0xFFu));
            bits -= 8;
        }
    }
    return out;
}

bool readFileBytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    std::streampos sz = f.tellg();
    if (sz <= 0) return false;
    out.resize(static_cast<size_t>(sz));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(out.data()), sz);
    return f.good();
}

struct AccessorInfo {
    int bufferView = -1;
    uint64_t byteOffset = 0;
    int componentType = 0; // 5121=U8, 5123=U16, 5125=U32, 5126=F32
    uint64_t count = 0;
    std::string type;      // "SCALAR", "VEC2", "VEC3", "VEC4"
    bool valid = true;
};

struct BufferViewInfo {
    int buffer = -1;
    uint64_t byteOffset = 0;
    uint64_t byteLength = 0;
    uint64_t byteStride = 0;
    bool valid = true;
};

size_t componentSize(int compType) {
    switch (compType) {
        case 5120: case 5121: return 1;
        case 5122: case 5123: return 2;
        case 5125: case 5126: return 4;
        default: return 0;
    }
}

size_t numComponents(const std::string& type) {
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    if (type == "MAT4") return 16;
    return 0;
}

glm::mat4 parseNodeMatrix(const JsonVal& node) {
    if (const JsonVal* matV = node.get("matrix"); matV && matV->isArr() && matV->aVal.size() == 16) {
        glm::mat4 m(1.0f);
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                m[col][row] = matV->aVal[static_cast<size_t>(col) * 4u + static_cast<size_t>(row)].asFloat(col == row ? 1.0f : 0.0f);
            }
        }
        return m;
    }
    glm::vec3 t(0.0f);
    glm::quat q(1.0f, 0.0f, 0.0f, 0.0f); // (w, x, y, z)
    glm::vec3 s(1.0f);
    if (const JsonVal* tv = node.get("translation"); tv && tv->isArr() && tv->aVal.size() == 3) {
        t = {tv->aVal[0].asFloat(), tv->aVal[1].asFloat(), tv->aVal[2].asFloat()};
    }
    if (const JsonVal* rv = node.get("rotation"); rv && rv->isArr() && rv->aVal.size() == 4) {
        // glTF rotation is [x, y, z, w]
        q = glm::quat(rv->aVal[3].asFloat(1.0f), rv->aVal[0].asFloat(), rv->aVal[1].asFloat(), rv->aVal[2].asFloat());
    }
    if (const JsonVal* sv = node.get("scale"); sv && sv->isArr() && sv->aVal.size() == 3) {
        s = {sv->aVal[0].asFloat(1.0f), sv->aVal[1].asFloat(1.0f), sv->aVal[2].asFloat(1.0f)};
    }
    return glm::translate(glm::mat4(1.0f), t) * glm::mat4_cast(q) * glm::scale(glm::mat4(1.0f), s);
}

void computeSmoothNormals(std::vector<MeshVertex>& verts, const std::vector<uint32_t>& indices) {
    for (auto& v : verts) v.normal = glm::vec3(0.0f);
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        uint32_t i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2];
        if (i0 >= verts.size() || i1 >= verts.size() || i2 >= verts.size()) continue;
        glm::vec3 n = glm::cross(verts[i1].pos - verts[i0].pos, verts[i2].pos - verts[i0].pos);
        verts[i0].normal += n;
        verts[i1].normal += n;
        verts[i2].normal += n;
    }
    for (auto& v : verts) {
        float l = glm::length(v.normal);
        v.normal = (l > 1e-6f) ? (v.normal / l) : glm::vec3(0.0f, 1.0f, 0.0f);
    }
}

std::string jsonEscape(const std::string& s) {
    std::string r;
    r.reserve(s.size() + 4);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  r += "\\\""; break;
            case '\\': r += "\\\\"; break;
            case '\b': r += "\\b"; break;
            case '\f': r += "\\f"; break;
            case '\n': r += "\\n"; break;
            case '\r': r += "\\r"; break;
            case '\t': r += "\\t"; break;
            default:
                if (c < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                    r += buf;
                } else {
                    r.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return r;
}

} // namespace

bool ModelLoader::load(const VulkanContext& ctx, const std::string& path, Model& outModel) {
    outModel.destroy(ctx);
    outModel.sourcePath = path;

    std::vector<uint8_t> fileBytes;
    if (!readFileBytes(path, fileBytes)) {
        RFE_LOG("ModelLoader", "Failed to read glTF/GLB file: %s", path.c_str());
        return false;
    }

    std::string jsonStr;
    std::vector<uint8_t> glbBinChunk;

    // Detect binary glTF 2.0 (.glb) header: magic "glTF" (0x46546C67)
    if (fileBytes.size() >= 20 && std::memcmp(fileBytes.data(), "glTF", 4) == 0) {
        uint32_t version = 0, totalLen = 0;
        std::memcpy(&version, fileBytes.data() + 4, 4);
        std::memcpy(&totalLen, fileBytes.data() + 8, 4);
        if (version != 2) {
            RFE_LOG("ModelLoader", "Unsupported GLB version %u in %s", version, path.c_str());
            return false;
        }
        size_t off = 12;
        while (off + 8 <= fileBytes.size()) {
            uint32_t chunkLen = 0, chunkType = 0;
            std::memcpy(&chunkLen, fileBytes.data() + off, 4);
            std::memcpy(&chunkType, fileBytes.data() + off + 4, 4);
            off += 8;
            if (static_cast<size_t>(chunkLen) > fileBytes.size() - off) break;
            if (chunkType == 0x4E4F534Au) { // "JSON"
                jsonStr.assign(reinterpret_cast<const char*>(fileBytes.data() + off), chunkLen);
            } else if (chunkType == 0x004E4942u) { // "BIN\0"
                glbBinChunk.assign(fileBytes.begin() + static_cast<std::ptrdiff_t>(off),
                                   fileBytes.begin() + static_cast<std::ptrdiff_t>(off + chunkLen));
            }
            off += chunkLen;
        }
    } else {
        jsonStr.assign(reinterpret_cast<const char*>(fileBytes.data()), fileBytes.size());
    }

    JsonVal root;
    JsonParser parser(jsonStr);
    if (!parser.parse(root) || !root.isObj()) {
        RFE_LOG("ModelLoader", "Invalid glTF 2.0 JSON in %s", path.c_str());
        return false;
    }

    // 1. Load binary buffers (GLB BIN chunk, embedded data URI base64, or external .bin file)
    std::vector<std::vector<uint8_t>> buffers;
    namespace fs = std::filesystem;
    fs::path basePath = fs::path(path).parent_path();
    if (basePath.empty()) basePath = fs::current_path();
    std::error_code baseEc;
    fs::path canonicalBase = fs::canonical(basePath, baseEc);
    if (const JsonVal* bufsV = root.get("buffers"); bufsV && bufsV->isArr()) {
        buffers.resize(bufsV->aVal.size());
        for (size_t i = 0; i < bufsV->aVal.size(); ++i) {
            const JsonVal& b = bufsV->aVal[i];
            const JsonVal* uriV = b.get("uri");
            if (!uriV || !uriV->isStr() || uriV->sVal.empty()) {
                buffers[i] = glbBinChunk;
            } else if (uriV->sVal.rfind("data:", 0) == 0) {
                size_t comma = uriV->sVal.find(',');
                if (comma != std::string::npos) {
                    buffers[i] = decodeBase64(uriV->sVal.substr(comma + 1));
                }
            } else {
                fs::path relPath(uriV->sVal);
                if (relPath.is_absolute() || relPath.has_root_name() || relPath.has_root_directory()) {
                    RFE_LOG("ModelLoader", "Rejected absolute external buffer URI: %s", uriV->sVal.c_str());
                    return false;
                }
                for (const auto& part : relPath) {
                    if (part == "..") {
                        RFE_LOG("ModelLoader", "Rejected path traversal in external buffer URI: %s", uriV->sVal.c_str());
                        return false;
                    }
                }
                std::error_code ec;
                fs::path resolved = fs::canonical(canonicalBase / relPath, ec);
                if (ec || baseEc) {
                    RFE_LOG("ModelLoader", "Failed to resolve external buffer URI: %s", uriV->sVal.c_str());
                    return false;
                }
                auto baseIt = canonicalBase.begin();
                auto resIt = resolved.begin();
                bool withinBase = true;
                for (; baseIt != canonicalBase.end(); ++baseIt, ++resIt) {
                    if (resIt == resolved.end() || *baseIt != *resIt) {
                        withinBase = false;
                        break;
                    }
                }
                if (!withinBase) {
                    RFE_LOG("ModelLoader", "Rejected external buffer URI escaping base directory: %s", uriV->sVal.c_str());
                    return false;
                }
                if (!readFileBytes(resolved.string(), buffers[i])) {
                    RFE_LOG("ModelLoader", "Failed to read external buffer file: %s", resolved.string().c_str());
                    return false;
                }
            }
        }
    }

    // 2. Parse bufferViews & accessors
    std::vector<BufferViewInfo> views;
    if (const JsonVal* bvsV = root.get("bufferViews"); bvsV && bvsV->isArr()) {
        views.reserve(bvsV->aVal.size());
        for (const auto& bv : bvsV->aVal) {
            BufferViewInfo info{};
            if (auto* v = bv.get("buffer")) info.buffer = v->asInt(-1);
            if (auto* v = bv.get("byteOffset")) { if (!v->asUint64(info.byteOffset)) info.valid = false; }
            if (auto* v = bv.get("byteLength")) { if (!v->asUint64(info.byteLength)) info.valid = false; } else { info.valid = false; }
            if (auto* v = bv.get("byteStride")) { if (!v->asUint64(info.byteStride)) info.valid = false; }
            views.push_back(info);
        }
    }

    std::vector<AccessorInfo> accessors;
    if (const JsonVal* accsV = root.get("accessors"); accsV && accsV->isArr()) {
        accessors.reserve(accsV->aVal.size());
        for (const auto& ac : accsV->aVal) {
            AccessorInfo info{};
            if (auto* v = ac.get("bufferView")) info.bufferView = v->asInt(-1);
            if (auto* v = ac.get("byteOffset")) { if (!v->asUint64(info.byteOffset)) info.valid = false; }
            if (auto* v = ac.get("componentType")) info.componentType = v->asInt(0);
            if (auto* v = ac.get("count")) { if (!v->asUint64(info.count)) info.valid = false; } else { info.valid = false; }
            if (auto* v = ac.get("type")) info.type = v->asStr();
            accessors.push_back(info);
        }
    }

    auto readAccessorPtr = [&](int accIdx, const uint8_t*& outPtr, size_t& outStride, AccessorInfo& outInfo) -> bool {
        if (accIdx < 0 || static_cast<size_t>(accIdx) >= accessors.size()) return false;
        outInfo = accessors[static_cast<size_t>(accIdx)];
        if (!outInfo.valid || outInfo.count == 0) return false;
        if (outInfo.bufferView < 0 || static_cast<size_t>(outInfo.bufferView) >= views.size()) return false;
        const auto& bv = views[static_cast<size_t>(outInfo.bufferView)];
        if (!bv.valid) return false;
        if (bv.buffer < 0 || static_cast<size_t>(bv.buffer) >= buffers.size()) return false;
        const auto& buf = buffers[static_cast<size_t>(bv.buffer)];
        const uint64_t bufSize = static_cast<uint64_t>(buf.size());
        if (bv.byteOffset > bufSize || bv.byteLength > bufSize - bv.byteOffset) return false;

        const uint64_t elemSize = static_cast<uint64_t>(componentSize(outInfo.componentType)) *
                                  static_cast<uint64_t>(numComponents(outInfo.type));
        if (elemSize == 0) return false;
        if (bv.byteStride != 0 && bv.byteStride < elemSize) return false;
        const uint64_t stride = (bv.byteStride > 0) ? bv.byteStride : elemSize;

        if (outInfo.byteOffset > bv.byteLength) return false;
        const uint64_t availInView = bv.byteLength - outInfo.byteOffset;
        if (elemSize > availInView) return false;
        const uint64_t maxSpan = availInView - elemSize;
        if (outInfo.count - 1ULL > maxSpan / stride) return false;

        const uint64_t startOff = bv.byteOffset + outInfo.byteOffset;
        if (startOff > static_cast<uint64_t>(std::numeric_limits<size_t>::max()) ||
            stride > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) return false;

        outStride = static_cast<size_t>(stride);
        outPtr = buf.data() + static_cast<size_t>(startOff);
        return true;
    };

    // 3. Parse PBR materials
    std::vector<PbrMaterial> materials;
    if (const JsonVal* matsV = root.get("materials"); matsV && matsV->isArr()) {
        materials.reserve(matsV->aVal.size());
        for (const auto& m : matsV->aVal) {
            PbrMaterial mat{};
            if (auto* n = m.get("name")) mat.name = n->asStr();
            if (const JsonVal* pbr = m.get("pbrMetallicRoughness"); pbr && pbr->isObj()) {
                if (const JsonVal* bc = pbr->get("baseColorFactor"); bc && bc->isArr() && bc->aVal.size() == 4) {
                    mat.baseColor = {bc->aVal[0].asFloat(1.0f), bc->aVal[1].asFloat(1.0f),
                                     bc->aVal[2].asFloat(1.0f), bc->aVal[3].asFloat(1.0f)};
                }
                if (auto* mf = pbr->get("metallicFactor")) mat.metallic = mf->asFloat(0.0f);
                if (auto* rf = pbr->get("roughnessFactor")) mat.roughness = rf->asFloat(0.55f);
            }
            if (const JsonVal* ef = m.get("emissiveFactor"); ef && ef->isArr() && ef->aVal.size() == 3) {
                mat.emissive = {ef->aVal[0].asFloat(), ef->aVal[1].asFloat(), ef->aVal[2].asFloat()};
            }
            materials.push_back(std::move(mat));
        }
    }

    // 4. Collect (meshIdx, worldMatrix) pairs from scene node hierarchy (or fallback to all meshes at identity)
    const JsonVal* meshesV = root.get("meshes");
    if (!meshesV || !meshesV->isArr() || meshesV->aVal.empty()) {
        RFE_LOG("ModelLoader", "No meshes found in %s", path.c_str());
        return false;
    }

    struct MeshInstance {
        int meshIdx;
        glm::mat4 transform;
    };
    std::vector<MeshInstance> instances;

    const JsonVal* nodesV = root.get("nodes");
    if (nodesV && nodesV->isArr() && !nodesV->aVal.empty()) {
        constexpr int kMaxNodeDepth = 128;
        std::vector<int> activePath;
        auto visitNode = [&](auto& self, int nodeIdx, const glm::mat4& parentM, int depth) -> void {
            if (depth >= kMaxNodeDepth) return;
            if (nodeIdx < 0 || static_cast<size_t>(nodeIdx) >= nodesV->aVal.size()) return;
            if (std::find(activePath.begin(), activePath.end(), nodeIdx) != activePath.end()) return;
            activePath.push_back(nodeIdx);
            const JsonVal& nd = nodesV->aVal[static_cast<size_t>(nodeIdx)];
            glm::mat4 worldM = parentM * parseNodeMatrix(nd);
            if (auto* mIdxV = nd.get("mesh")) {
                int mIdx = mIdxV->asInt(-1);
                if (mIdx >= 0 && static_cast<size_t>(mIdx) < meshesV->aVal.size()) {
                    instances.push_back({mIdx, worldM});
                }
            }
            if (const JsonVal* chV = nd.get("children"); chV && chV->isArr()) {
                for (const auto& c : chV->aVal) self(self, c.asInt(-1), worldM, depth + 1);
            }
            activePath.pop_back();
        };

        bool visitedScene = false;
        if (const JsonVal* scenesV = root.get("scenes"); scenesV && scenesV->isArr() && !scenesV->aVal.empty()) {
            int defScene = 0;
            if (auto* sV = root.get("scene")) defScene = std::clamp(sV->asInt(0), 0, static_cast<int>(scenesV->aVal.size()) - 1);
            if (const JsonVal* rootNodes = scenesV->aVal[static_cast<size_t>(defScene)].get("nodes"); rootNodes && rootNodes->isArr()) {
                for (const auto& rn : rootNodes->aVal) visitNode(visitNode, rn.asInt(-1), glm::mat4(1.0f), 0);
                visitedScene = true;
            }
        }
        if (!visitedScene) {
            std::vector<uint8_t> isChild(nodesV->aVal.size(), 0);
            for (const auto& nd : nodesV->aVal) {
                if (const JsonVal* chV = nd.get("children"); chV && chV->isArr()) {
                    for (const auto& c : chV->aVal) {
                        int ci = c.asInt(-1);
                        if (ci >= 0 && static_cast<size_t>(ci) < isChild.size()) {
                            isChild[static_cast<size_t>(ci)] = 1;
                        }
                    }
                }
            }
            for (size_t ni = 0; ni < nodesV->aVal.size(); ++ni) {
                if (!isChild[ni]) {
                    visitNode(visitNode, static_cast<int>(ni), glm::mat4(1.0f), 0);
                }
            }
        }
    }
    if (instances.empty()) {
        for (size_t mi = 0; mi < meshesV->aVal.size(); ++mi) instances.push_back({static_cast<int>(mi), glm::mat4(1.0f)});
    }

    // 5. Decode primitives & upload to Vulkan GPU buffers
    glm::vec3 minB(1e9f), maxB(-1e9f);
    for (const auto& inst : instances) {
        const JsonVal& meshObj = meshesV->aVal[static_cast<size_t>(inst.meshIdx)];
        const JsonVal* primsV = meshObj.get("primitives");
        if (!primsV || !primsV->isArr()) continue;

        glm::mat3 normMat = glm::transpose(glm::inverse(glm::mat3(inst.transform)));

        for (const auto& prim : primsV->aVal) {
            const JsonVal* attrs = prim.get("attributes");
            if (!attrs || !attrs->isObj()) continue;

            const JsonVal* posAccV = attrs->get("POSITION");
            if (!posAccV) continue;

            const uint8_t* posPtr = nullptr;
            size_t posStride = 0;
            AccessorInfo posInfo{};
            if (!readAccessorPtr(posAccV->asInt(-1), posPtr, posStride, posInfo) || posInfo.componentType != 5126 || posInfo.type != "VEC3") {
                continue;
            }

            const size_t vertCount = static_cast<size_t>(posInfo.count);
            std::vector<MeshVertex> verts(vertCount);
            for (size_t i = 0; i < vertCount; ++i) {
                glm::vec3 p{};
                std::memcpy(&p, posPtr + i * posStride, sizeof(glm::vec3));
                glm::vec3 wp = glm::vec3(inst.transform * glm::vec4(p, 1.0f));
                verts[i].pos = wp;
                verts[i].normal = glm::vec3(0.0f, 1.0f, 0.0f);
                verts[i].uv = glm::vec2(0.0f, 0.0f);
                minB = glm::min(minB, wp);
                maxB = glm::max(maxB, wp);
            }

            bool hasNormals = false;
            if (const JsonVal* normAccV = attrs->get("NORMAL")) {
                const uint8_t* nPtr = nullptr;
                size_t nStride = 0;
                AccessorInfo nInfo{};
                if (readAccessorPtr(normAccV->asInt(-1), nPtr, nStride, nInfo) &&
                    nInfo.componentType == 5126 && nInfo.type == "VEC3" && nInfo.count == posInfo.count) {
                    for (size_t i = 0; i < vertCount; ++i) {
                        glm::vec3 n{};
                        std::memcpy(&n, nPtr + i * nStride, sizeof(glm::vec3));
                        glm::vec3 wn = normMat * n;
                        float l = glm::length(wn);
                        verts[i].normal = (l > 1e-6f) ? (wn / l) : glm::vec3(0.0f, 1.0f, 0.0f);
                    }
                    hasNormals = true;
                }
            }

            if (const JsonVal* uvAccV = attrs->get("TEXCOORD_0")) {
                const uint8_t* uPtr = nullptr;
                size_t uStride = 0;
                AccessorInfo uInfo{};
                if (readAccessorPtr(uvAccV->asInt(-1), uPtr, uStride, uInfo) &&
                    uInfo.componentType == 5126 && uInfo.type == "VEC2" && uInfo.count == posInfo.count) {
                    for (size_t i = 0; i < vertCount; ++i) {
                        std::memcpy(&verts[i].uv, uPtr + i * uStride, sizeof(glm::vec2));
                    }
                }
            }

            std::vector<uint32_t> indices;
            bool indicesValid = true;
            if (const JsonVal* idxAccV = prim.get("indices")) {
                const uint8_t* iPtr = nullptr;
                size_t iStride = 0;
                AccessorInfo iInfo{};
                if (readAccessorPtr(idxAccV->asInt(-1), iPtr, iStride, iInfo) &&
                    iInfo.type == "SCALAR" &&
                    (iInfo.componentType == 5121 || iInfo.componentType == 5123 || iInfo.componentType == 5125)) {
                    indices.resize(static_cast<size_t>(iInfo.count));
                    for (size_t i = 0; i < static_cast<size_t>(iInfo.count); ++i) {
                        const uint8_t* p = iPtr + i * iStride;
                        uint32_t idxVal = 0;
                        if (iInfo.componentType == 5121) { idxVal = *p; }
                        else if (iInfo.componentType == 5123) { uint16_t v = 0; std::memcpy(&v, p, 2); idxVal = v; }
                        else { uint32_t v = 0; std::memcpy(&v, p, 4); idxVal = v; }
                        if (idxVal >= verts.size()) {
                            indicesValid = false;
                            break;
                        }
                        indices[i] = idxVal;
                    }
                } else {
                    indicesValid = false;
                }
            }
            if (!indicesValid) continue;
            if (indices.empty()) {
                indices.resize(verts.size());
                for (size_t i = 0; i < verts.size(); ++i) indices[i] = static_cast<uint32_t>(i);
            }

            if (!hasNormals) {
                computeSmoothNormals(verts, indices);
            }

            PbrMaterial mat{};
            if (const JsonVal* matV = prim.get("material")) {
                int mIdx = matV->asInt(-1);
                if (mIdx >= 0 && static_cast<size_t>(mIdx) < materials.size()) {
                    mat = materials[static_cast<size_t>(mIdx)];
                }
            }

            ModelPrimitive mp{};
            if (mp.mesh.upload(ctx, verts, indices)) {
                mp.material = std::move(mat);
                mp.localTransform = glm::mat4(1.0f);
                outModel.totalVertices += static_cast<uint32_t>(verts.size());
                outModel.totalTriangles += static_cast<uint32_t>(indices.size() / 3);
                outModel.primitives.push_back(std::move(mp));
            }
        }
    }

    if (outModel.primitives.empty()) {
        RFE_LOG("ModelLoader", "glTF 2.0 loaded 0 valid primitives from %s", path.c_str());
        return false;
    }

    outModel.minBound = minB;
    outModel.maxBound = maxB;
    RFE_LOG("ModelLoader", "Loaded glTF 2.0 '%s' (%zu primitives, %u verts, %u tris)",
            path.c_str(), outModel.primitives.size(), outModel.totalVertices, outModel.totalTriangles);
    return true;
}

bool ModelLoader::saveGlb(const std::string& path, const std::vector<RawPrimitive>& primitives) {
    if (primitives.empty()) return false;

    std::vector<uint8_t> bin;
    auto appendBytes = [&](const void* data, size_t n) -> size_t {
        while (bin.size() % 4 != 0) bin.push_back(0);
        size_t off = bin.size();
        const auto* b = reinterpret_cast<const uint8_t*>(data);
        bin.insert(bin.end(), b, b + n);
        return off;
    };

    std::ostringstream bvJson, accJson, matJson, primJson;
    int bvIdx = 0, accIdx = 0;
    size_t emittedCount = 0;

    for (size_t pi = 0; pi < primitives.size(); ++pi) {
        const auto& pr = primitives[pi];
        if (pr.vertices.empty() || pr.indices.empty()) continue;

        std::vector<glm::vec3> pos(pr.vertices.size());
        std::vector<glm::vec3> nrm(pr.vertices.size());
        std::vector<glm::vec2> uvs(pr.vertices.size());
        glm::vec3 mn(1e9f), mx(-1e9f);
        for (size_t i = 0; i < pr.vertices.size(); ++i) {
            pos[i] = pr.vertices[i].pos;
            nrm[i] = pr.vertices[i].normal;
            uvs[i] = pr.vertices[i].uv;
            mn = glm::min(mn, pos[i]);
            mx = glm::max(mx, pos[i]);
        }

        size_t posOff = appendBytes(pos.data(), pos.size() * sizeof(glm::vec3));
        size_t nrmOff = appendBytes(nrm.data(), nrm.size() * sizeof(glm::vec3));
        size_t uvOff  = appendBytes(uvs.data(), uvs.size() * sizeof(glm::vec2));
        size_t idxOff = appendBytes(pr.indices.data(), pr.indices.size() * sizeof(uint32_t));

        int posBv = bvIdx++, nrmBv = bvIdx++, uvBv = bvIdx++, idxBv = bvIdx++;
        if (posBv > 0) bvJson << ",";
        bvJson << "{\"buffer\":0,\"byteOffset\":" << posOff << ",\"byteLength\":" << pos.size() * 12 << ",\"target\":34962},"
               << "{\"buffer\":0,\"byteOffset\":" << nrmOff << ",\"byteLength\":" << nrm.size() * 12 << ",\"target\":34962},"
               << "{\"buffer\":0,\"byteOffset\":" << uvOff  << ",\"byteLength\":" << uvs.size() * 8  << ",\"target\":34962},"
               << "{\"buffer\":0,\"byteOffset\":" << idxOff << ",\"byteLength\":" << pr.indices.size() * 4 << ",\"target\":34963}";

        int posAcc = accIdx++, nrmAcc = accIdx++, uvAcc = accIdx++, idxAcc = accIdx++;
        if (posAcc > 0) accJson << ",";
        accJson << "{\"bufferView\":" << posBv << ",\"componentType\":5126,\"count\":" << pos.size()
                << ",\"type\":\"VEC3\",\"min\":[" << mn.x << "," << mn.y << "," << mn.z
                << "],\"max\":[" << mx.x << "," << mx.y << "," << mx.z << "]},"
                << "{\"bufferView\":" << nrmBv << ",\"componentType\":5126,\"count\":" << nrm.size() << ",\"type\":\"VEC3\"},"
                << "{\"bufferView\":" << uvBv  << ",\"componentType\":5126,\"count\":" << uvs.size() << ",\"type\":\"VEC2\"},"
                << "{\"bufferView\":" << idxBv << ",\"componentType\":5125,\"count\":" << pr.indices.size() << ",\"type\":\"SCALAR\"}";

        if (emittedCount > 0) { matJson << ","; primJson << ","; }
        const auto& m = pr.material;
        matJson << "{\"name\":\"" << jsonEscape(m.name) << "\",\"pbrMetallicRoughness\":{\"baseColorFactor\":["
                << m.baseColor.r << "," << m.baseColor.g << "," << m.baseColor.b << "," << m.baseColor.a
                << "],\"metallicFactor\":" << m.metallic << ",\"roughnessFactor\":" << m.roughness
                << "},\"emissiveFactor\":[" << m.emissive.r << "," << m.emissive.g << "," << m.emissive.b << "]}";
        primJson << "{\"attributes\":{\"POSITION\":" << posAcc << ",\"NORMAL\":" << nrmAcc
                 << ",\"TEXCOORD_0\":" << uvAcc << "},\"indices\":" << idxAcc << ",\"material\":" << emittedCount << "}";
        ++emittedCount;
    }
    if (emittedCount == 0) return false;
    while (bin.size() % 4 != 0) bin.push_back(0);

    std::ostringstream json;
    json << "{\"asset\":{\"version\":\"2.0\",\"generator\":\"RFE ModelLoader 0.8.0\"},"
         << "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0}],"
         << "\"meshes\":[{\"primitives\":[" << primJson.str() << "]}],"
         << "\"materials\":[" << matJson.str() << "],"
         << "\"accessors\":[" << accJson.str() << "],"
         << "\"bufferViews\":[" << bvJson.str() << "],"
         << "\"buffers\":[{\"byteLength\":" << bin.size() << "}]}";

    std::string jStr = json.str();
    while (jStr.size() % 4 != 0) jStr.push_back(' ');

    uint32_t totalLen = 12u + 8u + static_cast<uint32_t>(jStr.size()) + 8u + static_cast<uint32_t>(bin.size());
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;

    uint32_t hdr[3] = {0x46546C67u, 2u, totalLen};
    uint32_t jHdr[2] = {static_cast<uint32_t>(jStr.size()), 0x4E4F534Au};
    uint32_t bHdr[2] = {static_cast<uint32_t>(bin.size()), 0x004E4942u};
    out.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
    out.write(reinterpret_cast<const char*>(jHdr), sizeof(jHdr));
    out.write(jStr.data(), static_cast<std::streamsize>(jStr.size()));
    out.write(reinterpret_cast<const char*>(bHdr), sizeof(bHdr));
    out.write(reinterpret_cast<const char*>(bin.data()), static_cast<std::streamsize>(bin.size()));
    return out.good();
}

} // namespace rfe
