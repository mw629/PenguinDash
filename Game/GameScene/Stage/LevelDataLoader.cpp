#include "LevelDataLoader.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

Vector2 ReadVec2(const nlohmann::json &j, const Vector2 &fallback) {
  if (j.is_array() && j.size() >= 2 && j[0].is_number() && j[1].is_number()) {
    return {j[0].get<float>(), j[1].get<float>()};
  }
  return fallback;
}

Vector3 ReadVec3(const nlohmann::json &j, const Vector3 &fallback) {
  if (j.is_array() && j.size() >= 3 && j[0].is_number() && j[1].is_number() &&
      j[2].is_number()) {
    return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()};
  }
  return fallback;
}

Vector4 ReadVec4(const nlohmann::json &j, const Vector4 &fallback) {
  if (j.is_array() && j.size() >= 4 && j[0].is_number() && j[1].is_number() &&
      j[2].is_number() && j[3].is_number()) {
    return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>(),
            j[3].get<float>()};
  }
  return fallback;
}

void ParseDriftIceCategory(const nlohmann::json &j,
                           DriftIceCategorySpec &spec) {
  if (!j.is_object()) {
    return;
  }
  if (j.contains("maxChance"))
    spec.maxChance = j["maxChance"].get<int>();
  if (j.contains("baseWidth"))
    spec.baseWidth = j["baseWidth"].get<float>();
  if (j.contains("widthRange"))
    spec.widthRange = j["widthRange"].get<float>();
  if (j.contains("baseDepth"))
    spec.baseDepth = j["baseDepth"].get<float>();
  if (j.contains("depthRange"))
    spec.depthRange = j["depthRange"].get<float>();
  if (j.contains("baseHeight"))
    spec.baseHeight = j["baseHeight"].get<float>();
  if (j.contains("heightRange"))
    spec.heightRange = j["heightRange"].get<float>();
  if (j.contains("baseFloat"))
    spec.baseFloat = j["baseFloat"].get<float>();
  if (j.contains("floatRange"))
    spec.floatRange = j["floatRange"].get<float>();
}

void ResolveModelDirAndFile(const std::string &fileNameOrPath,
                            std::string &outDir, std::string &outFile) {
  if (fileNameOrPath.empty()) {
    return;
  }

  std::string normalized = fileNameOrPath;
  std::replace(normalized.begin(), normalized.end(), '\\', '/');

  std::filesystem::path p(normalized);
  if (p.has_extension()) {
    if (p.has_parent_path()) {
      std::string parentStr = p.parent_path().generic_string();
      if (parentStr.rfind("Resources/", 0) == 0 ||
          parentStr.rfind("resources/", 0) == 0) {
        outDir = parentStr;
      } else {
        outDir = "Resources/Model/" + parentStr;
      }
    } else {
      std::string stem = p.stem().string();
      outDir = "Resources/Model/" + stem;
    }
    outFile = p.filename().string();
  } else {
    // 拡張子省略時: "DriftIce" -> "Resources/Model/DriftIce/DriftIce.obj"
    std::string stem = p.filename().string();
    if (p.has_parent_path()) {
      std::string parentStr = p.parent_path().generic_string();
      if (parentStr.rfind("Resources/", 0) == 0 ||
          parentStr.rfind("resources/", 0) == 0) {
        outDir = parentStr + "/" + stem;
      } else {
        outDir = "Resources/Model/" + parentStr + "/" + stem;
      }
    } else {
      outDir = "Resources/Model/" + stem;
    }
    outFile = stem + ".obj";
  }
}

