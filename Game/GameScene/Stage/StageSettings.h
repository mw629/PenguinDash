#pragma once
#include "GameObjectManager.h"
#include "LevelDataLoader.h"
#include "RenderObject.h"
#include "StageSpawnScript.h"
#include <Engine.h>
#include <Entity/Obstacle.h>
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

/// <summary>
/// アイテムごとのクールタイム設定（秒単位）
/// </summary>
struct ItemCoolDownSetting {
  static constexpr float kDefaultDuration = 10.0f;
  float duration = kDefaultDuration; // クールタイム（秒）
  float currentTimer = 0.0f; // 現在の残りクールタイム（秒、0以下で出現可能）
};

/// <summary>
/// ステージの無限スクロールと障害物の管理を行うクラス
/// 道路チャンクを手前に移動させ、画面外に出たチャンクを奥に再配置する
/// </summary>
class StageSettings {
private:
  static constexpr int kDefaultLaneCount = 3;
  static constexpr int kDefaultMinLaneIndex = -1;
  static constexpr int kDefaultMaxLaneIndex = 1;
  static constexpr float kDefaultLaneWidth = 2.0f;
  static constexpr float kDefaultOneLaneWidthMultiplier = 1.0f;
  static constexpr float kDefaultOneLaneObstacleIntervalMultiplier = 1.5f;
  static constexpr int kDefaultOneLaneTotalWaves = 10;
  static constexpr float kOneLaneWavePassZ = -1.0f;
  static constexpr float kDefaultBaseScrollSpeed = 0.2f;
  static constexpr float kDefaultMaxScrollSpeed = 1.0f;
  static constexpr float kDefaultScrollAcceleration = 0.0001f;
  static constexpr float kDefaultChunkLength = 10.0f;

  static constexpr float kBonusCooldownDuration = 5.0f;
  static constexpr float kBarrierCooldownDuration = 15.0f;
  static constexpr float kClearCooldownDuration = 20.0f;
  static constexpr float kCameraCooldownDuration = 30.0f;
  static constexpr float kCameraInitialCooldown = 10.0f;
  static constexpr float kBossCooldownDuration = 45.0f;
  static constexpr float kBossInitialCooldown = 20.0f;

  static constexpr float kDefaultWaterForwardExtension = 500.0f;
  static constexpr float kDefaultWaterBackwardExtension = 200.0f;
  static constexpr float kDefaultWaterWidthScale = 120.0f;
  static constexpr Vector4 kDefaultWaterColor = {0.15f, 0.55f, 0.85f, 0.9f};
  static constexpr float kPlaneRotationX = -1.5707963f;
  static constexpr float kHalfFactor = 0.5f;

  static constexpr float kDefaultBabySealSpinSpeed = 3.5f;
  static constexpr float kDefaultObstacleInterval = 7.0f;
  static constexpr float kDefaultBaseActionFrames = 30.0f;
  static constexpr float kDefaultMinGraceFrames = 5.0f;
  static constexpr float kDefaultMaxGraceFrames = 15.0f;
  static constexpr float kDefaultMinObstacleDistance = 6.0f;
  static constexpr float kDefaultMaxObstacleDistance = 45.0f;
  static constexpr float kDefaultNoSpawnChance = 0.05f;
  static constexpr int kDefaultMaxConsecutiveNoSpawn = 1;
  static constexpr float kDefaultItemSpawnChance = 0.15f;
  static constexpr float kDefaultCameraItemInterval = 500.0f;
  static constexpr float kLaneChangeHorizonZ = 45.0f;
  static constexpr float kResetSpawnLeadDistance = 3.0f;
  static constexpr float kMinEffectiveSpeed = 0.05f;
  static constexpr int kInitialObstacleTypeCount = 3;

  static constexpr float kDefaultClearObstacleSafeDistance = 15.0f;
  static constexpr float kDriftIceRespawnSafeDistance = 15.0f;
  static constexpr int kBabySealSpawnChancePercent = 15;
  static constexpr float kTwoPi = 6.283185f;
  static constexpr float kRoadChunkHeight = 50.0f;
  static constexpr float kRoadChunkDepthScale = 10.1f;
  static constexpr float kObstacleSpawnYLow = 2.5f;
  static constexpr float kObstacleSpawnYHigh = 4.6f;
  static constexpr float kObstacleSpawnYWall = 3.5f;
  static constexpr float kGuideFloorSpawnY = 2.0f;
  static constexpr float kItemSpawnY = 2.5f;
  static constexpr float kItemSpawnZOffset = -5.0f;
  static constexpr float kDefaultSpawnObstacleZ = 105.0f;
  static constexpr float kSpawnObstacleZ = kDefaultSpawnObstacleZ;

