#include "StageSpawnScript.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace {
std::string ToLower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return s;
}
} // namespace

SpawnCellType StageSpawnScriptData::ParseCellType(const std::string &str) {
  std::string lower = ToLower(str);
  if (lower == "low" || lower == "jump" || lower == "tree" || lower == "l") {
    return SpawnCellType::Low;
  }
  if (lower == "high" || lower == "slide" || lower == "roll" ||
      lower == "arch" || lower == "h") {
    return SpawnCellType::High;
  }
  if (lower == "wall" || lower == "icewall" || lower == "w") {
    return SpawnCellType::Wall;
  }
  if (lower == "bonus" || lower == "snowman" || lower == "b") {
    return SpawnCellType::Bonus;
  }
  if (lower == "random" || lower == "rand" || lower == "?") {
    return SpawnCellType::Random;
  }
  if (lower == "randomobstacle" || lower == "random_obstacle" ||
      lower == "anyobstacle" || lower == "*") {
    return SpawnCellType::RandomObstacle;
  }
  return SpawnCellType::None;
}

const char *StageSpawnScriptData::CellTypeToString(SpawnCellType type) {
  switch (type) {
  case SpawnCellType::None:
    return "None";
  case SpawnCellType::Low:
    return "Low";
  case SpawnCellType::High:
    return "High";
  case SpawnCellType::Wall:
    return "Wall";
  case SpawnCellType::Bonus:
    return "Bonus";
  case SpawnCellType::Random:
    return "Random";
  case SpawnCellType::RandomObstacle:
    return "RandomObstacle";
  default:
    return "None";
  }
}

StageSpawnScriptData StageSpawnScriptData::CreateDefault() {
  StageSpawnScriptData data;
  data.itemInitialCooldowns[Obstacle::Type::Bonus] = 0.0f;
  data.itemInitialCooldowns[Obstacle::Type::BarrierItem] = 0.0f;
  data.itemInitialCooldowns[Obstacle::Type::ClearItem] = 0.0f;
  data.itemInitialCooldowns[Obstacle::Type::CameraItem] = 10.0f;
  data.itemInitialCooldowns[Obstacle::Type::BossItem] = 20.0f;

  data.oneLaneSequence = {
      {SpawnCellType::Low, 1.0f},
      {SpawnCellType::High, 1.0f},
      {SpawnCellType::Bonus, 1.0f},
      {SpawnCellType::Low, 1.0f},
      {SpawnCellType::High, 1.0f},
  };

  data.threeLaneWaves = {
      {"intro_center_low",
       "中央ジャンプ入門",
       1.5f,
       0.0f,
       0.0f,
       false,
       {{0.0f, 0.0f,
         {SpawnCellType::None, SpawnCellType::Low, SpawnCellType::None}}}},
      {"intro_center_high",
       "中央スライド入門",
       1.5f,
       0.0f,
       0.0f,
       false,
       {{0.0f, 0.0f,
         {SpawnCellType::None, SpawnCellType::High, SpawnCellType::None}}}},
      {"side_wall_gap",
       "氷壁2レーン封鎖",
       1.2f,
       0.0f,
       0.0f,
       true,
       {{0.0f, 0.0f,
         {SpawnCellType::Wall, SpawnCellType::Wall, SpawnCellType::None}}}},
  };
  return data;
}

