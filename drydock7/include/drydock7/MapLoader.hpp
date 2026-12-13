#pragma once

#include "Math.hpp"

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace drydock7 {

enum class SurfaceType : uint8_t {
  Concrete = 0,
  Brick = 1,
  Metal = 2,
  Wood = 3,
  Fabric = 4,
  Dirt = 5,
  Water = 6,
  Unknown = 7,
};

inline SurfaceType parseSurfaceType(const std::string& s) noexcept {
  if (s == "concrete") return SurfaceType::Concrete;
  if (s == "brick") return SurfaceType::Brick;
  if (s == "metal") return SurfaceType::Metal;
  if (s == "wood") return SurfaceType::Wood;
  if (s == "fabric") return SurfaceType::Fabric;
  if (s == "dirt") return SurfaceType::Dirt;
  if (s == "water") return SurfaceType::Water;
  return SurfaceType::Unknown;
}

struct MaterialDef {
  std::string id;
  Vec3 albedo = {0.7f, 0.7f, 0.7f};
  float metallic = 0.0f;
  float roughness = 0.8f;
  SurfaceType surfaceType = SurfaceType::Concrete;
};

struct MapBounds {
  float minX = -17.0f;
  float maxX = 17.0f;
  float minY = -2.0f;
  float maxY = 12.0f;
  float minZ = -27.0f;
  float maxZ = 27.0f;
  float widthMeters = 34.0f;
  float lengthMeters = 54.0f;
};

struct MapMetrics {
  float playerEyeHeight = 1.8f;
  float playerRadius = 0.42f;
  float crouchCoverHeight = 1.1f;
  float fullCoverHeight = 2.2f;
  float catwalkDeckHeight = 3.4f;
  float trenchFloorDepth = -1.6f;
};

struct MapLighting {
  Vec3 sunDirection = {0.44f, 0.81f, 0.39f};
  Vec3 sunColor = {1.0f, 0.96f, 0.88f};
  float sunIntensity = 4.6f;
  Vec3 skyHemisphereColor = {0.46f, 0.72f, 0.98f};
  Vec3 groundHemisphereColor = {0.44f, 0.42f, 0.38f};
  float ambientIntensity = 0.68f;
  Vec3 fogColor = {0.74f, 0.87f, 0.97f};
  float fogDensity = 0.0085f;
  float fogHeightFalloff = 0.14f;
};

struct StaticGeometryPiece {
  std::string id;
  std::string zone;
  std::string shape;  // "box", "ramp", "ladder", "plane"
  Vec3 position;
  Vec3 size;
  Vec3 rotationDeg;
  std::string materialId;
  int materialIndex = -1;
  bool collidable = true;
  Mat4 modelMatrix;
};

// Material-sorted static batch for low-draw-call mobile rendering.
struct StaticMaterialBatch {
  std::string materialId;
  int materialIndex = -1;
  std::vector<Mat4> instanceMatrices;
  std::vector<std::string> pieceIds;
};

// Instanced prop batch grouped by (propType, materialId) for glDrawElementsInstanced.
struct InstancedPropBatch {
  std::string propType;
  std::string materialId;
  int materialIndex = -1;
  std::vector<Mat4> transforms;
  std::vector<std::string> ids;
};

struct ColliderVolume {
  std::string id;
  std::string zone;
  std::string materialId;
  SurfaceType surfaceType = SurfaceType::Concrete;
  AABB aabb;
  OBB obb;
  bool isRamp = false;
  bool isLadder = false;
  bool isFloorDeck = false;
};

struct SpawnPoint {
  std::string id;
  int team = 0;  // 0 = North, 1 = South
  std::string zone;
  Vec3 position;
  float yawDeg = 0.0f;
  std::vector<std::string> exits;
  std::string protectedBy;
};

struct NavNode {
  std::string id;
  std::string label;
  Vec3 position;
  std::vector<std::string> links;
  std::vector<int> linkIndices;
};

struct RaycastHit {
  bool hit = false;
  float distance = 0.0f;
  Vec3 point;
  Vec3 normal;
  int colliderIndex = -1;
  SurfaceType surfaceType = SurfaceType::Unknown;
};

struct DrydockMapData {
  std::string schemaVersion;
  std::string mapId;
  std::string name;
  std::string theme;
  std::string coordinateSystem;

  MapBounds bounds;
  MapMetrics metrics;
  MapLighting lighting;

  std::vector<MaterialDef> materials;
  std::unordered_map<std::string, int> materialLookup;

  std::vector<StaticGeometryPiece> staticGeometry;
  std::vector<StaticGeometryPiece> vistaGeometry;
  std::vector<StaticMaterialBatch> staticBatches;
  std::vector<InstancedPropBatch> instancedPropBatches;
  std::vector<ColliderVolume> colliders;

  std::vector<SpawnPoint> spawns;
  std::vector<NavNode> navNodes;
  std::unordered_map<std::string, int> navLookup;

  bool raycast(const Ray& ray, float maxDist, RaycastHit& outHit, bool ignoreFloors = false) const noexcept {
    outHit = RaycastHit{};
    float bestT = maxDist;
    int bestIdx = -1;
    Vec3 bestNormal = {0.0f, 1.0f, 0.0f};

    for (size_t i = 0; i < colliders.size(); ++i) {
      const ColliderVolume& col = colliders[i];
      if (ignoreFloors && col.isFloorDeck) continue;

      float broadT = 0.0f;
      if (!rayIntersectsAABB(ray, col.aabb, bestT, broadT)) continue;

      float exactT = 0.0f;
      Vec3 exactN;
      if (rayIntersectsOBB(ray, col.obb, bestT, exactT, exactN)) {
        if (exactT < bestT) {
          bestT = exactT;
          bestIdx = static_cast<int>(i);
          bestNormal = exactN;
        }
      }
    }

    if (bestIdx >= 0) {
      outHit.hit = true;
      outHit.distance = bestT;
      outHit.point = ray.origin + ray.dir * bestT;
      outHit.normal = bestNormal;
      outHit.colliderIndex = bestIdx;
      outHit.surfaceType = colliders[static_cast<size_t>(bestIdx)].surfaceType;
      return true;
    }
    return false;
  }

  bool hasLineOfSight(const Vec3& from, const Vec3& to) const noexcept {
    const Vec3 delta = to - from;
    const float dist = length(delta);
    if (dist <= 1e-4f) return true;
    const Ray ray{from, delta / dist};
    RaycastHit hit;
    return !raycast(ray, dist - 0.05f, hit, false);
  }
};

namespace detail {

struct JsonValue {
  enum class Type { Null, Bool, Number, String, Array, Object };
  Type type = Type::Null;
  bool boolVal = false;
  double numVal = 0.0;
  std::string strVal;
  std::vector<JsonValue> arrVal;
  std::unordered_map<std::string, JsonValue> objVal;

  const JsonValue* find(const std::string& key) const noexcept {
    if (type != Type::Object) return nullptr;
    auto it = objVal.find(key);
    return it == objVal.end() ? nullptr : &it->second;
  }

  std::string asString(const std::string& fallback = "") const {
    return type == Type::String ? strVal : fallback;
  }

  float asFloat(float fallback = 0.0f) const noexcept {
    return type == Type::Number ? static_cast<float>(numVal) : fallback;
  }

  int asInt(int fallback = 0) const noexcept {
    return type == Type::Number ? static_cast<int>(numVal) : fallback;
  }

  bool asBool(bool fallback = false) const noexcept {
    return type == Type::Bool ? boolVal : fallback;
  }

  Vec3 asVec3(const Vec3& fallback = {}) const noexcept {
    if (type != Type::Array || arrVal.size() < 3) return fallback;
    return {arrVal[0].asFloat(fallback.x), arrVal[1].asFloat(fallback.y), arrVal[2].asFloat(fallback.z)};
  }
};

class JsonParser {
 public:
  explicit JsonParser(const std::string& src) : src_(src) {}

  bool parse(JsonValue& out, std::string* err) {
    skipWs();
    if (!parseValue(out, err)) return false;
    skipWs();
    if (pos_ != src_.size()) {
      if (err) *err = "Unexpected trailing tokens in JSON at byte " + std::to_string(pos_);
      return false;
    }
    return true;
  }

 private:
  const std::string& src_;
  size_t pos_ = 0;

  void skipWs() noexcept {
    while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
      ++pos_;
    }
  }

  bool consume(char expected) noexcept {
    skipWs();
    if (pos_ < src_.size() && src_[pos_] == expected) {
      ++pos_;
      return true;
    }
    return false;
  }

  bool parseValue(JsonValue& out, std::string* err) {
    skipWs();
    if (pos_ >= src_.size()) {
      if (err) *err = "Unexpected end of JSON input";
      return false;
    }
    const char c = src_[pos_];
    if (c == '{') return parseObject(out, err);
    if (c == '[') return parseArray(out, err);
    if (c == '"') return parseStringValue(out, err);
    if (c == 't' || c == 'f') return parseBool(out, err);
    if (c == 'n') return parseNull(out, err);
    if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parseNumber(out, err);

    if (err) *err = std::string("Unexpected character '") + c + "' at byte " + std::to_string(pos_);
    return false;
  }

  bool parseObject(JsonValue& out, std::string* err) {
    out.type = JsonValue::Type::Object;
    ++pos_;  // '{'
    skipWs();
    if (consume('}')) return true;

    while (true) {
      skipWs();
      std::string key;
      if (!parseRawString(key, err)) return false;
      if (!consume(':')) {
        if (err) *err = "Expected ':' after JSON key '" + key + "'";
        return false;
      }
      JsonValue val;
      if (!parseValue(val, err)) return false;
      out.objVal.emplace(std::move(key), std::move(val));

      skipWs();
      if (consume('}')) return true;
      if (!consume(',')) {
        if (err) *err = "Expected ',' or '}' in JSON object at byte " + std::to_string(pos_);
        return false;
      }
    }
  }

  bool parseArray(JsonValue& out, std::string* err) {
    out.type = JsonValue::Type::Array;
    ++pos_;  // '['
    skipWs();
    if (consume(']')) return true;

    while (true) {
      JsonValue elem;
      if (!parseValue(elem, err)) return false;
      out.arrVal.push_back(std::move(elem));

      skipWs();
      if (consume(']')) return true;
      if (!consume(',')) {
        if (err) *err = "Expected ',' or ']' in JSON array at byte " + std::to_string(pos_);
        return false;
      }
    }
  }

  bool parseStringValue(JsonValue& out, std::string* err) {
    out.type = JsonValue::Type::String;
    return parseRawString(out.strVal, err);
  }

  bool parseRawString(std::string& out, std::string* err) {
    skipWs();
    if (pos_ >= src_.size() || src_[pos_] != '"') {
      if (err) *err = "Expected '\"' at byte " + std::to_string(pos_);
      return false;
    }
    ++pos_;
    out.clear();
    while (pos_ < src_.size()) {
      const char c = src_[pos_++];
      if (c == '"') return true;
      if (c == '\\') {
        if (pos_ >= src_.size()) {
          if (err) *err = "Unterminated escape sequence in JSON string";
          return false;
        }
        const char esc = src_[pos_++];
        switch (esc) {
          case '"': out.push_back('"'); break;
          case '\\': out.push_back('\\'); break;
          case '/': out.push_back('/'); break;
          case 'b': out.push_back('\b'); break;
          case 'f': out.push_back('\f'); break;
          case 'n': out.push_back('\n'); break;
          case 'r': out.push_back('\r'); break;
          case 't': out.push_back('\t'); break;
          default: out.push_back(esc); break;
        }
      } else {
        out.push_back(c);
      }
    }
    if (err) *err = "Unterminated JSON string";
    return false;
  }

  bool parseNumber(JsonValue& out, std::string* err) {
    const char* start = src_.c_str() + pos_;
    char* endPtr = nullptr;
    const double val = std::strtod(start, &endPtr);
    if (endPtr == start) {
      if (err) *err = "Invalid JSON number at byte " + std::to_string(pos_);
      return false;
    }
    out.type = JsonValue::Type::Number;
    out.numVal = val;
    pos_ = static_cast<size_t>(endPtr - src_.c_str());
    return true;
  }

  bool parseBool(JsonValue& out, std::string* err) {
    if (src_.compare(pos_, 4, "true") == 0) {
      out.type = JsonValue::Type::Bool;
      out.boolVal = true;
      pos_ += 4;
      return true;
    }
    if (src_.compare(pos_, 5, "false") == 0) {
      out.type = JsonValue::Type::Bool;
      out.boolVal = false;
      pos_ += 5;
      return true;
    }
    if (err) *err = "Invalid boolean literal at byte " + std::to_string(pos_);
    return false;
  }

  bool parseNull(JsonValue& out, std::string* err) {
    if (src_.compare(pos_, 4, "null") == 0) {
      out.type = JsonValue::Type::Null;
      pos_ += 4;
      return true;
    }
    if (err) *err = "Invalid null literal at byte " + std::to_string(pos_);
    return false;
  }
};

}  // namespace detail