  static constexpr Vector4 kDefaultRoadColor = {1.0f, 1.0f, 1.0f, 1.0f};
  static constexpr Vector4 kDefaultDriftIceColor = {1.0f, 1.0f, 1.0f, 1.0f};
  static constexpr float kDefaultScale = 1.0f;
  static constexpr float kDefaultTimeScale = 1.0f;
  static constexpr float kAutoWaterTime = -1.0f;
  static constexpr float kMinDriftIceScale = 0.05f;
  static constexpr float kMinWaterWidthScale = 10.0f;
  static constexpr float kDriftIceClearanceMargin = 1.5f;
  static constexpr float kRoadSafeMargin = 1.0f;
  static constexpr float kMaxLocalWaveTilt = 0.22f;
  static constexpr float kMinSafeAboveWater = 0.40f;
  static constexpr float kSafeAboveWaterHeightRatio = 0.6f;

  // レーンの管理
  int laneCount_ = kDefaultLaneCount;
  int minLaneIndex_ = kDefaultMinLaneIndex;
  int maxLaneIndex_ = kDefaultMaxLaneIndex;
  float laneWidth_ = kDefaultLaneWidth; // 1レーンの床の幅（元の2.0fの2倍）
  float oneLaneWidthMultiplier_ =
      kDefaultOneLaneWidthMultiplier; // 1レーン時の追加倍率

  // スクロール速度
  float scrollSpeed_ = kDefaultBaseScrollSpeed;     // 現在のスクロール速度
  float baseScrollSpeed_ = kDefaultBaseScrollSpeed; // 初期スクロール速度
  float maxScrollSpeed_ = kDefaultMaxScrollSpeed;   // 最大スクロール速度
  float scrollAcceleration_ = kDefaultScrollAcceleration; // 毎フレームの加速量

  // 道路チャンク
  static constexpr int kBackwardChunks_ =
      20; // プレイヤーより手前（カメラ側・背後）のチャンク数（従来の6から20に拡張）
  static constexpr int kForwardChunks_ =
      16; // プレイヤーより奥（進行方向）のチャンク数（奥100m+からの出現に対応し160mに拡張）
  static constexpr int kChunkCount_ =
      kBackwardChunks_ + kForwardChunks_; // チャンクの総数 (34)
  float chunkLength_ =
      kDefaultChunkLength; // 1チャンクの奥行き（Z軸方向のサイズ）

public:
  struct ChunkRowInfo {
    int laneCount = kDefaultLaneCount;
    int minLaneIndex = kDefaultMinLaneIndex;
    int maxLaneIndex = kDefaultMaxLaneIndex;
    float effectiveLaneWidth = kDefaultLaneWidth;
  };

private:
  int targetLaneCount_ = kDefaultLaneCount;
  std::vector<ChunkRowInfo> chunkRowInfos_;

  std::vector<std::vector<std::shared_ptr<RenderObject>>> roadChunks_;
  std::vector<std::vector<Transform>> roadTransforms_;

  // サイドプレーン用
  std::shared_ptr<RenderObject> sidePlanes_[2];
  ModelData planeModelData_;
  float waterForwardExtension_ =
      kDefaultWaterForwardExtension; // 道路奥端からさらに奥への波の拡張距離（m）
  float waterBackwardExtension_ =
      kDefaultWaterBackwardExtension; // 道路手前端からさらに手前への波の拡張距離（m）
  float waterWidthScale_ =
      kDefaultWaterWidthScale; // 波の横幅スケール（片側、m）

  // 海に浮かべる流氷・アザラシ（Drift Ice / Baby Seal）
private:
  class IDriftIceBehavior;
  friend class StandardDriftIceBehavior;
  friend class BabySealDriftIceBehavior;

  struct DriftIce {
    static constexpr float kDefaultBaseY = 0.3f;
    static constexpr float kDefaultFloatingHeight = 0.25f;
    static constexpr float kDefaultBobbingSpeed = 1.0f;
    static constexpr float kDefaultBobbingAmount = 0.06f;
    static constexpr float kDefaultSpeedMultiplier = 1.0f;
    static constexpr float kDefaultRollPitchMultiplier = 1.0f;
    static constexpr float kDefaultTargetWidth = 1.5f;
    static constexpr float kDefaultTargetDepth = 1.5f;
    static constexpr float kDefaultTargetHeight = 1.0f;