void ParseBlenderObjectRecursive(
    const nlohmann::json &objJson, bool isBlenderCoords,
    const Vector3 &parentTranslate,
    std::vector<PlacedBackgroundObjectSpec> &outObjects) {
  if (!objJson.is_object()) {
    return;
  }

  std::string type = objJson.value("type", "MESH");
  Vector3 localTranslate = {0.0f, 0.0f, 0.0f};
  Vector3 localRotate = {0.0f, 0.0f, 0.0f};
  Vector3 localScale = {1.0f, 1.0f, 1.0f};

  if (objJson.contains("transform") && objJson["transform"].is_object()) {
    const auto &tr = objJson["transform"];
    Vector3 rawT = ReadVec3(tr.value("translation", nlohmann::json::array()),
                            {0.0f, 0.0f, 0.0f});
    Vector3 rawR = ReadVec3(tr.value("rotation", nlohmann::json::array()),
                            {0.0f, 0.0f, 0.0f});
    Vector3 rawS = ReadVec3(tr.value("scaling", nlohmann::json::array()),
                            {1.0f, 1.0f, 1.0f});

    // 代替キー名 (translate/rotate/scale) にも対応
    if (tr.contains("translate"))
      rawT = ReadVec3(tr["translate"], rawT);
    if (tr.contains("rotate"))
      rawR = ReadVec3(tr["rotate"], rawR);
    if (tr.contains("scale"))
      rawS = ReadVec3(tr["scale"], rawS);

    if (isBlenderCoords) {
      // Blender右手Z-up(度数法) -> DirectX左手Y-up(ラジアン)
      localTranslate = {rawT.x, rawT.z, rawT.y};
      localRotate = {-rawR.x * kDegToRad, -rawR.z * kDegToRad,
                     -rawR.y * kDegToRad};
      localScale = {rawS.x, rawS.z, rawS.y};
    } else {
      localTranslate = rawT;
      localRotate = rawR;
      localScale = rawS;
    }
  }

  Vector3 worldTranslate = {parentTranslate.x + localTranslate.x,
                            parentTranslate.y + localTranslate.y,
                            parentTranslate.z + localTranslate.z};

  bool isDisabled = objJson.value("disabled", false);
  if (!isDisabled && type == "MESH") {
    std::string fileName = objJson.value("file_name", "");
    if (!fileName.empty()) {
      PlacedBackgroundObjectSpec spec;
      spec.name = objJson.value("name", "BlenderProp");
      ResolveModelDirAndFile(fileName, spec.modelDir, spec.modelFile);
      spec.translate = worldTranslate;
      spec.rotate = localRotate;
      spec.scale = localScale;

      // ゲーム固有拡張プロパティ（Blenderカスタムプロパティ / matchaオブジェクト）
      if (objJson.contains("matcha") && objJson["matcha"].is_object()) {
        const auto &m = objJson["matcha"];
        if (m.contains("color"))
          spec.color = ReadVec4(m["color"], spec.color);
        if (m.contains("lighting"))
          spec.lighting = m["lighting"].get<bool>();
        if (m.contains("scrollWithStage"))
          spec.scrollWithStage = m["scrollWithStage"].get<bool>();
        if (m.contains("loopStartZ"))
          spec.loopStartZ = m["loopStartZ"].get<float>();
        if (m.contains("loopLength"))
          spec.loopLength = m["loopLength"].get<float>();
        if (m.contains("floatOnWater"))
          spec.floatOnWater = m["floatOnWater"].get<bool>();
        if (m.contains("waterHeightOffset"))
          spec.waterHeightOffset = m["waterHeightOffset"].get<float>();
        if (m.contains("bobbingAmplitude"))
          spec.bobbingAmplitude = m["bobbingAmplitude"].get<float>();
        if (m.contains("bobbingSpeed"))
          spec.bobbingSpeed = m["bobbingSpeed"].get<float>();
        if (m.contains("spinSpeed"))
          spec.spinSpeed = m["spinSpeed"].get<float>();
      }

      outObjects.push_back(std::move(spec));
    }
  }

  if (objJson.contains("children") && objJson["children"].is_array()) {
    for (const auto &child : objJson["children"]) {
      ParseBlenderObjectRecursive(child, isBlenderCoords, worldTranslate,
                                  outObjects);
    }
  }
}

} // namespace

