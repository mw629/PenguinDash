#pragma once
#include <Core/VariableTypes.h>
#include <string>
#include <vector>

/// <summary>
/// 海洋波（水面の揺らぎ）パラメータ定義
/// </summary>
struct OceanWaveSpec {
  Vector2 dir = {1.0f, 0.25f};
  float amplitude = 0.60f;
  float wavelength = 20.0f;
  float speed = 1.2f;
};

/// <summary>
/// 流氷・アザラシのサイズ・浮力カテゴリ定義
/// </summary>
struct DriftIceCategorySpec {
  int maxChance = 100;
  float baseWidth = 1.2f;
  float widthRange = 1.1f;
  float baseDepth = 1.2f;
  float depthRange = 1.3f;
  float baseHeight = 0.60f;
  float heightRange = 0.31f;
  float baseFloat = 0.20f;
  float floatRange = 0.11f;
};

/// <summary>
/// 外部JSON / Blender出力JSONから配置される背景オブジェクト定義
/// </summary>
struct PlacedBackgroundObjectSpec {
  std::string name = "BgProp";
  std::string modelDir = "Resources/Model/DriftIce";
  std::string modelFile = "DriftIce.obj";
  Vector3 translate = {0.0f, 0.0f, 0.0f};
  Vector3 rotate = {0.0f, 0.0f, 0.0f};
  Vector3 scale = {1.0f, 1.0f, 1.0f};
  Vector4 color = {1.0f, 1.0f, 1.0f, 1.0f};
  bool lighting = true;
  bool scrollWithStage = true;
  float loopStartZ = -210.0f;
  float loopLength = 370.0f;
  bool floatOnWater = true;
  float waterHeightOffset = 0.25f;
  float bobbingAmplitude = 0.08f;
  float bobbingSpeed = 0.9f;
  float spinSpeed = 0.0f;
};

/// <summary>
/// ステージ背景物配置・海面・流氷ジェネレータの外部データ構造
/// </summary>
struct StageBackgroundLayoutData {
  // 道路・モデルリソース設定
  float chunkLength = 10.0f;
  float roadChunkHeight = 50.0f;
  float roadChunkDepthScale = 10.1f;
  float roadTopY = 2.0f;
  float roadFallInitialSpeed = 2.0f;
  float roadFallGravity = 35.0f;
  float roadFallDelayPerMeter = 0.012f;
  float roadFallDespawnDrop = 60.0f;

  std::string roadTexturePath = "Resources/Model/Ground/Ground.png";
  std::string waterTexturePath = "Resources/Texture/white64x64.png";
  std::string planeModelDir = "Resources/Model/obj";
  std::string planeModelFile = "ocean_plane.obj";
  std::string driftIceModelDir = "Resources/Model/DriftIce";
  std::string driftIceModelFile = "DriftIce.obj";
  std::string babySealModelDir = "Resources/Model/BabySeal";
  std::string babySealModelFile = "BabySeal.obj";

  // 海面・波設定
  Vector4 waterColor = {0.15f, 0.55f, 0.85f, 0.9f};
  std::vector<OceanWaveSpec> oceanWaves;

  // プロシージャル流氷・アザラシ生成設定
  int driftIceCount = 72;
  int babySealChancePercent = 15;
  float driftIceFlowSpeedWhenStopped = 0.20f;
  float driftIceClearanceMargin = 1.5f;
  float roadSafeMargin = 1.0f;
  float outerSpreadRange = 30.0f;
  float respawnSafeDistance = 15.0f;
  float driftBaseAmount = 0.2f;
  float driftRangeAmount = 0.6f;
  float driftBaseSpeed = 0.3f;
  float driftRangeSpeed = 0.6f;
  float driftVelocityXRange = 0.12f;
  float rotSpeedBase = 0.04f;
  float rotSpeedRange = 0.12f;
  float bobbingBaseSpeed = 0.5f;
  float bobbingRangeSpeed = 0.8f;
  float bobbingBaseAmount = 0.05f;
  float bobbingRangeAmount = 0.07f;
  float rollPitchBaseMultiplier = 0.012f;
  float rollPitchRangeMultiplier = 0.018f;
  float sealSpinVariationBase = 0.85f;
  float sealSpinVariationRange = 0.31f;
  float maxLocalWaveTilt = 0.22f;
  float minSafeAboveWater = 0.40f;
  float safeAboveWaterHeightRatio = 0.6f;

  std::vector<DriftIceCategorySpec> iceCategories;
  DriftIceCategorySpec babySealSpec;

  // 参照するBlender出力JSONファイル一覧
  std::vector<std::string> blenderSceneFiles;

  // 配置済み背景オブジェクト（StageBackgroundLayout.json + Blender JSON合算）
  std::vector<PlacedBackgroundObjectSpec> placedObjects;

  /// <summary>
  /// デフォルト値で初期化
  /// </summary>
  static StageBackgroundLayoutData CreateDefault();
};

/// <summary>
/// 背景レイアウトJSONおよびBlender出力レベルJSONの読み込みユーティリティ
/// </summary>
class LevelDataLoader {
public:
  static constexpr const char *kDefaultBackgroundLayoutPath =
      "Resources/Json/GameScene/StageBackgroundLayout.json";

  /// <summary>
  /// ステージ背景レイアウトJSON（および参照されるBlender出力JSON）を読み込む
  /// </summary>
  static bool LoadBackgroundLayout(const std::string &filePath,
                                   StageBackgroundLayoutData &outData);

  /// <summary>
  /// Blenderレベルエディタ出力形式のJSONを読み込み、配置オブジェクト配列へ追加する
  /// (右手Z-up・度数法からDirectX左手Y-up・ラジアンへ自動変換)
  /// </summary>
  static bool
  LoadBlenderLevelJson(const std::string &filePath,
                       std::vector<PlacedBackgroundObjectSpec> &outObjects);
};