    enum class Type { DriftIce, BabySeal };
    Type type = Type::DriftIce;
    const IDriftIceBehavior *behavior = nullptr;

    std::shared_ptr<RenderObject> renderObj;
    std::shared_ptr<Model> iceModel;
    std::shared_ptr<Model> sealModel;

    float posX = 0.0f;
    float posZ = 0.0f;
    float baseY = kDefaultBaseY;
    Vector3 scale = {1.0f, 1.0f, 1.0f};
    float floatingHeight = kDefaultFloatingHeight;
    float rotY = 0.0f;
    float rotSpeed = 0.0f;       // ゆっくりとした自転ドリフト (rad/s)
    float driftAmount = 0.0f;    // 潮流・波による横方向の揺らぎ振幅 (m)
    float driftSpeed = 0.0f;     // 横方向の揺らぎ周期速度 (rad/s)
    float driftPhase = 0.0f;     // 横方向の揺らぎ初期位相
    float driftVelocityX = 0.0f; // 斜め方向への緩やかな潮流移動速度 (m/s)
    float bobbingPhase = 0.0f;
    float bobbingSpeed = kDefaultBobbingSpeed;
    float bobbingAmount = kDefaultBobbingAmount;
    float speedMultiplier = kDefaultSpeedMultiplier;
    float rollPitchMultiplier = kDefaultRollPitchMultiplier;
  };

private:
  static constexpr float kGravityAcceleration = 9.8f;

  // アザラシ流氷サイズ・浮力
  static constexpr float kSealIceBaseWidth = 2.0f;
  static constexpr float kSealIceBaseDepth = 2.0f;
  static constexpr float kSealIceBaseHeight = 0.90f;
  static constexpr float kSealIceBaseFloat = 0.25f;

  // 通常流氷（小型・中型・大型）サイズ・浮力
  static constexpr int kIceSmallCategoryChance = 45;
  static constexpr int kIceMediumCategoryChance = 80;

  static constexpr float kIceSmallWidth = 1.2f;
  static constexpr float kIceSmallDepth = 1.2f;
  static constexpr float kIceSmallHeight = 0.60f;
  static constexpr float kIceSmallFloat = 0.20f;

  static constexpr float kIceMediumWidth = 2.2f;
  static constexpr float kIceMediumDepth = 2.2f;
  static constexpr float kIceMediumHeight = 0.90f;
  static constexpr float kIceMediumFloat = 0.25f;

  static constexpr float kIceLargeWidth = 3.5f;
  static constexpr float kIceLargeDepth = 3.5f;
  static constexpr float kIceLargeHeight = 1.20f;
  static constexpr float kIceLargeFloat = 0.30f;

  // 流氷ドリフト・ボビング定数
  static constexpr float kIceDriftBaseAmount = 0.2f;
  static constexpr float kIceDriftBaseSpeed = 0.3f;
  static constexpr float kIceRotSpeedBase = 0.04f;
  static constexpr float kIceBobbingBaseSpeed = 0.5f;
  static constexpr float kIceBobbingBaseAmount = 0.05f;
  static constexpr float kIceRollPitchBaseMultiplier = 0.012f;
  static constexpr float kIceSealSpinVariationBase = 0.85f;
  static constexpr float kDefaultDriftIceFlowSpeed =
      0.20f; // 停止時・潮流による流氷の基本流速 (m/frame)

  static constexpr int kDriftIceCount_ = 72;
  std::vector<DriftIce> driftIces_;
  bool driftIceEnabled_ = true;
  bool isDriftIceFlowingWhenStopped_ =
      true; // 道路が停止中（カウントダウン時等）も流氷を潮流で流すフラグ
  Vector4 driftIceColor_ = kDefaultDriftIceColor;
  float driftIceBobbingScale_ = kDefaultScale;
  float driftIceBobbingSpeedScale_ = kDefaultScale;
  float driftIceSizeScale_ = kDefaultScale;
  float driftIceThicknessScale_ = kDefaultScale; // size.y（縦の厚み）倍率
  float driftIceHeightOffset_ = 0.0f;
  float driftIceDistanceOffset_ = 0.0f;
  bool driftIceLighting_ = true;
  bool roadLighting_ = true;
  bool obstacleLighting_ = true;
  bool obstacleEnvironmentReflection_ = true; // 障害物の鏡面反射（環境反射）フラグ
  float obstacleEnvironmentCoefficient_ = 1.0f;
  bool waterLighting_ = true;
  float waterTime_ = 0.0f;
  ModelData driftIceModelData_;
  ModelData babySealModelData_;
  float babySealSpinSpeed_ =
      kDefaultBabySealSpinSpeed; // アザラシが水面をスピンする速度 (rad/s)

