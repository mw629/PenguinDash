#pragma once
#include <Entity/Obstacle.h>
#include <map>
#include <string>
#include <vector>

/// <summary>
/// ステージ出現スクリプトのセル種別
/// </summary>
enum class SpawnCellType {
  None = 0,
  Low,
  High,
  Wall,
  Bonus,
  Random,         // None / Low / High / Wall のランダム
  RandomObstacle, // Low / High / Wall のランダム
};

/// <summary>
/// 3レーンウェーブ内の1行（同時配置セット）
/// </summary>
struct StageWaveRow {
  float zOffset = 0.0f;       // 固定Zオフセット (m)
  float intervalSteps = 0.0f; // 現在スポーン間隔の倍数オフセット
  std::vector<SpawnCellType> lanes;
};

/// <summary>
/// 3レーン用の外部スクリプト出現ウェーブ定義
/// </summary>
struct StageWavePattern {
  std::string id = "wave_default";
  std::string name = "デフォルトウェーブ";
  float weight = 1.0f;
  float minDistance = 0.0f; // 解放距離 (m)
  float maxDistance = 0.0f; // 上限距離 (0以下は無制限)
  bool allowMirror = true;  // 左右反転バリエーションを許可
  std::vector<StageWaveRow> rows;
};

/// <summary>
/// 1レーンモード用の外部スクリプト出現エントリ
/// </summary>
struct OneLaneScriptEntry {
  SpawnCellType type = SpawnCellType::Low;
  float spacingScale = 1.0f;
};

/// <summary>
/// ステージ障害物・アイテム・敵の出現スクリプト全体データ
/// </summary>
struct StageSpawnScriptData {
  bool useScriptedWaves = true;
  float scriptedWaveChance = 0.85f;

  // スポーン座標・共通ルール
  float spawnYLow = 2.5f;
  float spawnYHigh = 4.6f;
  float spawnYWall = 3.5f;
  float spawnYGuideFloor = 2.0f;
  float spawnYItem = 2.5f;
  float itemSpawnZOffset = -5.0f;
  int maxConsecutiveNoSpawn = 1;
  float laneChangeHorizonZ = 45.0f;
  float clearObstacleSafeDistance = 15.0f;
  float resetSpawnLeadDistance = 3.0f;

  // 1レーン設定
  int oneLaneBonusChancePercent = 25;
  float oneLaneSafeLeadMinDistance = 25.0f;

  // アイテム開始時クールタイム猶予（秒）
  std::map<Obstacle::Type, float> itemInitialCooldowns;

  // 外部スクリプト配列
  std::vector<StageWavePattern> threeLaneWaves;
  std::vector<OneLaneScriptEntry> oneLaneSequence;

  static StageSpawnScriptData CreateDefault();
  static SpawnCellType ParseCellType(const std::string &str);
  static const char *CellTypeToString(SpawnCellType type);
};

/// <summary>
/// ステージ出現スクリプトJSONのローダー
/// </summary>
class StageSpawnScriptLoader {
public:
  static constexpr const char *kDefaultFilePath =
      "Resources/Json/GameScene/StageSpawnScript.json";

  static bool LoadFromJson(const std::string &filePath,
                           StageSpawnScriptData &outData);
};