bool StageSpawnScriptLoader::LoadFromJson(const std::string &filePath,
                                          StageSpawnScriptData &outData) {
  outData = StageSpawnScriptData::CreateDefault();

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

    if (root.contains("useScriptedWaves")) {
      outData.useScriptedWaves = root["useScriptedWaves"].get<bool>();
    }
    if (root.contains("scriptedWaveChance")) {
      outData.scriptedWaveChance =
          std::clamp(root["scriptedWaveChance"].get<float>(), 0.0f, 1.0f);
    }

    if (root.contains("spawnRules") && root["spawnRules"].is_object()) {
      const auto &r = root["spawnRules"];
      if (r.contains("spawnY") && r["spawnY"].is_object()) {
        const auto &sy = r["spawnY"];
        if (sy.contains("low"))
          outData.spawnYLow = sy["low"].get<float>();
        if (sy.contains("high"))
          outData.spawnYHigh = sy["high"].get<float>();
        if (sy.contains("wall"))
          outData.spawnYWall = sy["wall"].get<float>();
        if (sy.contains("guideFloor"))
          outData.spawnYGuideFloor = sy["guideFloor"].get<float>();
        if (sy.contains("item"))
          outData.spawnYItem = sy["item"].get<float>();
      }
      if (r.contains("itemSpawnZOffset"))
        outData.itemSpawnZOffset = r["itemSpawnZOffset"].get<float>();
      if (r.contains("maxConsecutiveNoSpawn"))
        outData.maxConsecutiveNoSpawn =
            (std::max)(0, r["maxConsecutiveNoSpawn"].get<int>());
      if (r.contains("laneChangeHorizonZ"))
        outData.laneChangeHorizonZ = r["laneChangeHorizonZ"].get<float>();
      if (r.contains("clearObstacleSafeDistance"))
        outData.clearObstacleSafeDistance =
            r["clearObstacleSafeDistance"].get<float>();
      if (r.contains("resetSpawnLeadDistance"))
        outData.resetSpawnLeadDistance =
            r["resetSpawnLeadDistance"].get<float>();
      if (r.contains("oneLaneBonusChancePercent"))
        outData.oneLaneBonusChancePercent =
            std::clamp(r["oneLaneBonusChancePercent"].get<int>(), 0, 100);
      if (r.contains("oneLaneSafeLeadMinDistance"))
        outData.oneLaneSafeLeadMinDistance =
            r["oneLaneSafeLeadMinDistance"].get<float>();

      if (r.contains("itemInitialCooldowns") &&
          r["itemInitialCooldowns"].is_object()) {
        const auto &ic = r["itemInitialCooldowns"];
        if (ic.contains("bonus"))
          outData.itemInitialCooldowns[Obstacle::Type::Bonus] =
              ic["bonus"].get<float>();
        if (ic.contains("barrier"))
          outData.itemInitialCooldowns[Obstacle::Type::BarrierItem] =
              ic["barrier"].get<float>();
        if (ic.contains("clear"))
          outData.itemInitialCooldowns[Obstacle::Type::ClearItem] =
              ic["clear"].get<float>();
        if (ic.contains("camera"))
          outData.itemInitialCooldowns[Obstacle::Type::CameraItem] =
              ic["camera"].get<float>();
        if (ic.contains("boss"))
          outData.itemInitialCooldowns[Obstacle::Type::BossItem] =
              ic["boss"].get<float>();
      }
    }

    if (root.contains("threeLaneWaves") && root["threeLaneWaves"].is_array() &&
        !root["threeLaneWaves"].empty()) {
      outData.threeLaneWaves.clear();
      for (const auto &wj : root["threeLaneWaves"]) {
        if (!wj.is_object())
          continue;
        StageWavePattern wave;
        wave.id = wj.value("id", "wave");
        wave.name = wj.value("name", wave.id);
        wave.weight = (std::max)(0.01f, wj.value("weight", 1.0f));
        wave.minDistance = wj.value("minDistance", 0.0f);
        wave.maxDistance = wj.value("maxDistance", 0.0f);
        wave.allowMirror = wj.value("allowMirror", true);

        if (wj.contains("rows") && wj["rows"].is_array()) {
          for (const auto &rj : wj["rows"]) {
            if (!rj.is_object())
              continue;
            StageWaveRow row;
            row.zOffset = rj.value("zOffset", 0.0f);
            row.intervalSteps = rj.value("intervalSteps", 0.0f);
            if (rj.contains("lanes") && rj["lanes"].is_array()) {
              for (const auto &lj : rj["lanes"]) {
                if (lj.is_string()) {
                  row.lanes.push_back(
                      StageSpawnScriptData::ParseCellType(lj.get<std::string>()));
                }
              }
            }
            if (!row.lanes.empty()) {
              wave.rows.push_back(std::move(row));
            }
          }
        }
        if (!wave.rows.empty()) {
          outData.threeLaneWaves.push_back(std::move(wave));
        }
      }
    }

    if (root.contains("oneLaneSequence") &&
        root["oneLaneSequence"].is_array() &&
        !root["oneLaneSequence"].empty()) {
      outData.oneLaneSequence.clear();
      for (const auto &ej : root["oneLaneSequence"]) {
        OneLaneScriptEntry entry;
        if (ej.is_string()) {
          entry.type =
              StageSpawnScriptData::ParseCellType(ej.get<std::string>());
        } else if (ej.is_object()) {
          entry.type = StageSpawnScriptData::ParseCellType(
              ej.value("type", std::string("Low")));
          entry.spacingScale =
              (std::max)(0.5f, ej.value("spacingScale", 1.0f));
        }
        outData.oneLaneSequence.push_back(entry);
      }
    }

    return true;
  } catch (const std::exception &) {
    return false;
  }
}