  // 外部JSON設定（背景物配置・Blender出力JSON・出現スクリプト）
  StageBackgroundLayoutData bgLayout_ = StageBackgroundLayoutData::CreateDefault();
  StageSpawnScriptData spawnScript_ = StageSpawnScriptData::CreateDefault();

  struct PlacedBgPropInstance {
    PlacedBackgroundObjectSpec spec;
    std::shared_ptr<RenderObject> renderObj;
    std::shared_ptr<Model> model;
    float currentZ = 0.0f;
    float currentRotY = 0.0f;
    float bobbingPhase = 0.0f;
  };
  std::vector<PlacedBgPropInstance> placedBgProps_;

  float currentRunDistance_ = 0.0f;
  std::string lastSpawnedWaveId_ = "(none)";
  std::string lastSpawnedWaveName_ = "未生成";
  size_t oneLaneScriptCursor_ = 0;
  float extraWaveSpacingDistance_ = 0.0f;

  float CalculateWaterHeight(float x, float z, float time) const;
  static const IDriftIceBehavior *ResolveDriftIceBehavior(DriftIce::Type type);
  void GenerateDriftIce(Matrix4x4 view = IdentityMatrix());
  void ClearDriftIce();
  void UpdateDriftIce(Matrix4x4 view, float currentScroll, float timeScale);
  void ResetDriftIce();
  void SetupSingleDriftIce(DriftIce &ice, bool spawnFarAway, int index);
  void RebuildPlacedBackgroundObjects(Matrix4x4 view = IdentityMatrix());
  void ClearPlacedBackgroundObjects();
  void UpdatePlacedBackgroundObjects(Matrix4x4 view, float currentScroll,
                                     float timeScale);
  void ResetPlacedBackgroundObjects();
  float GetSpawnYForObstacle(Obstacle::Type type) const;
  bool SpawnScriptedThreeLaneWave(float baseZ, int currentLaneCount,
                                  int currentMinLane, float currentLaneWidth,
                                  int bonusLane, Obstacle::Type itemType,
                                  const StageWavePattern *forcedWave = nullptr);

  static constexpr float kDefaultRoadChunkFallInitialSpeed = 2.0f;
  static constexpr float kDefaultRoadChunkFallGravity = 35.0f;
  static constexpr float kDefaultRoadChunkFallDelayPerMeter = 0.012f;
  static constexpr float kDefaultRoadChunkFallDespawnDrop = 60.0f;

  ModelData roadModelData_;
  Vector4 roadColor_ = kDefaultRoadColor;
  class GameObjectManager *manager_ = nullptr;
  std::vector<std::shared_ptr<RenderObject>> chunkPool_;

  struct FallingChunk {
    std::shared_ptr<RenderObject> renderObj;
    Transform transform;
    float initialY = 0.0f;
    float velocityY = 0.0f;
    float delayTimer = 0.0f;

    /// <summary>
    /// ObjectPool 返却時の状態リセット（HasResetMethod コンセプト対応）
    /// </summary>
    void Reset() {
      renderObj.reset();
      transform = {};
      initialY = 0.0f;
      velocityY = 0.0f;
      delayTimer = 0.0f;
    }
  };
  static constexpr size_t kInitialFallingChunkPoolSize = 32;
  Matcha::ObjectPool<FallingChunk> fallingChunkPool_{kInitialFallingChunkPoolSize};
  std::vector<FallingChunk *> fallingChunks_;

  void GenerateRoadChunks(Matrix4x4 view = IdentityMatrix());
  void RebuildChunkRow(int rowIndex, int newLaneCount, float newZ,
                       Matrix4x4 view = IdentityMatrix(),
                       bool fallRemovedLanes = false);
  void UpdateFallingChunks(Matrix4x4 view, float currentScroll, float dt);
  void ClearFallingChunks();

  // テクスチャ
  std::unique_ptr<Texture> texture_ = std::make_unique<Texture>();

  // 障害物管理
  static constexpr int kMaxObstacles_ =
      128; // 障害物の最大保持数（長距離化に伴い20から128に拡張）
  std::shared_ptr<Obstacle>
      obstacles_[kMaxObstacles_]; // 障害物インスタンス配列
  int nextObstacleIndex_ = 0;     // 次に使用する障害物のインデックス