class MapLoader {
 public:
  static bool loadFromFile(const std::string& filePath, DrydockMapData& out, std::string* err = nullptr) {
    std::ifstream ifs(filePath);
    if (!ifs.is_open()) {
      if (err) *err = "Failed to open map JSON file: " + filePath;
      return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return loadFromString(ss.str(), out, err);
  }

  static bool loadFromString(const std::string& jsonText, DrydockMapData& out, std::string* err = nullptr) {
    detail::JsonValue root;
    detail::JsonParser parser(jsonText);
    if (!parser.parse(root, err)) return false;
    if (root.type != detail::JsonValue::Type::Object) {
      if (err) *err = "Map JSON root must be an object";
      return false;
    }

    out = DrydockMapData{};
    if (auto* v = root.find("schemaVersion")) out.schemaVersion = v->asString();
    if (auto* v = root.find("mapId")) out.mapId = v->asString();
    if (auto* v = root.find("name")) out.name = v->asString();
    if (auto* v = root.find("theme")) out.theme = v->asString();
    if (auto* v = root.find("coordinateSystem")) out.coordinateSystem = v->asString();

    if (auto* b = root.find("bounds")) {
      if (auto* v = b->find("minX")) out.bounds.minX = v->asFloat();
      if (auto* v = b->find("maxX")) out.bounds.maxX = v->asFloat();
      if (auto* v = b->find("minY")) out.bounds.minY = v->asFloat();
      if (auto* v = b->find("maxY")) out.bounds.maxY = v->asFloat();
      if (auto* v = b->find("minZ")) out.bounds.minZ = v->asFloat();
      if (auto* v = b->find("maxZ")) out.bounds.maxZ = v->asFloat();
      if (auto* v = b->find("widthMeters")) out.bounds.widthMeters = v->asFloat();
      if (auto* v = b->find("lengthMeters")) out.bounds.lengthMeters = v->asFloat();
    }

    if (auto* m = root.find("metrics")) {
      if (auto* v = m->find("playerEyeHeight")) out.metrics.playerEyeHeight = v->asFloat();
      if (auto* v = m->find("playerRadius")) out.metrics.playerRadius = v->asFloat();
      if (auto* v = m->find("crouchCoverHeight")) out.metrics.crouchCoverHeight = v->asFloat();
      if (auto* v = m->find("fullCoverHeight")) out.metrics.fullCoverHeight = v->asFloat();
      if (auto* v = m->find("catwalkDeckHeight")) out.metrics.catwalkDeckHeight = v->asFloat();
      if (auto* v = m->find("trenchFloorDepth")) out.metrics.trenchFloorDepth = v->asFloat();
    }

    if (auto* l = root.find("lighting")) {
      if (auto* v = l->find("sunDirection")) out.lighting.sunDirection = normalize(v->asVec3());
      if (auto* v = l->find("sunColor")) out.lighting.sunColor = v->asVec3();
      if (auto* v = l->find("sunIntensity")) out.lighting.sunIntensity = v->asFloat();
      if (auto* v = l->find("skyHemisphereColor")) out.lighting.skyHemisphereColor = v->asVec3();
      if (auto* v = l->find("groundHemisphereColor")) out.lighting.groundHemisphereColor = v->asVec3();
      if (auto* v = l->find("ambientIntensity")) out.lighting.ambientIntensity = v->asFloat();
      if (auto* v = l->find("fogColor")) out.lighting.fogColor = v->asVec3();
      if (auto* v = l->find("fogDensity")) out.lighting.fogDensity = v->asFloat();
      if (auto* v = l->find("fogHeightFalloff")) out.lighting.fogHeightFalloff = v->asFloat();
    }

    // Parse PBR material catalog
    if (auto* mats = root.find("materials"); mats && mats->type == detail::JsonValue::Type::Array) {
      out.materials.reserve(mats->arrVal.size());
      for (const auto& item : mats->arrVal) {
        MaterialDef mat;
        if (auto* v = item.find("id")) mat.id = v->asString();
        if (auto* v = item.find("albedo")) mat.albedo = v->asVec3();
        if (auto* v = item.find("metallic")) mat.metallic = v->asFloat();
        if (auto* v = item.find("roughness")) mat.roughness = v->asFloat();
        if (auto* v = item.find("surfaceType")) mat.surfaceType = parseSurfaceType(v->asString());
        out.materialLookup[mat.id] = static_cast<int>(out.materials.size());
        out.materials.push_back(std::move(mat));
      }
    }

    auto resolveMaterial = [&](const std::string& matId) -> int {
      auto it = out.materialLookup.find(matId);
      return it == out.materialLookup.end() ? -1 : it->second;
    };

    auto registerCollider = [&](const std::string& id, const std::string& zone,
                                const std::string& matId, int matIdx, const std::string& shape,
                                const Vec3& pos, const Vec3& size, const Vec3& rotDeg) {
      ColliderVolume col;
      col.id = id;
      col.zone = zone;
      col.materialId = matId;
      col.surfaceType = (matIdx >= 0) ? out.materials[static_cast<size_t>(matIdx)].surfaceType : SurfaceType::Concrete;
      col.obb = OBB::fromBox(pos, size, rotDeg);
      col.aabb = col.obb.worldAABB();
      col.isRamp = (shape == "ramp");
      col.isLadder = (shape == "ladder");
      col.isFloorDeck = (id.rfind("deck_", 0) == 0 || id == "trench_floor_main");
      out.colliders.push_back(std::move(col));
    };

    // Parse static geometry + build material-sorted draw batches
    std::unordered_map<std::string, size_t> staticBatchLookup;
    if (auto* statics = root.find("staticGeometry"); statics && statics->type == detail::JsonValue::Type::Array) {
      out.staticGeometry.reserve(statics->arrVal.size());
      for (const auto& item : statics->arrVal) {
        StaticGeometryPiece piece;
        if (auto* v = item.find("id")) piece.id = v->asString();
        if (auto* v = item.find("zone")) piece.zone = v->asString();
        if (auto* v = item.find("shape")) piece.shape = v->asString("box");
        if (auto* v = item.find("position")) piece.position = v->asVec3();
        if (auto* v = item.find("size")) piece.size = v->asVec3({1.0f, 1.0f, 1.0f});
        if (auto* v = item.find("rotationDeg")) piece.rotationDeg = v->asVec3();
        if (auto* v = item.find("materialId")) piece.materialId = v->asString();
        if (auto* v = item.find("collidable")) piece.collidable = v->asBool(true);
        piece.materialIndex = resolveMaterial(piece.materialId);
        piece.modelMatrix = Mat4::trs(piece.position, piece.rotationDeg, piece.size);

        if (piece.collidable) {
          registerCollider(piece.id, piece.zone, piece.materialId, piece.materialIndex,
                           piece.shape, piece.position, piece.size, piece.rotationDeg);
        }

        auto bIt = staticBatchLookup.find(piece.materialId);
        if (bIt == staticBatchLookup.end()) {
          StaticMaterialBatch batch;
          batch.materialId = piece.materialId;
          batch.materialIndex = piece.materialIndex;
          batch.instanceMatrices.push_back(piece.modelMatrix);
          batch.pieceIds.push_back(piece.id);
          staticBatchLookup[piece.materialId] = out.staticBatches.size();
          out.staticBatches.push_back(std::move(batch));
        } else {
          out.staticBatches[bIt->second].instanceMatrices.push_back(piece.modelMatrix);
          out.staticBatches[bIt->second].pieceIds.push_back(piece.id);
        }
        out.staticGeometry.push_back(std::move(piece));
      }
    }

    // Parse instanced props into GPU instancing batches
    std::unordered_map<std::string, size_t> propBatchLookup;
    if (auto* props = root.find("instancedProps"); props && props->type == detail::JsonValue::Type::Array) {
      for (const auto& item : props->arrVal) {
        const std::string id = item.find("id") ? item.find("id")->asString() : "";
        const std::string propType = item.find("propType") ? item.find("propType")->asString() : "prop";
        const std::string zone = item.find("zone") ? item.find("zone")->asString() : "";
        const std::string matId = item.find("materialId") ? item.find("materialId")->asString() : "";
        const Vec3 pos = item.find("position") ? item.find("position")->asVec3() : Vec3{};
        const Vec3 sz = item.find("size") ? item.find("size")->asVec3({1.0f, 1.0f, 1.0f}) : Vec3{1.0f, 1.0f, 1.0f};
        const Vec3 rot = item.find("rotationDeg") ? item.find("rotationDeg")->asVec3() : Vec3{};
        const bool collidable = item.find("collidable") ? item.find("collidable")->asBool(true) : true;
        const int matIdx = resolveMaterial(matId);
        const Mat4 mtx = Mat4::trs(pos, rot, sz);

        if (collidable) {
          registerCollider(id, zone, matId, matIdx, "box", pos, sz, rot);
        }

        const std::string key = propType + "|" + matId;
        auto it = propBatchLookup.find(key);
        if (it == propBatchLookup.end()) {
          InstancedPropBatch batch;
          batch.propType = propType;
          batch.materialId = matId;
          batch.materialIndex = matIdx;
          batch.transforms.push_back(mtx);
          batch.ids.push_back(id);
          propBatchLookup[key] = out.instancedPropBatches.size();
          out.instancedPropBatches.push_back(std::move(batch));
        } else {
          out.instancedPropBatches[it->second].transforms.push_back(mtx);
          out.instancedPropBatches[it->second].ids.push_back(id);
        }
      }
    }

    // Parse non-collidable coastal vista geometry
    if (auto* vista = root.find("vistaGeometry"); vista && vista->type == detail::JsonValue::Type::Array) {
      out.vistaGeometry.reserve(vista->arrVal.size());
      for (const auto& item : vista->arrVal) {
        StaticGeometryPiece piece;
        if (auto* v = item.find("id")) piece.id = v->asString();
        if (auto* v = item.find("shape")) piece.shape = v->asString("box");
        if (auto* v = item.find("position")) piece.position = v->asVec3();
        if (auto* v = item.find("size")) piece.size = v->asVec3({1.0f, 1.0f, 1.0f});
        if (auto* v = item.find("rotationDeg")) piece.rotationDeg = v->asVec3();
        if (auto* v = item.find("materialId")) piece.materialId = v->asString();
        piece.collidable = false;
        piece.materialIndex = resolveMaterial(piece.materialId);
        piece.modelMatrix = Mat4::trs(piece.position, piece.rotationDeg, piece.size);
        out.vistaGeometry.push_back(std::move(piece));
      }
    }

    // Parse spawn points
    if (auto* spawns = root.find("spawns"); spawns && spawns->type == detail::JsonValue::Type::Array) {
      out.spawns.reserve(spawns->arrVal.size());
      for (const auto& item : spawns->arrVal) {
        SpawnPoint sp;
        if (auto* v = item.find("id")) sp.id = v->asString();
        if (auto* v = item.find("team")) sp.team = v->asInt();
        if (auto* v = item.find("zone")) sp.zone = v->asString();
        if (auto* v = item.find("position")) sp.position = v->asVec3();
        if (auto* v = item.find("yawDeg")) sp.yawDeg = v->asFloat();
        if (auto* v = item.find("protectedBy")) sp.protectedBy = v->asString();
        if (auto* ex = item.find("exits"); ex && ex->type == detail::JsonValue::Type::Array) {
          for (const auto& e : ex->arrVal) sp.exits.push_back(e.asString());
        }
        out.spawns.push_back(std::move(sp));
      }
    }

    // Parse nav graph and resolve link indices
    if (auto* navs = root.find("navNodes"); navs && navs->type == detail::JsonValue::Type::Array) {
      out.navNodes.reserve(navs->arrVal.size());
      for (const auto& item : navs->arrVal) {
        NavNode node;
        if (auto* v = item.find("id")) node.id = v->asString();
        if (auto* v = item.find("label")) node.label = v->asString();
        if (auto* v = item.find("position")) node.position = v->asVec3();
        if (auto* lk = item.find("links"); lk && lk->type == detail::JsonValue::Type::Array) {
          for (const auto& l : lk->arrVal) node.links.push_back(l.asString());
        }
        out.navLookup[node.id] = static_cast<int>(out.navNodes.size());
        out.navNodes.push_back(std::move(node));
      }
      for (auto& node : out.navNodes) {
        for (const auto& linkId : node.links) {
          auto it = out.navLookup.find(linkId);
          if (it != out.navLookup.end()) node.linkIndices.push_back(it->second);
        }
      }
    }

    return true;
  }
};

}  // namespace drydock7