StageBackgroundLayoutData StageBackgroundLayoutData::CreateDefault() {
  StageBackgroundLayoutData data;
  data.oceanWaves = {
      {{1.0f, 0.25f}, 0.60f, 20.0f, 1.2f},
      {{-0.35f, 0.93f}, 0.35f, 11.0f, 1.4f},
      {{0.80f, -0.60f}, 0.18f, 5.5f, 1.8f},
      {{-0.50f, -0.86f}, 0.08f, 2.2f, 2.4f},
  };
  data.iceCategories = {
      {45, 1.2f, 1.1f, 1.2f, 1.3f, 0.60f, 0.31f, 0.20f, 0.11f},
      {80, 2.2f, 1.7f, 2.2f, 2.1f, 0.90f, 0.41f, 0.25f, 0.16f},
      {100, 3.5f, 3.1f, 3.5f, 3.6f, 1.20f, 0.61f, 0.30f, 0.21f},
  };
  data.babySealSpec = {100, 2.0f, 1.2f, 2.0f, 1.4f, 0.90f, 0.41f, 0.25f, 0.15f};
  return data;
}

bool LevelDataLoader::LoadBackgroundLayout(
    const std::string &filePath, StageBackgroundLayoutData &outData) {
  outData = StageBackgroundLayoutData::CreateDefault();

  try {
    if (!std::filesystem::exists(filePath)) {
      return false;
    }

    std::ifstream ifs(filePath);
    if (!ifs.is_open()) {
      return false;
    }

    nlohmann::json root;
    ifs >> root;
    ifs.close();

    // 1. 道路・モデル設定
    if (root.contains("road") && root["road"].is_object()) {
      const auto &r = root["road"];
      if (r.contains("chunkLength"))
        outData.chunkLength = r["chunkLength"].get<float>();
      if (r.contains("chunkHeight"))
        outData.roadChunkHeight = r["chunkHeight"].get<float>();
      if (r.contains("chunkDepthScale"))
        outData.roadChunkDepthScale = r["chunkDepthScale"].get<float>();
      if (r.contains("roadTopY"))
        outData.roadTopY = r["roadTopY"].get<float>();
      if (r.contains("fallInitialSpeed"))
        outData.roadFallInitialSpeed = r["fallInitialSpeed"].get<float>();
      if (r.contains("fallGravity"))
        outData.roadFallGravity = r["fallGravity"].get<float>();
      if (r.contains("fallDelayPerMeter"))
        outData.roadFallDelayPerMeter = r["fallDelayPerMeter"].get<float>();
      if (r.contains("fallDespawnDrop"))
        outData.roadFallDespawnDrop = r["fallDespawnDrop"].get<float>();
      if (r.contains("texturePath"))
        outData.roadTexturePath = r["texturePath"].get<std::string>();
    }

    if (root.contains("assets") && root["assets"].is_object()) {
      const auto &a = root["assets"];
      if (a.contains("waterTexturePath"))
        outData.waterTexturePath = a["waterTexturePath"].get<std::string>();
      if (a.contains("planeModelDir"))
        outData.planeModelDir = a["planeModelDir"].get<std::string>();
      if (a.contains("planeModelFile"))
        outData.planeModelFile = a["planeModelFile"].get<std::string>();
      if (a.contains("driftIceModelDir"))
        outData.driftIceModelDir = a["driftIceModelDir"].get<std::string>();
      if (a.contains("driftIceModelFile"))
        outData.driftIceModelFile = a["driftIceModelFile"].get<std::string>();
      if (a.contains("babySealModelDir"))
        outData.babySealModelDir = a["babySealModelDir"].get<std::string>();
      if (a.contains("babySealModelFile"))
        outData.babySealModelFile = a["babySealModelFile"].get<std::string>();
    }

    // 2. 海面・波設定
    if (root.contains("ocean") && root["ocean"].is_object()) {
      const auto &o = root["ocean"];
      if (o.contains("waterColor"))
        outData.waterColor = ReadVec4(o["waterColor"], outData.waterColor);
      if (o.contains("waves") && o["waves"].is_array() && !o["waves"].empty()) {
        outData.oceanWaves.clear();
        for (const auto &wj : o["waves"]) {
          OceanWaveSpec wave;
          if (wj.contains("dir"))
            wave.dir = ReadVec2(wj["dir"], wave.dir);
          if (wj.contains("amplitude"))
            wave.amplitude = wj["amplitude"].get<float>();
          if (wj.contains("wavelength"))
            wave.wavelength = (std::max)(0.1f, wj["wavelength"].get<float>());
          if (wj.contains("speed"))
            wave.speed = wj["speed"].get<float>();
          outData.oceanWaves.push_back(wave);
        }
      }
    }

    // 3. 流氷・アザラシ生成設定
    if (root.contains("driftIceGenerator") &&
        root["driftIceGenerator"].is_object()) {
      const auto &d = root["driftIceGenerator"];
      if (d.contains("count"))
        outData.driftIceCount = (std::max)(0, d["count"].get<int>());
      if (d.contains("babySealChancePercent"))
        outData.babySealChancePercent =
            std::clamp(d["babySealChancePercent"].get<int>(), 0, 100);
      if (d.contains("flowSpeedWhenStopped"))
        outData.driftIceFlowSpeedWhenStopped =
            d["flowSpeedWhenStopped"].get<float>();
      if (d.contains("clearanceMargin"))
        outData.driftIceClearanceMargin = d["clearanceMargin"].get<float>();
      if (d.contains("roadSafeMargin"))
        outData.roadSafeMargin = d["roadSafeMargin"].get<float>();
      if (d.contains("outerSpreadRange"))
        outData.outerSpreadRange =
            (std::max)(1.0f, d["outerSpreadRange"].get<float>());
      if (d.contains("respawnSafeDistance"))
        outData.respawnSafeDistance = d["respawnSafeDistance"].get<float>();
      if (d.contains("driftBaseAmount"))
        outData.driftBaseAmount = d["driftBaseAmount"].get<float>();
      if (d.contains("driftRangeAmount"))
        outData.driftRangeAmount = d["driftRangeAmount"].get<float>();
      if (d.contains("driftBaseSpeed"))
        outData.driftBaseSpeed = d["driftBaseSpeed"].get<float>();
      if (d.contains("driftRangeSpeed"))
        outData.driftRangeSpeed = d["driftRangeSpeed"].get<float>();
      if (d.contains("driftVelocityXRange"))
        outData.driftVelocityXRange = d["driftVelocityXRange"].get<float>();
      if (d.contains("rotSpeedBase"))
        outData.rotSpeedBase = d["rotSpeedBase"].get<float>();
      if (d.contains("rotSpeedRange"))
        outData.rotSpeedRange = d["rotSpeedRange"].get<float>();
      if (d.contains("bobbingBaseSpeed"))
        outData.bobbingBaseSpeed = d["bobbingBaseSpeed"].get<float>();
      if (d.contains("bobbingRangeSpeed"))
        outData.bobbingRangeSpeed = d["bobbingRangeSpeed"].get<float>();
      if (d.contains("bobbingBaseAmount"))
        outData.bobbingBaseAmount = d["bobbingBaseAmount"].get<float>();
      if (d.contains("bobbingRangeAmount"))
        outData.bobbingRangeAmount = d["bobbingRangeAmount"].get<float>();
      if (d.contains("rollPitchBaseMultiplier"))
        outData.rollPitchBaseMultiplier =
            d["rollPitchBaseMultiplier"].get<float>();
      if (d.contains("rollPitchRangeMultiplier"))
        outData.rollPitchRangeMultiplier =
            d["rollPitchRangeMultiplier"].get<float>();
      if (d.contains("sealSpinVariationBase"))
        outData.sealSpinVariationBase =
            d["sealSpinVariationBase"].get<float>();
      if (d.contains("sealSpinVariationRange"))
        outData.sealSpinVariationRange =
            d["sealSpinVariationRange"].get<float>();
      if (d.contains("maxLocalWaveTilt"))
        outData.maxLocalWaveTilt = d["maxLocalWaveTilt"].get<float>();
      if (d.contains("minSafeAboveWater"))
        outData.minSafeAboveWater = d["minSafeAboveWater"].get<float>();
      if (d.contains("safeAboveWaterHeightRatio"))
        outData.safeAboveWaterHeightRatio =
            d["safeAboveWaterHeightRatio"].get<float>();

      if (d.contains("sizeCategories") && d["sizeCategories"].is_array() &&
          !d["sizeCategories"].empty()) {
        outData.iceCategories.clear();
        for (const auto &cj : d["sizeCategories"]) {
          DriftIceCategorySpec spec;
          ParseDriftIceCategory(cj, spec);
          outData.iceCategories.push_back(spec);
        }
      }
      if (d.contains("babySealSpec") && d["babySealSpec"].is_object()) {
        ParseDriftIceCategory(d["babySealSpec"], outData.babySealSpec);
      }
    }

    // 4. 直接配置された背景オブジェクト
    outData.placedObjects.clear();
    if (root.contains("placedObjects") && root["placedObjects"].is_array()) {
      for (const auto &pj : root["placedObjects"]) {
        if (!pj.is_object())
          continue;
        PlacedBackgroundObjectSpec spec;
        spec.name = pj.value("name", "BgProp");
        if (pj.contains("file_name")) {
          ResolveModelDirAndFile(pj["file_name"].get<std::string>(),
                                 spec.modelDir, spec.modelFile);
        }
        if (pj.contains("modelDir"))
          spec.modelDir = pj["modelDir"].get<std::string>();
        if (pj.contains("modelFile"))
          spec.modelFile = pj["modelFile"].get<std::string>();
        if (pj.contains("translate"))
          spec.translate = ReadVec3(pj["translate"], spec.translate);
        if (pj.contains("rotate"))
          spec.rotate = ReadVec3(pj["rotate"], spec.rotate);
        if (pj.contains("scale"))
          spec.scale = ReadVec3(pj["scale"], spec.scale);
        if (pj.contains("color"))
          spec.color = ReadVec4(pj["color"], spec.color);
        if (pj.contains("lighting"))
          spec.lighting = pj["lighting"].get<bool>();
        if (pj.contains("scrollWithStage"))
          spec.scrollWithStage = pj["scrollWithStage"].get<bool>();
        if (pj.contains("loopStartZ"))
          spec.loopStartZ = pj["loopStartZ"].get<float>();
        if (pj.contains("loopLength"))
          spec.loopLength = (std::max)(10.0f, pj["loopLength"].get<float>());
        if (pj.contains("floatOnWater"))
          spec.floatOnWater = pj["floatOnWater"].get<bool>();
        if (pj.contains("waterHeightOffset"))
          spec.waterHeightOffset = pj["waterHeightOffset"].get<float>();
        if (pj.contains("bobbingAmplitude"))
          spec.bobbingAmplitude = pj["bobbingAmplitude"].get<float>();
        if (pj.contains("bobbingSpeed"))
          spec.bobbingSpeed = pj["bobbingSpeed"].get<float>();
        if (pj.contains("spinSpeed"))
          spec.spinSpeed = pj["spinSpeed"].get<float>();
        outData.placedObjects.push_back(std::move(spec));
      }
    }

    // 5. Blender出力レベルJSONの読み込み
    outData.blenderSceneFiles.clear();
    if (root.contains("blenderSceneFiles") &&
        root["blenderSceneFiles"].is_array()) {
      for (const auto &fj : root["blenderSceneFiles"]) {
        if (fj.is_string()) {
          std::string blenderPath = fj.get<std::string>();
          outData.blenderSceneFiles.push_back(blenderPath);
          LoadBlenderLevelJson(blenderPath, outData.placedObjects);
        }
      }
    }

    return true;
  } catch (const std::exception &) {
    return false;
  }
}

bool LevelDataLoader::LoadBlenderLevelJson(
    const std::string &filePath,
    std::vector<PlacedBackgroundObjectSpec> &outObjects) {
  try {
    if (!std::filesystem::exists(filePath)) {
      return false;
    }

    std::ifstream ifs(filePath);
    if (!ifs.is_open()) {
      return false;
    }

    nlohmann::json root;
    ifs >> root;
    ifs.close();

    if (!root.contains("objects") || !root["objects"].is_array()) {
      return false;
    }

    std::string coordSys = root.value("coordinateSystem", "blender");
    bool isBlenderCoords = (coordSys != "directx");

    for (const auto &objJson : root["objects"]) {
      ParseBlenderObjectRecursive(objJson, isBlenderCoords, {0.0f, 0.0f, 0.0f},
                                  outObjects);
    }

    return true;
  } catch (const std::exception &) {
    return false;
  }
}