  float obstacleInterval_ =
      kDefaultObstacleInterval; // 次回生成までの距離（動的計算値・さらに狭めた設定）
  float distanceSinceLastSpawn_ = 0.0f;           // 前回生成からの移動距離
  float spawnObstacleZ_ = kDefaultSpawnObstacleZ; // 障害物・アイテムの生成Z距離
  bool showSpawnGizmo_ = false; // スポーン地点の3Dギズモ描画フラグ

  float baseActionFrames_ =
      kDefaultBaseActionFrames; // 回避アクション所要フレーム数（ジャンプ・しゃがみ完了所要フレーム）
  float minGraceFrames_ =
      kDefaultMinGraceFrames; // 最小猶予フレーム数（着地・立ち上がり後最低5フレームの猶予を保証）
  float maxGraceFrames_ =
      kDefaultMaxGraceFrames; // 最大猶予フレーム数（5〜15フレームの適度な揺らぎ）
  float minObstacleDistance_ =
      kDefaultMinObstacleDistance; // 最小生成間隔（距離の下限・物理的接触防止）
  float maxObstacleDistance_ =
      kDefaultMaxObstacleDistance; // 最大生成間隔（高速時にもフレーム猶予を圧縮しない上限値）
  float oneLaneObstacleIntervalMultiplier_ =
      kDefaultOneLaneObstacleIntervalMultiplier; // 1レーン時の障害物出現間隔倍率（通常より広くする）
  int oneLaneTotalWaves_ =
      kDefaultOneLaneTotalWaves; // 1レーンモード終了までの規定ウェーブ数
  int oneLaneSpawnedWaves_ = 0;  // 現在の1レーンで生成済みのウェーブ数
  int oneLaneClearedWaves_ = 0;  // 現在の1レーンで通過・回避済みのウェーブ数
  bool isOneLaneWaveSessionActive_ = false; // 1レーンウェーブ集計中フラグ

  float noSpawnChance_ =
      kDefaultNoSpawnChance; // 障害物が出現しない空ウェーブの発生確率（密度を保つためさらに控えめに設定）
  int consecutiveNoSpawnCount_ = 0; // 連続して空ウェーブが発生した回数
  int maxConsecutiveNoSpawn_ =
      kDefaultMaxConsecutiveNoSpawn; // 連続空ウェーブの最大許容回数

  float cameraItemInterval_ =
      kDefaultCameraItemInterval; // カメラアイテムの生成間隔（旧・互換性用）
  float distanceSinceLastCameraItem_ =
      0.0f; // 前回カメラアイテム生成からの移動距離（旧・互換性用）

  // アイテムクールタイム管理（秒単位）
  std::map<Obstacle::Type, ItemCoolDownSetting> itemCoolDowns_;
  float itemSpawnChance_ =
      kDefaultItemSpawnChance; // アイテムが出現するウェーブの確率（15%）

  // ゲームオーバーフラグ
  bool isGameOver_ = false;

  // 生成の一時停止フラグ
  bool isSpawningPaused_ = false;

  // 変更フラグ
  bool isDirty_ = false;

  // 狭まる区間（レーン減少）の管理
  bool isNarrowingSection_ = false;
  float narrowingTimer_ = 0.0f;

  // 障害物をスポーンする
  void SpawnObstacles(float spawnZ);

  // 移動速度と猶予フレームから次回生成距離を計算する
  void CalculateNextObstacleInterval();

public:
  /// <summary>
  /// ステージおよび全障害物・アイテムモデルの初期化
  /// </summary>
  void Initialize(ModelData roadModelData, ModelData fallenTreeModelData,
                  ModelData iceArchwayModelData, ModelData iceWallModelData,
                  ModelData bonusModelData, ModelData iceBomModelData,
                  ModelData reflectingAttackModelData,
                  class GameObjectManager *manager);

  /// <summary>
  /// ステージモデル・障害物モデルの初期化（簡易版）
  /// </summary>
  void Initialize(ModelData roadModelData, ModelData fallenTreeModelData,
                  ModelData iceArchwayModelData, ModelData iceWallModelData,
                  ModelData bonusModelData, class GameObjectManager *manager);

  /// <summary>
  /// ステージモデル・障害物モデルの初期化（最小版）
  /// </summary>
  void Initialize(ModelData roadModelData, ModelData obstacleModelData,
                  ModelData bonusModelData, class GameObjectManager *manager);

  /// <summary>
  /// ステージの毎フレーム更新（道路スクロール、障害物スポーン、流氷アニメーション等）
  /// </summary>
  /// <param name="view">ビュー行列</param>
  /// <param name="timeScale">時間スケール</param>
  /// <param name="waterTime">海面アニメーション時間</param>
  void Update(Matrix4x4 view, float timeScale = kDefaultTimeScale,
              float waterTime = kAutoWaterTime);

  /// <summary>
  /// エディターモード時のステージ更新
  /// </summary>
  /// <param name="view">ビュー行列</param>
  /// <param name="waterTime">海面アニメーション時間</param>
  void EditorUpdate(Matrix4x4 view, float waterTime = kAutoWaterTime);

  /// <summary>
  /// ステージ内オブジェクト（道路、流氷、海面）の描画処理
  /// </summary>
  /// <param name="draw">描画マネージャ</param>
  void Draw(class Draw &draw);

  // ゲッター
  int GetTargetLaneCount() const { return targetLaneCount_; }
  int GetLaneCount() const { return GetLaneCountAtZ(0.0f); }
  int GetMinLaneIndex() const { return GetMinLaneIndexAtZ(0.0f); }
  int GetMaxLaneIndex() const { return GetMaxLaneIndexAtZ(0.0f); }
  float GetLaneWidth() const { return laneWidth_; }
  float GetEffectiveLaneWidth() const { return GetEffectiveLaneWidthAtZ(0.0f); }
  float GetOneLaneWidthMultiplier() const { return oneLaneWidthMultiplier_; }
  int GetChunkCount() const { return kChunkCount_; }
  int GetBackwardChunks() const { return kBackwardChunks_; }
  int GetForwardChunks() const { return kForwardChunks_; }
  float GetChunkLength() const { return chunkLength_; }

  // 任意Z座標におけるレーン情報の取得
  const ChunkRowInfo &GetChunkRowInfoAtZ(float z) const;
  int GetLaneCountAtZ(float z) const;
  int GetMinLaneIndexAtZ(float z) const;
  int GetMaxLaneIndexAtZ(float z) const;
  float GetEffectiveLaneWidthAtZ(float z) const;

  const Vector4 &GetRoadColor() const { return roadColor_; }
  void SetRoadColor(const Vector4 &color);

  /// <summary>
  /// レーン数の変更（奥から新しく出現する床から徐々に切り替え）
  /// </summary>
  /// <param name="count">目標レーン数</param>
  void SetLaneCount(int count);

  /// <summary>
  /// 全チャンクのレーン数を即時変更（リセット・初期化等）
  /// </summary>
  /// <param name="count">目標レーン数</param>
  /// <param name="view">ビュー行列</param>
  void SetLaneCountImmediate(int count, Matrix4x4 view = IdentityMatrix());

  /// <summary>
  /// 1レーンモード突入時にプレイヤー前方へ障害物を初期配置する
  /// （奥からの到達待ち時間を解消し、切り替え直後からテンポよく障害物を出現させる）
  /// </summary>
  void SetupOneLaneInitialObstacles();

  /// <summary>
  /// 1レーンモードのウェーブ集計セッションを終了する
  /// </summary>
  void EndOneLaneWaveSession();

  void SetLaneWidth(float width) {
    if (laneWidth_ == width)
      return;
    laneWidth_ = width;
    isDirty_ = true;
  }
  void SetOneLaneWidthMultiplier(float mult) {
    if (oneLaneWidthMultiplier_ == mult)
      return;
    oneLaneWidthMultiplier_ = mult;
    isDirty_ = true;
  }
  float GetScrollSpeed() const { return scrollSpeed_; }
  float GetBaseScrollSpeed() const { return baseScrollSpeed_; }
  float GetMaxScrollSpeed() const { return maxScrollSpeed_; }
  float GetObstacleInterval() const {
    return obstacleInterval_;
  } // 現在の生成間隔（距離）を取得

  // 設定
  void SetObstacleInterval(float interval) {
    obstacleInterval_ = interval;
  } // 生成間隔を設定

  float GetMinObstacleDistance() const {
    return minObstacleDistance_;
  } // 確実に避けられる最小生成間隔（距離）を取得
  void SetMinObstacleDistance(float dist) {
    minObstacleDistance_ = dist;
  } // 確実に避けられる最小生成間隔（距離）を設定

  float GetMaxObstacleDistance() const {
    return maxObstacleDistance_;
  } // 最大生成間隔（距離）を取得
  void SetMaxObstacleDistance(float dist) {
    maxObstacleDistance_ = dist;
  } // 最大生成間隔（距離）を設定

  float GetOneLaneObstacleIntervalMultiplier() const {
    return oneLaneObstacleIntervalMultiplier_;
  } // 1レーン時の障害物出現間隔倍率を取得
  void SetOneLaneObstacleIntervalMultiplier(float mult) {
    oneLaneObstacleIntervalMultiplier_ = (std::max)(0.5f, mult);
  } // 1レーン時の障害物出現間隔倍率を設定

  int GetOneLaneTotalWaves() const {
    return oneLaneTotalWaves_;
  } // 1レーン終了までの規定ウェーブ数を取得
  void SetOneLaneTotalWaves(int waves) {
    oneLaneTotalWaves_ = (std::max)(1, waves);
  } // 1レーン終了までの規定ウェーブ数を設定
  int GetOneLaneSpawnedWaves() const { return oneLaneSpawnedWaves_; }
  int GetOneLaneClearedWaves() const { return oneLaneClearedWaves_; }
  int GetOneLaneRemainingWaves() const {
    return (std::max)(0, oneLaneTotalWaves_ - oneLaneClearedWaves_);
  }
  bool IsOneLaneWavesCompleted() const {
    return isOneLaneWaveSessionActive_ &&
           oneLaneClearedWaves_ >= oneLaneTotalWaves_;
  }

  float GetBaseActionFrames() const {
    return baseActionFrames_;
  } // 回避アクション所要フレーム数を取得
  void SetBaseActionFrames(float frames) {
    baseActionFrames_ = frames;
  } // 回避アクション所要フレーム数を設定

  float GetMinGraceFrames() const {
    return minGraceFrames_;
  } // 最小猶予フレーム数を取得
  void SetMinGraceFrames(float frames) {
    minGraceFrames_ = frames;
  } // 最小猶予フレーム数を設定

  float GetMaxGraceFrames() const {
    return maxGraceFrames_;
  } // 最大猶予フレーム数を取得
  void SetMaxGraceFrames(float frames) {
    maxGraceFrames_ = frames;
  } // 最大猶予フレーム数を設定

  float GetNoSpawnChance() const {
    return noSpawnChance_;
  } // 空ウェーブ（障害物なし）の確率を取得
  void SetNoSpawnChance(float chance) {
    noSpawnChance_ = chance;
  } // 空ウェーブ（障害物なし）の確率を設定

  // スクロール速度の設定
  void SetBaseScrollSpeed(float speed) {
    baseScrollSpeed_ = speed;
    scrollSpeed_ = speed;
  }
  void SetMaxScrollSpeed(float speed) { maxScrollSpeed_ = speed; }
  void SetScrollAcceleration(float accel) { scrollAcceleration_ = accel; }
  float GetScrollAcceleration() const { return scrollAcceleration_; }
  bool GetIsGameOver() const { return isGameOver_; }

  // ゲームオーバー設定
  void SetGameOver(bool isGameOver) { isGameOver_ = isGameOver; }

  // 生成の一時停止設定
  void SetSpawningPaused(bool paused) { isSpawningPaused_ = paused; }
  bool GetIsSpawningPaused() const { return isSpawningPaused_; }

  // スポーン地点（Z距離）および3Dギズモ設定
  float GetSpawnObstacleZ() const { return spawnObstacleZ_; }
  void SetSpawnObstacleZ(float z) { spawnObstacleZ_ = z; }
  float GetDistanceSinceLastSpawn() const { return distanceSinceLastSpawn_; }
  bool GetShowSpawnGizmo() const { return showSpawnGizmo_; }
  void SetShowSpawnGizmo(bool show) { showSpawnGizmo_ = show; }

  // 狭まる区間の設定
  void SetNarrowingSection(bool isNarrowing) {
    isNarrowingSection_ = isNarrowing;
  }

  // 障害物リストへのアクセス（当たり判定用）
  Obstacle *GetObstacle(int index) { return obstacles_[index].get(); }
  int GetMaxObstacles() const { return kMaxObstacles_; }

  // アイテムクールタイム設定・取得（秒単位）
  float GetItemCoolDownDuration(Obstacle::Type type) const;
  void SetItemCoolDownDuration(Obstacle::Type type, float duration);
  float GetItemCoolDownTimer(Obstacle::Type type) const;
  void SetItemCoolDownTimer(Obstacle::Type type, float timer);
  bool IsItemCoolDownReady(Obstacle::Type type) const;

  float GetItemSpawnChance() const { return itemSpawnChance_; }
  void SetItemSpawnChance(float chance) { itemSpawnChance_ = chance; }

  /// <summary>
  /// 画面内の障害物を一掃消去（ゲーム開始・リスタート時用）
  /// </summary>
  /// <param name="safeDistance">プレイヤー手前で安全に残す距離</param>
  void ClearObstacles(float safeDistance = kDefaultClearObstacleSafeDistance);

  // 流氷（Drift Ice）の設定・取得
  bool GetDriftIceEnabled() const { return driftIceEnabled_; }
  void SetDriftIceEnabled(bool enabled);
  const Vector4 &GetDriftIceColor() const { return driftIceColor_; }
  void SetDriftIceColor(const Vector4 &color);
  float GetDriftIceBobbingScale() const { return driftIceBobbingScale_; }
  void SetDriftIceBobbingScale(float scale) { driftIceBobbingScale_ = scale; }
  float GetDriftIceBobbingSpeedScale() const {
    return driftIceBobbingSpeedScale_;
  }
  void SetDriftIceBobbingSpeedScale(float scale) {
    driftIceBobbingSpeedScale_ = scale;
  }
  float GetDriftIceSizeScale() const { return driftIceSizeScale_; }
  void SetDriftIceSizeScale(float scale);
  float GetDriftIceThicknessScale() const { return driftIceThicknessScale_; }
  void SetDriftIceThicknessScale(float scale);
  float GetDriftIceHeightOffset() const { return driftIceHeightOffset_; }
  void SetDriftIceHeightOffset(float offset) { driftIceHeightOffset_ = offset; }
  float GetDriftIceDistanceOffset() const { return driftIceDistanceOffset_; }
  void SetDriftIceDistanceOffset(float offset) {
    driftIceDistanceOffset_ = offset;
  }
  bool GetDriftIceLighting() const { return driftIceLighting_; }
  void SetDriftIceLighting(bool enabled);
  bool GetRoadLighting() const { return roadLighting_; }
  void SetRoadLighting(bool enabled);
  bool GetObstacleLighting() const { return obstacleLighting_; }
  void SetObstacleLighting(bool enabled);
  bool GetObstacleEnvironmentReflection() const { return obstacleEnvironmentReflection_; }
  void SetObstacleEnvironmentReflection(bool enabled);
  float GetObstacleEnvironmentCoefficient() const { return obstacleEnvironmentCoefficient_; }
  void SetObstacleEnvironmentCoefficient(float coeff);
  bool GetWaterLighting() const { return waterLighting_; }
  void SetWaterLighting(bool enabled);
  float GetBabySealSpinSpeed() const { return babySealSpinSpeed_; }
  void SetBabySealSpinSpeed(float speed);
  bool GetDriftIceFlowingWhenStopped() const {
    return isDriftIceFlowingWhenStopped_;
  }
  void SetDriftIceFlowingWhenStopped(bool flowing) {
    isDriftIceFlowingWhenStopped_ = flowing;
  }

  float GetWaterTime() const { return waterTime_; }
  void SetWaterTime(float time) { waterTime_ = time; }

  // 波（海面プレーン）の範囲設定・取得
  float GetWaterForwardExtension() const { return waterForwardExtension_; }
  void SetWaterForwardExtension(float ext);
  float GetWaterBackwardExtension() const { return waterBackwardExtension_; }
  void SetWaterBackwardExtension(float ext);
  float GetWaterWidthScale() const { return waterWidthScale_; }
  void SetWaterWidthScale(float scale);
  void UpdateSidePlanesTransform(Matrix4x4 view = IdentityMatrix());

  /// <summary>
  /// 外部背景レイアウトJSON（および参照されるBlender出力JSON）の再読み込み
  /// </summary>
  bool LoadBackgroundLayoutFromJson(
      const std::string &filePath =
          LevelDataLoader::kDefaultBackgroundLayoutPath);

  /// <summary>
  /// 外部障害物・敵出現スクリプトJSONの再読み込み
  /// </summary>
  bool LoadSpawnScriptFromJson(
      const std::string &filePath = StageSpawnScriptLoader::kDefaultFilePath);

  void SetCurrentRunDistance(float distance) { currentRunDistance_ = distance; }
  float GetCurrentRunDistance() const { return currentRunDistance_; }
  const StageSpawnScriptData &GetSpawnScript() const { return spawnScript_; }
  const StageBackgroundLayoutData &GetBackgroundLayout() const {
    return bgLayout_;
  }
  size_t GetPlacedBgPropCount() const { return placedBgProps_.size(); }

  /// <summary>
  /// ステージ状態（速度、スクロール、流氷、障害物）のリセット
  /// </summary>
  void Reset();

  /// <summary>
  /// ImGuiによるステージパラメータ調整UI
  /// </summary>
  void ImGui();
};
