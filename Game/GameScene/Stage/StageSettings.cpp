#include "StageSettings.h"
#include "AssetManager.h"
#include "Core/LogHandler.h"
#include "PSO/PipelineState.h"
#include "Graphics/Render/Draw.h"
#include "Graphics/Render/LineRenderer.h"
#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <format>
#include <imgui.h>


void StageSettings::Initialize(
    ModelData roadModelData, ModelData fallenTreeModelData,
    ModelData iceArchwayModelData, ModelData iceWallModelData,
    ModelData bonusModelData, ModelData iceBomModelData,
    ModelData reflectingAttackModelData, class GameObjectManager *manager) {
  // 乱数の初期化
  std::srand(static_cast<unsigned int>(std::time(nullptr)));

  // 外部JSON（背景レイアウト・Blender出力JSON・出現スクリプト）の読み込み
  LevelDataLoader::LoadBackgroundLayout(
      LevelDataLoader::kDefaultBackgroundLayoutPath, bgLayout_);
  StageSpawnScriptLoader::LoadFromJson(StageSpawnScriptLoader::kDefaultFilePath,
                                       spawnScript_);

  chunkLength_ = bgLayout_.chunkLength;
  maxConsecutiveNoSpawn_ = spawnScript_.maxConsecutiveNoSpawn;

  // 初回生成間隔の計算
  CalculateNextObstacleInterval();

  // グラウンドテクスチャをロード
  texture_->CreateTexture(bgLayout_.roadTexturePath);
  texture_->CreateTexture(bgLayout_.waterTexturePath);

  planeModelData_ = AssetManager::LoadModel(bgLayout_.planeModelDir,
                                            bgLayout_.planeModelFile);
  driftIceModelData_ = AssetManager::LoadModel(bgLayout_.driftIceModelDir,
                                               bgLayout_.driftIceModelFile);
  babySealModelData_ = AssetManager::LoadModel(bgLayout_.babySealModelDir,
                                               bgLayout_.babySealModelFile);

  roadModelData_ = roadModelData;
  manager_ = manager;

  // 道路チャンクの初期化
  GenerateRoadChunks();

  // 海に浮かぶ流氷の初期化
  GenerateDriftIce();

  // 外部JSON / Blender出力JSONから配置される背景オブジェクトの初期化
  RebuildPlacedBackgroundObjects();

  // 障害物の初期化
  for (int i = 0; i < kMaxObstacles_; i++) {
    obstacles_[i] = std::make_shared<Obstacle>();
    obstacles_[i]->SetName("Obstacle " + std::to_string(i));

    // ランダムなタイプで初期化
    Obstacle::Type type = static_cast<Obstacle::Type>(std::rand() % kInitialObstacleTypeCount);
    obstacles_[i]->Initialize(fallenTreeModelData, iceArchwayModelData,
                              iceWallModelData, bonusModelData, iceBomModelData,
                              reflectingAttackModelData, type);
    obstacles_[i]->SetLighting(obstacleLighting_);
    obstacles_[i]->SetEnvironmentReflection(obstacleEnvironmentReflection_);
    obstacles_[i]->SetEnvironmentCoefficient(obstacleEnvironmentCoefficient_);

    if (manager)
      manager->AddObject(obstacles_[i]);
  }

  // アイテムクールタイム設定の初期化（秒単位・開始時猶予は出現スクリプトJSONから反映）
  auto getInitCd = [this](Obstacle::Type t, float fallback) -> float {
    auto it = spawnScript_.itemInitialCooldowns.find(t);
    return (it != spawnScript_.itemInitialCooldowns.end()) ? it->second
                                                           : fallback;
  };
  itemCoolDowns_[Obstacle::Type::Bonus] = {
      kBonusCooldownDuration, getInitCd(Obstacle::Type::Bonus, 0.0f)};
  itemCoolDowns_[Obstacle::Type::BarrierItem] = {
      kBarrierCooldownDuration, getInitCd(Obstacle::Type::BarrierItem, 0.0f)};
  itemCoolDowns_[Obstacle::Type::ClearItem] = {
      kClearCooldownDuration, getInitCd(Obstacle::Type::ClearItem, 0.0f)};
  itemCoolDowns_[Obstacle::Type::CameraItem] = {
      kCameraCooldownDuration,
      getInitCd(Obstacle::Type::CameraItem, kCameraInitialCooldown)};
  itemCoolDowns_[Obstacle::Type::BossItem] = {
      kBossCooldownDuration,
      getInitCd(Obstacle::Type::BossItem, kBossInitialCooldown)};
}

void StageSettings::Initialize(ModelData roadModelData,
                               ModelData fallenTreeModelData,
                               ModelData iceArchwayModelData,
                               ModelData iceWallModelData,
                               ModelData bonusModelData,
                               class GameObjectManager *manager) {
  Initialize(roadModelData, fallenTreeModelData, iceArchwayModelData,
             iceWallModelData, bonusModelData, iceWallModelData,
             iceWallModelData, manager);
}

void StageSettings::Initialize(ModelData roadModelData,
                               ModelData obstacleModelData,
                               ModelData bonusModelData,
                               class GameObjectManager *manager) {
  Initialize(roadModelData, obstacleModelData, obstacleModelData,
             obstacleModelData, bonusModelData, manager);
}

void StageSettings::CalculateNextObstacleInterval() {
  int currentLaneCount = GetLaneCountAtZ(spawnObstacleZ_);
  bool isOneLane = (currentLaneCount == 1 || targetLaneCount_ == 1);

  // 1レーン時は横移動による回避ができずジャンプ/ローリングの連続判断が必要なため、
  // 通常より障害物の出現間隔（幅）を広げて難易度を緩和する
  float intervalMult = isOneLane ? oneLaneObstacleIntervalMultiplier_ : 1.0f;
  float minGrace = minGraceFrames_ * intervalMult;
  float maxGrace = maxGraceFrames_ * intervalMult;
  float baseAction = baseActionFrames_ * intervalMult;

  // 猶予フレームを最小〜最大の間でランダムに選定（等間隔にならないようにバリエーションを持たせる）
  float graceFrames = minGrace;
  int frameRange =
      static_cast<int>(maxGrace - minGrace); // 変動フレーム幅
  if (frameRange > 0) {
    graceFrames += static_cast<float>(std::rand() % (frameRange + 1));
  }

  // 移動速度（スクロール速度）に（アクション所要フレーム＋猶予フレーム）を乗算して次回間隔（距離）を計算
  float effectiveSpeed =
      (std::max)(scrollSpeed_,
                 kMinEffectiveSpeed); // 停止時や低速時の0除算・0距離を防ぐ実効速度
  float totalFrames =
      baseAction + graceFrames; // 回避に必要な合計フレーム数
  float calculatedDistance =
      effectiveSpeed * totalFrames; // 移動速度と猶予フレームから計算された距離

  // 確実に避けられる距離範囲（最小距離〜最大距離）に制限
  // 速度が高速になってもアクション完了＋最小猶予フレームを下回らないよう上限を動的ガード
  float minRequiredDistance =
      effectiveSpeed * (baseAction + minGrace);
  float minDistance = minObstacleDistance_ * intervalMult;
  float maxDistance = maxObstacleDistance_ * intervalMult;
  float dynamicMaxDistance =
      (std::max)(maxDistance, minRequiredDistance);

  obstacleInterval_ =
      (std::min)((std::max)(minDistance, calculatedDistance),
                 dynamicMaxDistance); // 次回生成までの距離
}

const StageSettings::ChunkRowInfo &

StageSettings::GetChunkRowInfoAtZ(float z) const {
  float defaultWidth =
      (laneCount_ == 1) ? (laneWidth_ * oneLaneWidthMultiplier_) : laneWidth_;
  static ChunkRowInfo fallbackInfo;
  fallbackInfo = {laneCount_, minLaneIndex_, maxLaneIndex_, defaultWidth};

  if (chunkRowInfos_.empty() || roadTransforms_.empty()) {
    return fallbackInfo;
  }

  int closestIdx = -1;
  float minDiff = 1000000.0f;
  for (int i = 0; i < kChunkCount_; i++) {
    if (i < roadTransforms_.size() && !roadTransforms_[i].empty()) {
      float chunkZ = roadTransforms_[i][0].translate.z;
      float diff = std::abs(chunkZ - z);
      if (diff < minDiff) {
        minDiff = diff;
        closestIdx = i;
      }
    }
  }

  if (closestIdx >= 0 && closestIdx < static_cast<int>(chunkRowInfos_.size())) {
    return chunkRowInfos_[closestIdx];
  }
  return fallbackInfo;
}

int StageSettings::GetLaneCountAtZ(float z) const {
  return GetChunkRowInfoAtZ(z).laneCount;
}

int StageSettings::GetMinLaneIndexAtZ(float z) const {
  return GetChunkRowInfoAtZ(z).minLaneIndex;
}

int StageSettings::GetMaxLaneIndexAtZ(float z) const {
  return GetChunkRowInfoAtZ(z).maxLaneIndex;
}

float StageSettings::GetEffectiveLaneWidthAtZ(float z) const {
  return GetChunkRowInfoAtZ(z).effectiveLaneWidth;
}

void StageSettings::SetLaneCount(int count) {
  if (count < 1)
    count = 1;
  if (targetLaneCount_ == count)
    return;
  targetLaneCount_ = count;

  // 奥（Z >= laneChangeHorizonZ）にあるチャンクを targetLaneCount_ に事前変換する
  // レーン数が減少する（1レーンになる）場合は、外側のレーンチャンクを急に消さず落下演出させる
  const float horizonZ = spawnScript_.laneChangeHorizonZ;
  for (int i = 0; i < kChunkCount_; i++) {
    if (i < roadTransforms_.size() && !roadTransforms_[i].empty()) {
      if (roadTransforms_[i][0].translate.z >= horizonZ) {
        RebuildChunkRow(i, targetLaneCount_, roadTransforms_[i][0].translate.z,
                        IdentityMatrix(), true);
      }
    }
  }
}

void StageSettings::SetLaneCountImmediate(int count, Matrix4x4 view) {
  if (count < 1)
    count = 1;
  ClearFallingChunks();
  targetLaneCount_ = count;
  laneCount_ = count;
  minLaneIndex_ = -(laneCount_ / 2);
  maxLaneIndex_ = (laneCount_ - 1) / 2;
  isDirty_ = true;
}

void StageSettings::EndOneLaneWaveSession() {
  isOneLaneWaveSessionActive_ = false;
  for (int i = 0; i < kMaxObstacles_; i++) {
    if (obstacles_[i]) {
      obstacles_[i]->SetOneLaneWave(false);
    }
  }
}

void StageSettings::SetupOneLaneInitialObstacles() {
  // 1レーンモードのウェーブ集計セッションを開始
  isOneLaneWaveSessionActive_ = true;
  oneLaneSpawnedWaves_ = 0;
  oneLaneClearedWaves_ = 0;

  // プレイヤーは Z ≈ 0 にいる。
  // 1レーン移行開始時、奥（kLaneChangeHorizonZ = 45m 以上）から1レーンの床が出現して流れてくる。
  // 実際に1レーンとなった最初の床チャンクのZ座標を基準に安全区間を確保して配置を開始する。
  float currentLaneWidth = GetEffectiveLaneWidthAtZ(0.0f);
  int lane = 0;
  float x = static_cast<float>(lane) * currentLaneWidth;

  float currentSpeed = (std::max)(scrollSpeed_, kMinEffectiveSpeed);
  // 通常時の平均回避間隔に1レーン用倍率を掛け、通常よりゆとりのある間隔で配置
  float avgNormalFrames =
      baseActionFrames_ + (minGraceFrames_ + maxGraceFrames_) * 0.5f;
  float spacing =
      (std::max)(minObstacleDistance_, currentSpeed * avgNormalFrames) *
      oneLaneObstacleIntervalMultiplier_;

  // 実際に1レーンに切り替わった最初のチャンクのZ座標を取得
  const float horizonZ = spawnScript_.laneChangeHorizonZ;
  float firstOneLaneZ = -1.0f;
  for (int i = 0; i < kChunkCount_; i++) {
    if (i < static_cast<int>(chunkRowInfos_.size()) &&
        chunkRowInfos_[i].laneCount == 1 &&
        i < static_cast<int>(roadTransforms_.size()) &&
        !roadTransforms_[i].empty()) {
      float cz = roadTransforms_[i][0].translate.z;
      if (cz >= horizonZ &&
          (firstOneLaneZ < 0.0f || cz < firstOneLaneZ)) {
        firstOneLaneZ = cz;
      }
    }
  }
  if (firstOneLaneZ < 0.0f) {
    firstOneLaneZ = horizonZ;
  }

  // 1レーン突入後の最初の安全区間を確保
  float safeLeadDistance =
      (std::max)(2.0f * spacing, spawnScript_.oneLaneSafeLeadMinDistance);
  float startZ = firstOneLaneZ + safeLeadDistance;

  // 既存の障害物のうち、プレイヤー直近（Z <= 15.0f）の障害物は回避中の可能性があるため残し、
  // それより奥にある古い未ヒット障害物・アイテムは非アクティブ化して安全区間を確実に確保
  for (int i = 0; i < kMaxObstacles_; i++) {
    if (obstacles_[i]) {
      obstacles_[i]->SetOneLaneWave(false);
      if (obstacles_[i]->GetIsActive() && !obstacles_[i]->GetIsHit()) {
        if (obstacles_[i]->GetTransform().translate.z > 15.0f) {
          obstacles_[i]->Deactivate();
        }
      }
    }
  }

  oneLaneScriptCursor_ = 0;
  const auto &seq = spawnScript_.oneLaneSequence;
  float z = startZ;
  while (z <= spawnObstacleZ_ && oneLaneSpawnedWaves_ < oneLaneTotalWaves_) {
    OneLaneScriptEntry entry{SpawnCellType::Low, 1.0f};
    if (!seq.empty()) {
      entry = seq[oneLaneScriptCursor_ % seq.size()];
      oneLaneScriptCursor_++;
    }

    Obstacle::Type type = Obstacle::Type::Low;
    if (entry.type == SpawnCellType::High) {
      type = Obstacle::Type::High;
    } else if (entry.type == SpawnCellType::Bonus) {
      type = Obstacle::Type::Bonus;
    } else if (entry.type == SpawnCellType::Random ||
               entry.type == SpawnCellType::RandomObstacle) {
      type = (std::rand() % 2 == 0) ? Obstacle::Type::Low : Obstacle::Type::High;
    }

    float y = GetSpawnYForObstacle(type);
    obstacles_[nextObstacleIndex_]->SetType(type);
    obstacles_[nextObstacleIndex_]->Spawn(x, y, z);
    if (type != Obstacle::Type::Bonus) {
      obstacles_[nextObstacleIndex_]->SetOneLaneWave(true);
      oneLaneSpawnedWaves_++;
    }
    nextObstacleIndex_ = (nextObstacleIndex_ + 1) % kMaxObstacles_;
    z += spacing * (std::max)(0.5f, entry.spacingScale);
  }

  // スポーン間隔を再計算し、spawnObstacleZ_ が startZ より手前に設定されている場合（例: 50m）でも
  // 安全区間（startZ）がスポーン地点に到達するまで新規自動スポーンを待機させる
  CalculateNextObstacleInterval();
  if (startZ > spawnObstacleZ_) {
    distanceSinceLastSpawn_ = obstacleInterval_ - (startZ - spawnObstacleZ_);
  } else {
    distanceSinceLastSpawn_ = 0.0f;
  }
}

void StageSettings::SetRoadColor(const Vector4 &color) {
  roadColor_ = color;
  for (auto &row : roadChunks_) {
    for (auto &chunk : row) {
      if (chunk) {
        chunk->SetColor(roadColor_);
      }
    }
  }
  for (auto *fc : fallingChunks_) {
    if (fc && fc->renderObj) {
      fc->renderObj->SetColor(roadColor_);
    }
  }
  for (auto &chunk : chunkPool_) {
    if (chunk) {
      chunk->SetColor(roadColor_);
    }
  }
}

void StageSettings::SetDriftIceColor(const Vector4 &color) {
  driftIceColor_ = color;
  for (auto &ice : driftIces_) {
    if (ice.iceModel) ice.iceModel->SetColor(driftIceColor_);
    if (ice.sealModel) ice.sealModel->SetColor(driftIceColor_);
  }
}

void StageSettings::SetDriftIceEnabled(bool enabled) {
  driftIceEnabled_ = enabled;
  for (auto &ice : driftIces_) {
    if (ice.renderObj) {
      ice.renderObj->SetIsActive(enabled);
    }
  }
  for (auto &prop : placedBgProps_) {
    if (prop.renderObj) {
      prop.renderObj->SetIsActive(enabled);
    }
  }
}

void StageSettings::SetDriftIceSizeScale(float scale) {
  if (scale <= kMinDriftIceScale)
    scale = kMinDriftIceScale;
  float ratio = scale / (std::max)(driftIceSizeScale_, kMinDriftIceScale);
  driftIceSizeScale_ = scale;
  float halfModelH = (driftIceModelData_.localAABB.max.y - driftIceModelData_.localAABB.min.y) * 0.5f;
  if (halfModelH <= 0.001f) halfModelH = 0.25f;
  for (auto &ice : driftIces_) {
    ice.scale.x *= ratio;
    ice.scale.y *= ratio;
    ice.scale.z *= ratio;
    float topY = ice.baseY + (ice.scale.y / ratio * halfModelH);
    ice.baseY = topY - (ice.scale.y * halfModelH);
  }
}

void StageSettings::SetDriftIceThicknessScale(float scale) {
  if (scale <= kMinDriftIceScale)
    scale = kMinDriftIceScale;
  float ratio = scale / (std::max)(driftIceThicknessScale_, kMinDriftIceScale);
  driftIceThicknessScale_ = scale;
  for (auto &ice : driftIces_) {
    ice.scale.y *= ratio;
  }
}

void StageSettings::SetDriftIceLighting(bool enabled) {
  driftIceLighting_ = enabled;
  for (auto &ice : driftIces_) {
    if (ice.iceModel) ice.iceModel->SetLighting(enabled);
    if (ice.sealModel) ice.sealModel->SetLighting(enabled);
  }
  for (auto &prop : placedBgProps_) {
    if (prop.model) {
      prop.model->SetLighting(prop.spec.lighting && enabled);
    }
  }
}

void StageSettings::SetRoadLighting(bool enabled) {
  roadLighting_ = enabled;
  for (auto &row : roadChunks_) {
    for (auto &chunk : row) {
      if (chunk) {
        chunk->SetLighting(roadLighting_);
      }
    }
  }
  for (auto *fc : fallingChunks_) {
    if (fc && fc->renderObj) {
      fc->renderObj->SetLighting(roadLighting_);
    }
  }
  for (auto &chunk : chunkPool_) {
    if (chunk) {
      chunk->SetLighting(roadLighting_);
    }
  }
}

void StageSettings::SetObstacleLighting(bool enabled) {
  obstacleLighting_ = enabled;
  for (int i = 0; i < kMaxObstacles_; i++) {
    if (obstacles_[i]) {
      obstacles_[i]->SetLighting(obstacleLighting_);
    }
  }
}

void StageSettings::SetObstacleEnvironmentReflection(bool enabled) {
  obstacleEnvironmentReflection_ = enabled;
  for (int i = 0; i < kMaxObstacles_; i++) {
    if (obstacles_[i]) {
      obstacles_[i]->SetEnvironmentReflection(obstacleEnvironmentReflection_);
    }
  }
}

void StageSettings::SetObstacleEnvironmentCoefficient(float coeff) {
  obstacleEnvironmentCoefficient_ = coeff;
  for (int i = 0; i < kMaxObstacles_; i++) {
    if (obstacles_[i]) {
      obstacles_[i]->SetEnvironmentCoefficient(obstacleEnvironmentCoefficient_);
    }
  }
}

void StageSettings::SetWaterLighting(bool enabled) {
  waterLighting_ = enabled;
  for (int i = 0; i < 2; ++i) {
    if (sidePlanes_[i] && sidePlanes_[i]->GetObjectBase()) {
      sidePlanes_[i]->GetObjectBase()->SetLighting(waterLighting_);
    }
  }
}

// =========================================================================
// IDriftIceBehavior（流氷 / アザラシのポリモーフィックな振る舞い分離）
// =========================================================================

class StageSettings::IDriftIceBehavior {
public:
  virtual ~IDriftIceBehavior() = default;
  virtual const ModelData &GetModelData(const StageSettings &stage) const = 0;
  virtual std::shared_ptr<Model>
  GetModel(const StageSettings::DriftIce &ice) const = 0;
  virtual void RollDimensions(const StageBackgroundLayoutData &layout,
                              float &outW, float &outD, float &outH,
                              float &outFloat) const = 0;
  virtual float RollRotSpeed(const StageBackgroundLayoutData &layout,
                             float babySealSpinSpeed) const = 0;
  virtual void
  OnBabySealSpinSpeedChanged(const StageBackgroundLayoutData & /*layout*/,
                             StageSettings::DriftIce & /*ice*/,
                             float /*babySealSpinSpeed*/) const {}
};

float RandFloat01() {
  return static_cast<float>(std::rand() % 10001) / 10000.0f;
}

void ApplyDriftIceDimensions(const DriftIceCategorySpec &spec, float &outW,
                             float &outD, float &outH, float &outFloat) {
  outW = spec.baseWidth + RandFloat01() * spec.widthRange;
  outD = spec.baseDepth + RandFloat01() * spec.depthRange;
  outH = spec.baseHeight + RandFloat01() * spec.heightRange;
  outFloat = spec.baseFloat + RandFloat01() * spec.floatRange;
}

class StandardDriftIceBehavior final : public StageSettings::IDriftIceBehavior {
public:
  const ModelData &GetModelData(const StageSettings &stage) const override {
    return stage.driftIceModelData_;
  }
  std::shared_ptr<Model>
  GetModel(const StageSettings::DriftIce &ice) const override {
    return ice.iceModel;
  }
  void RollDimensions(const StageBackgroundLayoutData &layout, float &outW,
                      float &outD, float &outH,
                      float &outFloat) const override {
    int sizeCategory = std::rand() % 100;
    for (const auto &spec : layout.iceCategories) {
      if (sizeCategory < spec.maxChance) {
        ApplyDriftIceDimensions(spec, outW, outD, outH, outFloat);
        return;
      }
    }
    if (!layout.iceCategories.empty()) {
      ApplyDriftIceDimensions(layout.iceCategories.back(), outW, outD, outH,
                              outFloat);
    }
  }
  float RollRotSpeed(const StageBackgroundLayoutData &layout,
                     float /*babySealSpinSpeed*/) const override {
    float dir = (std::rand() % 2 == 0) ? 1.0f : -1.0f;
    return dir * (layout.rotSpeedBase + RandFloat01() * layout.rotSpeedRange);
  }
};

class BabySealDriftIceBehavior final : public StageSettings::IDriftIceBehavior {
public:
  const ModelData &GetModelData(const StageSettings &stage) const override {
    return stage.babySealModelData_;
  }
  std::shared_ptr<Model>
  GetModel(const StageSettings::DriftIce &ice) const override {
    return ice.sealModel;
  }
  void RollDimensions(const StageBackgroundLayoutData &layout, float &outW,
                      float &outD, float &outH,
                      float &outFloat) const override {
    ApplyDriftIceDimensions(layout.babySealSpec, outW, outD, outH, outFloat);
  }
  float RollRotSpeed(const StageBackgroundLayoutData &layout,
                     float babySealSpinSpeed) const override {
    float dir = (std::rand() % 2 == 0) ? 1.0f : -1.0f;
    float speedVariation =
        layout.sealSpinVariationBase +
        RandFloat01() * layout.sealSpinVariationRange;
    return dir * babySealSpinSpeed * speedVariation;
  }
  void OnBabySealSpinSpeedChanged(const StageBackgroundLayoutData &layout,
                                  StageSettings::DriftIce &ice,
                                  float babySealSpinSpeed) const override {
    float sign = (ice.rotSpeed >= 0.0f) ? 1.0f : -1.0f;
    float speedVariation =
        layout.sealSpinVariationBase +
        RandFloat01() * layout.sealSpinVariationRange;
    ice.rotSpeed = sign * babySealSpinSpeed * speedVariation;
  }
};

const StageSettings::IDriftIceBehavior *
StageSettings::ResolveDriftIceBehavior(DriftIce::Type type) {
  static const StandardDriftIceBehavior kStandard;
  static const BabySealDriftIceBehavior kBabySeal;
  return (type == DriftIce::Type::BabySeal)
             ? static_cast<const IDriftIceBehavior *>(&kBabySeal)
             : static_cast<const IDriftIceBehavior *>(&kStandard);
}

void StageSettings::SetBabySealSpinSpeed(float speed) {
  babySealSpinSpeed_ = speed;
  for (auto &ice : driftIces_) {
    if (ice.behavior) {
      ice.behavior->OnBabySealSpinSpeedChanged(bgLayout_, ice,
                                               babySealSpinSpeed_);
    }
  }
}

void StageSettings::SetWaterForwardExtension(float ext) {
  waterForwardExtension_ = (std::max)(0.0f, ext);
  UpdateSidePlanesTransform();
}

void StageSettings::SetWaterBackwardExtension(float ext) {
  waterBackwardExtension_ = (std::max)(0.0f, ext);
  UpdateSidePlanesTransform();
}

void StageSettings::SetWaterWidthScale(float scale) {
  waterWidthScale_ = (std::max)(kMinWaterWidthScale, scale);
  UpdateSidePlanesTransform();
}

void StageSettings::ClearFallingChunks() {
  for (auto *fc : fallingChunks_) {
    if (!fc)
      continue;
    if (manager_ && fc->renderObj) {
      manager_->RemoveObject(fc->renderObj);
    }
    if (fc->renderObj) {
      chunkPool_.push_back(fc->renderObj);
    }
  }
  fallingChunks_.clear();
  fallingChunkPool_.ReleaseAll();
}

void StageSettings::UpdateFallingChunks(Matrix4x4 view, float currentScroll,
                                        float dt) {
  float recycleThreshold =
      -static_cast<float>(kBackwardChunks_ + 1) * chunkLength_;
  float speedFactor =
      (baseScrollSpeed_ > 0.0f)
          ? (std::max)(1.0f, scrollSpeed_ / baseScrollSpeed_)
          : 1.0f;

  for (auto it = fallingChunks_.begin(); it != fallingChunks_.end();) {
    FallingChunk *fc = *it;
    if (!fc) {
      it = fallingChunks_.erase(it);
      continue;
    }

    fc->transform.translate.z -= currentScroll;

    if (fc->delayTimer > 0.0f) {
      fc->delayTimer -= dt * speedFactor;
    } else {
      fc->velocityY -= bgLayout_.roadFallGravity * speedFactor * dt;
      fc->transform.translate.y += fc->velocityY * dt;
    }

    if (fc->renderObj) {
      fc->renderObj->SetTransform(fc->transform);
      fc->renderObj->Update(view, 0.0f);
    }

    float droppedDist = fc->initialY - fc->transform.translate.y;
    if (droppedDist >= bgLayout_.roadFallDespawnDrop ||
        fc->transform.translate.z < recycleThreshold) {
      if (manager_ && fc->renderObj) {
        manager_->RemoveObject(fc->renderObj);
      }
      if (fc->renderObj) {
        chunkPool_.push_back(fc->renderObj);
      }
      fallingChunkPool_.Release(fc);
      it = fallingChunks_.erase(it);
    } else {
      ++it;
    }
  }
}

void StageSettings::RebuildChunkRow(int rowIndex, int newLaneCount, float newZ,
                                    Matrix4x4 view, bool fallRemovedLanes) {
  if (rowIndex < 0 || rowIndex >= kChunkCount_)
    return;

  if (chunkRowInfos_.size() < kChunkCount_) {
    chunkRowInfos_.resize(kChunkCount_);
  }
  if (roadChunks_.size() < kChunkCount_) {
    roadChunks_.resize(kChunkCount_);
  }
  if (roadTransforms_.size() < kChunkCount_) {
    roadTransforms_.resize(kChunkCount_);
  }

  int currentCount = static_cast<int>(roadChunks_[rowIndex].size());
  int newMinLane = -(newLaneCount / 2);
  int newMaxLane = (newLaneCount - 1) / 2;

  if (currentCount > newLaneCount) {
    if (fallRemovedLanes &&
        rowIndex < static_cast<int>( roadTransforms_.size()) &&
        roadTransforms_[rowIndex].size() == roadChunks_[rowIndex].size()) {
      int oldMinLane = chunkRowInfos_[rowIndex].minLaneIndex;
      std::vector<std::shared_ptr<RenderObject>> keptChunks;
      keptChunks.reserve(newLaneCount);

      for (int l = 0; l < currentCount; l++) {
        int oldLogicalLane = oldMinLane + l;
        if (oldLogicalLane >= newMinLane && oldLogicalLane <= newMaxLane &&
            static_cast<int>(keptChunks.size()) < newLaneCount) {
          keptChunks.push_back(roadChunks_[rowIndex][l]);
        } else {
          // 1レーン化によって無くなる外側レーンを ObjectPool 経由で落下リストへ移行（即座に消さずに落下させる）
          if (roadChunks_[rowIndex][l]) {
            FallingChunk *fc = fallingChunkPool_.Acquire();
            fc->renderObj = roadChunks_[rowIndex][l];
            fc->transform = roadTransforms_[rowIndex][l];
            fc->initialY = fc->transform.translate.y;
            fc->velocityY = -bgLayout_.roadFallInitialSpeed;
            fc->delayTimer =
                (std::max)(0.0f, (newZ - spawnScript_.laneChangeHorizonZ) *
                                     bgLayout_.roadFallDelayPerMeter);
            fallingChunks_.push_back(fc);
          }
        }
      }
      roadChunks_[rowIndex] = std::move(keptChunks);
      roadChunks_[rowIndex].resize(newLaneCount);
      roadTransforms_[rowIndex].resize(newLaneCount);
    } else {
      for (int l = newLaneCount; l < currentCount; l++) {
        if (manager_ && roadChunks_[rowIndex][l]) {
          manager_->RemoveObject(roadChunks_[rowIndex][l]);
        }
        chunkPool_.push_back(roadChunks_[rowIndex][l]);
      }
      roadChunks_[rowIndex].resize(newLaneCount);
      roadTransforms_[rowIndex].resize(newLaneCount);
    }
  } else if (currentCount < newLaneCount) {
    roadChunks_[rowIndex].resize(newLaneCount);
    roadTransforms_[rowIndex].resize(newLaneCount);
    for (int l = currentCount; l < newLaneCount; l++) {
      std::shared_ptr<RenderObject> renderObj;
      if (!chunkPool_.empty()) {
        renderObj = chunkPool_.back();
        chunkPool_.pop_back();
        if (renderObj) {
          renderObj->SetColor(roadColor_);
          renderObj->SetLighting(roadLighting_);
        }
      } else {
        auto roadModel = std::make_shared<Model>();
        roadModel->Initialize(roadModelData_);
        if (auto matComp = roadModel->GetComponent<MaterialComponent>()) {
          matComp->SetTexturePath(bgLayout_.roadTexturePath);
        }
        roadModel->SetLighting(roadLighting_);
        roadModel->SetTexture(
            texture_->TextureData(bgLayout_.roadTexturePath));
        roadModel->SetColor(roadColor_);

        renderObj = std::make_shared<RenderObject>(roadModel);
      }
      roadChunks_[rowIndex][l] = renderObj;
      if (manager_) {
        manager_->AddObject(renderObj);
      }
    }
  }

  ChunkRowInfo &info = chunkRowInfos_[rowIndex];
  info.laneCount = newLaneCount;
  info.minLaneIndex = -(newLaneCount / 2);
  info.maxLaneIndex = (newLaneCount - 1) / 2;
  info.effectiveLaneWidth =
      (newLaneCount == 1) ? (laneWidth_ * oneLaneWidthMultiplier_) : laneWidth_;

  float modelWidth =
      roadModelData_.localAABB.max.x - roadModelData_.localAABB.min.x;
  float modelHeight =
      roadModelData_.localAABB.max.y - roadModelData_.localAABB.min.y;
  float modelDepth =
      roadModelData_.localAABB.max.z - roadModelData_.localAABB.min.z;
  if (modelWidth <= 0.001f)
    modelWidth = 1.0f;
  if (modelHeight <= 0.001f)
    modelHeight = 1.0f;
  if (modelDepth <= 0.001f)
    modelDepth = 1.0f;

  for (int laneIdx = 0; laneIdx < newLaneCount; laneIdx++) {
    auto &renderObj = roadChunks_[rowIndex][laneIdx];
    renderObj->SetName("RoadChunk_" + std::to_string(rowIndex) + "_Lane_" +
                       std::to_string(laneIdx));

    int logicalLane = info.minLaneIndex + laneIdx;
    float x = static_cast<float>(logicalLane) * info.effectiveLaneWidth;

    Transform t;
    t.scale = {info.effectiveLaneWidth / modelWidth,
               bgLayout_.roadChunkHeight / modelHeight,
               bgLayout_.roadChunkDepthScale / modelDepth};
    t.rotate = {0.0f, 0.0f, 0.0f};
    const float roadTopY = bgLayout_.roadTopY;
    t.translate = {
        x - t.scale.x * ((roadModelData_.localAABB.min.x +
                          roadModelData_.localAABB.max.x) *
                         0.5f),
        roadTopY - (t.scale.y * roadModelData_.localAABB.max.y),
        newZ - t.scale.z * ((roadModelData_.localAABB.min.z +
                            roadModelData_.localAABB.max.z) *
                           0.5f)};

    renderObj->SetTransform(t);
    renderObj->Update(view, 0.0f);

    roadTransforms_[rowIndex][laneIdx] = t;
  }
}

void StageSettings::GenerateRoadChunks(Matrix4x4 view) {
  ClearFallingChunks();

  // 既存のZ座標を保存（ゲーム中にレーン数が変わった際に地面が飛ぶのを防ぐため）
  std::vector<float> currentZs(kChunkCount_);
  for (int zIndex = 0; zIndex < kChunkCount_; zIndex++) {
    if (zIndex < roadTransforms_.size() && !roadTransforms_[zIndex].empty()) {
      currentZs[zIndex] = roadTransforms_[zIndex][0].translate.z;
    } else {
      currentZs[zIndex] =
          static_cast<float>(zIndex - kBackwardChunks_) * chunkLength_;
    }
  }

  targetLaneCount_ = laneCount_;
  chunkRowInfos_.resize(kChunkCount_);
  roadChunks_.resize(kChunkCount_);
  roadTransforms_.resize(kChunkCount_);

  for (int zIndex = 0; zIndex < kChunkCount_; zIndex++) {
    RebuildChunkRow(zIndex, laneCount_, currentZs[zIndex], view);
  }

  // サイドプレーンの生成/更新
  const char *planeNames[2] = {"SidePlaneL", "SidePlaneR"};

  for (int i = 0; i < 2; ++i) {
    LOG_INFO(std::format("GenerateRoadChunks: sidePlane {}", i));
    if (!sidePlanes_[i]) {
      LOG_INFO(
          std::format("GenerateRoadChunks: creating sidePlane model {}", i));
      auto model = std::make_shared<Model>();
      model->Initialize(planeModelData_);
      model->SetShader(WaterShader);
      model->SetColor(bgLayout_.waterColor);
      model->SetLighting(waterLighting_);
      model->SetCullMode(kCullModeNone);
      if (auto matComp = model->GetComponent<MaterialComponent>()) {
        matComp->SetTexturePath(bgLayout_.waterTexturePath);
        matComp->SetShader(WaterShader);
      }
      model->SetTexture(
          texture_->TextureData(bgLayout_.waterTexturePath));
      sidePlanes_[i] = std::make_shared<RenderObject>(model);
      sidePlanes_[i]->SetName(planeNames[i]);
      if (manager_)
        manager_->AddObject(sidePlanes_[i]);
    }
  }

  UpdateSidePlanesTransform(view);
}

void StageSettings::UpdateSidePlanesTransform(Matrix4x4 view) {
  float effectiveLaneWidth = GetEffectiveLaneWidth();
  float halfLane = effectiveLaneWidth * kHalfFactor;
  float bounds[2] = {static_cast<float>(minLaneIndex_) * effectiveLaneWidth - halfLane,
                     static_cast<float>(maxLaneIndex_) * effectiveLaneWidth + halfLane};
  float halfWaterWidth = waterWidthScale_ * kHalfFactor;
  float offsets[2] = {-halfWaterWidth, halfWaterWidth};

  float minRoadZ = -static_cast<float>(kBackwardChunks_) * chunkLength_;
  float maxRoadZ = static_cast<float>(kForwardChunks_) * chunkLength_;

  // 波のZ範囲：手前・奥ともに道路を大きく超えてカバー
  float minSeaZ = minRoadZ - waterBackwardExtension_;
  float maxSeaZ = maxRoadZ + waterForwardExtension_;
  float seaLength = maxSeaZ - minSeaZ;
  float centerSeaZ = (minSeaZ + maxSeaZ) * kHalfFactor;

  for (int i = 0; i < 2; ++i) {
    if (!sidePlanes_[i])
      continue;
    Transform t;
    // plane.objは2x2 (-1〜+1) なので、Yスケール * 2 = seaLength
    t.scale = {waterWidthScale_, seaLength * kHalfFactor, 1.0f};
    t.rotate = {kPlaneRotationX, 0.0f, 0.0f};
    t.translate = {bounds[i] + offsets[i], 0.0f, centerSeaZ};
    sidePlanes_[i]->SetTransform(t);
    sidePlanes_[i]->Update(view, 0.0f);
  }
}

float StageSettings::CalculateWaterHeight(float x, float z, float time) const {
  constexpr float kPI = 3.14159265f;
  float totalY = 0.0f;
  for (const auto &w : bgLayout_.oceanWaves) {
    float len = std::sqrt(w.dir.x * w.dir.x + w.dir.y * w.dir.y);
    float dx = (len > 0.0001f) ? (w.dir.x / len) : 1.0f;
    float dz = (len > 0.0001f) ? (w.dir.y / len) : 0.0f;

    float k = 2.0f * kPI / (std::max)(0.1f, w.wavelength);
    float c = std::sqrt(kGravityAcceleration / k) * w.speed;
    float phase = k * (dx * x + dz * z - c * time);
    totalY += w.amplitude * std::sin(phase);
  }
  return totalY;
}

void StageSettings::ClearDriftIce() {
  if (manager_) {
    for (auto &ice : driftIces_) {
      if (ice.renderObj) {
        manager_->RemoveObject(ice.renderObj);
      }
    }
  }
  driftIces_.clear();
}

void StageSettings::GenerateDriftIce(Matrix4x4 view) {
  auto createModel = [&](const ModelData &mData) {
    auto model = std::make_shared<Model>();
    model->Initialize(mData);
    if (mData.subMeshes.empty() || mData.subMeshes[0].textureIndex == -1) {
      if (auto matComp = model->GetComponent<MaterialComponent>()) {
        matComp->SetTexturePath(bgLayout_.waterTexturePath);
      }
      model->SetTexture(texture_->TextureData(bgLayout_.waterTexturePath));
    }
    model->SetLighting(driftIceLighting_);
    model->SetColor(driftIceColor_);
    model->SetBlend(kBlendModeNormal);
    return model;
  };

  const int targetCount = (std::max)(0, bgLayout_.driftIceCount);
  if (static_cast<int>(driftIces_.size()) != targetCount) {
    ClearDriftIce();
    driftIces_.resize(static_cast<size_t>(targetCount));
    for (int i = 0; i < targetCount; ++i) {
      driftIces_[i].iceModel = createModel(driftIceModelData_);
      driftIces_[i].sealModel = createModel(babySealModelData_);

      auto renderObj = std::make_shared<RenderObject>(driftIces_[i].iceModel);
      renderObj->SetName("DriftIce_" + std::to_string(i));
      renderObj->SetIsActive(driftIceEnabled_);
      if (manager_) {
        manager_->AddObject(renderObj);
      }
      driftIces_[i].renderObj = renderObj;
      SetupSingleDriftIce(driftIces_[i], false, i);
    }
  } else {
    for (int i = 0; i < targetCount; ++i) {
      SetupSingleDriftIce(driftIces_[i], false, i);
    }
  }

  UpdateDriftIce(view, 0.0f, 0.0f);
}

void StageSettings::SetupSingleDriftIce(DriftIce &ice, bool spawnFarAway, int /*index*/) {
  // アザラシの出現確率（外部背景レイアウトJSONから反映）
  bool isSeal = (std::rand() % 100 < bgLayout_.babySealChancePercent);
  ice.type = isSeal ? DriftIce::Type::BabySeal : DriftIce::Type::DriftIce;
  ice.behavior = ResolveDriftIceBehavior(ice.type);

  const auto &modelData = ice.behavior->GetModelData(*this);
  auto currentModel = ice.behavior->GetModel(ice);
  if (ice.renderObj && currentModel) {
    ice.renderObj->SetObjectBase(currentModel);
  }

  float modelWidth = modelData.localAABB.max.x - modelData.localAABB.min.x;
  float modelHeight = modelData.localAABB.max.y - modelData.localAABB.min.y;
  float modelDepth = modelData.localAABB.max.z - modelData.localAABB.min.z;
  if (modelWidth <= 0.001f) modelWidth = 1.0f;
  if (modelHeight <= 0.001f) modelHeight = 0.5f;
  if (modelDepth <= 0.001f) modelDepth = 1.0f;

  // Z座標:
  // 規則性を排除し、完全ランダムな広がりで奥から流れてくるように配置
  if (spawnFarAway) {
    float forwardZ = static_cast<float>(kForwardChunks_) * chunkLength_; // 140.0f
    float randomOffset = static_cast<float>(std::rand() % 1000) / 10.0f; // 0.0 〜 100.0m
    ice.posZ = forwardZ + randomOffset;
  } else {
    // 初回配置: 手前 -60m から 奥 160m にかけて一様にランダム配置
    float minZ = -static_cast<float>(kBackwardChunks_) * chunkLength_; // -60.0f
    float totalLength = static_cast<float>(kChunkCount_ + 2) * chunkLength_; // 220.0f
    ice.posZ = minZ + static_cast<float>(std::rand() % static_cast<int>(totalLength * 10)) / 10.0f;
  }

  float targetWidth = DriftIce::kDefaultTargetWidth;
  float targetDepth = DriftIce::kDefaultTargetDepth;
  float targetHeight = DriftIce::kDefaultTargetHeight;
  float floatingHeight = DriftIce::kDefaultFloatingHeight;

  ice.behavior->RollDimensions(bgLayout_, targetWidth, targetDepth,
                               targetHeight, floatingHeight);

  // 全体サイズ倍率 & 厚み倍率を適用
  targetWidth *= driftIceSizeScale_;
  targetDepth *= driftIceSizeScale_;
  targetHeight *= driftIceSizeScale_ * driftIceThicknessScale_;

  ice.scale = {
    targetWidth / modelWidth,
    targetHeight / modelHeight,
    targetDepth / modelDepth
  };

  ice.floatingHeight = floatingHeight;

  // 潮流・波による横方向の揺らぎ（ドリフト）
  ice.driftAmount = bgLayout_.driftBaseAmount + RandFloat01() * bgLayout_.driftRangeAmount;
  ice.driftSpeed = bgLayout_.driftBaseSpeed + RandFloat01() * bgLayout_.driftRangeSpeed;
  ice.driftPhase = static_cast<float>(std::rand() % 628) / 100.0f;

  // 流れる向きの多様化：斜め方向への微小な潮流移動
  ice.driftVelocityX = (RandFloat01() * 2.0f - 1.0f) * bgLayout_.driftVelocityXRange;

  // 左右の振り分け（左右均等にランダム配置）
  bool isLeft = (std::rand() % 100 < 50);
  float sideSign = isLeft ? -1.0f : 1.0f;

  // 【レーンの床には絶対に来ないようにX座標を決定】
  // そのZ座標での道路端と、将来の最大レーン数を考慮した道路半幅を計算
  auto rowInfo = GetChunkRowInfoAtZ(ice.posZ);
  float roadEdgeAtZ = (std::max)(std::abs(rowInfo.minLaneIndex - 0.5f), std::abs(rowInfo.maxLaneIndex + 0.5f)) * rowInfo.effectiveLaneWidth;
  float targetRoadEdge = (static_cast<float>(targetLaneCount_) * 0.5f) * laneWidth_;
  float roadBoundary = (std::max)(roadEdgeAtZ, targetRoadEdge);

  // 道路端 + 流氷の半径(halfWidth) + 最大横揺れ幅 + 安全マージン
  float halfWidth = targetWidth * 0.5f;
  float minClearance = roadBoundary + halfWidth + ice.driftAmount + bgLayout_.driftIceClearanceMargin;

  // 最小クリアランスから外洋側へ滑らかに分布
  float dist = minClearance + RandFloat01() * bgLayout_.outerSpreadRange;
  ice.posX = sideSign * dist;

  // 【流れる向きなどのバラバラ化】
  // 初期の向き（回転角度Y）：0〜360度ランダム
  ice.rotY = static_cast<float>(std::rand() % 628) / 100.0f;
  ice.rotSpeed = ice.behavior->RollRotSpeed(bgLayout_, babySealSpinSpeed_);

  // 上下の揺れ（ボビング）
  ice.bobbingPhase = static_cast<float>(std::rand() % 628) / 100.0f;
  ice.bobbingSpeed = bgLayout_.bobbingBaseSpeed + RandFloat01() * bgLayout_.bobbingRangeSpeed;
  ice.bobbingAmount = bgLayout_.bobbingBaseAmount + RandFloat01() * bgLayout_.bobbingRangeAmount;
  ice.rollPitchMultiplier = bgLayout_.rollPitchBaseMultiplier + RandFloat01() * bgLayout_.rollPitchRangeMultiplier;

  // 【流れるスピードは全部同じ（1.0倍に統一）】
  ice.speedMultiplier = 1.0f;
}

void StageSettings::UpdateDriftIce(Matrix4x4 view, float currentScroll, float timeScale) {
  if (!driftIceEnabled_) return;

  float dt = Engine::kDefaultDeltaTime * timeScale;
  float backwardThreshold = -static_cast<float>(kBackwardChunks_ + 1) * chunkLength_ - bgLayout_.respawnSafeDistance;

  for (size_t i = 0; i < driftIces_.size(); ++i) {
    auto &ice = driftIces_[i];
    if (!ice.renderObj) continue;

    if (!ice.behavior) {
      ice.behavior = ResolveDriftIceBehavior(ice.type);
    }
    const auto &modelData = ice.behavior->GetModelData(*this);
    float modelWidth = modelData.localAABB.max.x - modelData.localAABB.min.x;
    float modelHeight = modelData.localAABB.max.y - modelData.localAABB.min.y;
    float modelDepth = modelData.localAABB.max.z - modelData.localAABB.min.z;
    if (modelWidth <= 0.001f) modelWidth = 1.0f;
    if (modelHeight <= 0.001f) modelHeight = 0.5f;
    if (modelDepth <= 0.001f) modelDepth = 1.0f;

    // 【流れるスピードは全部同じ】全流氷等速でスクロール
    ice.posZ -= currentScroll;

    // 画面手前を通り過ぎたら奥へリスポーン
    if (ice.posZ < backwardThreshold) {
      SetupSingleDriftIce(ice, true, static_cast<int>(i));
    }

    // 自転ドリフト（アザラシはスピン、流氷も多様に向きが変化）
    ice.rotY += ice.rotSpeed * dt;
    if (ice.rotY > kTwoPi) {
      ice.rotY -= kTwoPi;
    } else if (ice.rotY < 0.0f) {
      ice.rotY += kTwoPi;
    }

    // 斜め方向への緩やかな潮流移動
    ice.posX += ice.driftVelocityX * dt;

    // 横方向（X軸）の漂流
    float sideSign = (ice.posX >= 0.0f) ? 1.0f : -1.0f;
    float drift = sinf(ice.driftPhase + waterTime_ * ice.driftSpeed) * ice.driftAmount;
    float rawX = ice.posX + sideSign * driftIceDistanceOffset_ + drift;

    // 流氷の厚み・幅・奥行きの半分
    float halfWidth = ice.scale.x * (modelWidth * 0.5f);
    float halfDepth = ice.scale.z * (modelDepth * 0.5f);
    float halfHeight = ice.scale.y * (modelHeight * 0.5f);

    // 【レーンの床には絶対に来ないようにリアルタイム安全ガード】
    auto rowInfo = GetChunkRowInfoAtZ(ice.posZ);
    float roadEdgeAtZ = (std::max)(std::abs(rowInfo.minLaneIndex - 0.5f), std::abs(rowInfo.maxLaneIndex + 0.5f)) * rowInfo.effectiveLaneWidth;
    float targetRoadEdge = (static_cast<float>(targetLaneCount_) * 0.5f) * laneWidth_;
    float roadBoundary = (std::max)(roadEdgeAtZ, targetRoadEdge);
    float minSafeX = roadBoundary + halfWidth + bgLayout_.roadSafeMargin;

    float posXWithOffset = rawX;
    if (sideSign > 0.0f) {
      if (posXWithOffset < minSafeX) {
        posXWithOffset = minSafeX;
        // 斜め潮流で内側へ寄りすぎた場合は外側へ反転
        if (ice.driftVelocityX < 0.0f) ice.driftVelocityX = -ice.driftVelocityX;
      }
    } else {
      if (posXWithOffset > -minSafeX) {
        posXWithOffset = -minSafeX;
        // 斜め潮流で内側へ寄りすぎた場合は外側へ反転
        if (ice.driftVelocityX > 0.0f) ice.driftVelocityX = -ice.driftVelocityX;
      }
    }

    // 【波の傾斜（前後左右の勾配）をサンプリングして波乗り姿勢（pitch/roll）を算出】
    float sampleDistX = (std::max)(halfWidth * 0.8f, 1.0f);
    float sampleDistZ = (std::max)(halfDepth * 0.8f, 1.0f);

    float hCenter = CalculateWaterHeight(posXWithOffset, ice.posZ, waterTime_);
    float hFront  = CalculateWaterHeight(posXWithOffset, ice.posZ + sampleDistZ, waterTime_);
    float hBack   = CalculateWaterHeight(posXWithOffset, ice.posZ - sampleDistZ, waterTime_);
    float hRight  = CalculateWaterHeight(posXWithOffset + sampleDistX, ice.posZ, waterTime_);
    float hLeft   = CalculateWaterHeight(posXWithOffset - sampleDistX, ice.posZ, waterTime_);

    // 波の斜面に沿ったワールド基準ピッチ・ロール
    float waveSlopePitch = -std::atan2(hFront - hBack, 2.0f * sampleDistZ);
    float waveSlopeRoll  =  std::atan2(hRight - hLeft, 2.0f * sampleDistX);

    // 【自転（ice.rotY）を考慮したローカル軸への射影】
    // 流氷が自転しているため、ワールド空間の傾斜勾配を自転角に合わせてローカルのピッチ・ロールに射影する
    float cosYaw = std::cos(ice.rotY);
    float sinYaw = std::sin(ice.rotY);
    float localWavePitch = (waveSlopePitch * cosYaw - waveSlopeRoll * sinYaw);
    float localWaveRoll  = (waveSlopeRoll * cosYaw + waveSlopePitch * sinYaw);
    localWavePitch = Clamp(localWavePitch, -bgLayout_.maxLocalWaveTilt, bgLayout_.maxLocalWaveTilt);
    localWaveRoll  = Clamp(localWaveRoll,  -bgLayout_.maxLocalWaveTilt, bgLayout_.maxLocalWaveTilt);

    // 波による揺れ（上下・傾き）の更新
    ice.bobbingPhase += ice.bobbingSpeed * driftIceBobbingSpeedScale_ * dt;
    if (ice.bobbingPhase > kTwoPi * 10.0f) {
      ice.bobbingPhase -= kTwoPi * 10.0f;
    }

    // 独自の上下揺れ
    float bobbing = sinf(ice.bobbingPhase) * ice.bobbingAmount * driftIceBobbingScale_;

    // 波が上昇している（波の山にいる）ときは、下向きのボビング揺れをソフトに減衰させて水面への沈み込みを防ぐ
    if (hCenter > 0.0f && bobbing < 0.0f) {
      float damping = 1.0f - Clamp(hCenter / 0.6f, 0.0f, 0.85f);
      bobbing *= damping;
    }

    // 波乗り傾斜に独自の微小揺らぎを加算
    float pitchSway = sinf(ice.bobbingPhase * 0.7f) * ice.rollPitchMultiplier * driftIceBobbingScale_;
    float rollSway  = cosf(ice.bobbingPhase * 0.8f) * ice.rollPitchMultiplier * driftIceBobbingScale_;

    float pitch = localWavePitch * 0.60f + pitchSway;
    float roll  = localWaveRoll  * 0.60f + rollSway;

    // 回転行列の計算
    Matrix4x4 rotMatrix = Rotation(Vector3(pitch, ice.rotY, roll));

    // 【上面9点（中央・四隅・四辺中点）のワールド高さを検証し、絶対に水面に潜らない下限translateYを算出】
    float minX = modelData.localAABB.min.x * ice.scale.x;
    float maxX = modelData.localAABB.max.x * ice.scale.x;
    float minZ = modelData.localAABB.min.z * ice.scale.z;
    float maxZ = modelData.localAABB.max.z * ice.scale.z;
    float maxY = modelData.localAABB.max.y * ice.scale.y; // ローカル上面 (全高)

    Vector3 topPoints[9] = {
      { 0.0f, maxY, 0.0f },
      { minX, maxY, minZ },
      { maxX, maxY, minZ },
      { minX, maxY, maxZ },
      { maxX, maxY, maxZ },
      { 0.0f, maxY, minZ },
      { 0.0f, maxY, maxZ },
      { minX, maxY, 0.0f },
      { maxX, maxY, 0.0f }
    };

    // 最低でも上面のどの角・端も水面から常に出ていることを保証する安全余白
    // 流氷の厚みに応じて、最低でも 40cm〜厚みの60%以上は水面から上に露出させる
    float minSafeAboveWater = (std::max)(bgLayout_.minSafeAboveWater, halfHeight * bgLayout_.safeAboveWaterHeightRatio);
    float minAllowedTranslateY = -999999.0f;

    for (int pIdx = 0; pIdx < 9; ++pIdx) {
      Vector3 rotOffset = TransformNormal(topPoints[pIdx], rotMatrix);
      float ptWorldX = posXWithOffset + rotOffset.x;
      float ptWorldZ = ice.posZ + rotOffset.z;
      float waterYAtPt = CalculateWaterHeight(ptWorldX, ptWorldZ, waterTime_);

      // ptWorldY = translateY + rotOffset.y >= waterYAtPt + minSafeAboveWater
      // => translateY >= waterYAtPt + minSafeAboveWater - rotOffset.y
      float reqTranslateY = waterYAtPt + minSafeAboveWater - rotOffset.y;
      if (reqTranslateY > minAllowedTranslateY) {
        minAllowedTranslateY = reqTranslateY;
      }
    }

    // 通常時の目標上面高さ（元のしっかり浮く高さを完全復元）:
    // 上面中心が波より halfHeight + floatingHeight + driftIceHeightOffset_ + bobbing 高い位置になる
    Vector3 centerTopRot = TransformNormal({0.0f, maxY, 0.0f}, rotMatrix);
    float targetTopCenterY = hCenter + halfHeight + ice.floatingHeight + driftIceHeightOffset_ + bobbing;
    float targetTranslateY = targetTopCenterY - centerTopRot.y;

    // 【絶対に潜らない下限ガード】
    // 波が上に行くとき、流氷が下に行くとき、または傾きによって角が下がったときでも、
    // 上面のすべての点が水面より上に露出することを 100% 保証
    if (targetTranslateY < minAllowedTranslateY) {
      targetTranslateY = minAllowedTranslateY;
    }

    Transform t;
    t.scale = ice.scale;
    t.rotate = {pitch, ice.rotY, roll};
    t.translate = {posXWithOffset, targetTranslateY, ice.posZ};

    ice.renderObj->SetTransform(t);
    ice.renderObj->Update(view, 0.0f);
  }
}

void StageSettings::ResetDriftIce() {
  for (int i = 0; i < static_cast<int>(driftIces_.size()); ++i) {
    SetupSingleDriftIce(driftIces_[i], false, i);
  }
}

void StageSettings::ClearPlacedBackgroundObjects() {
  if (manager_) {
    for (auto &prop : placedBgProps_) {
      if (prop.renderObj) {
        manager_->RemoveObject(prop.renderObj);
      }
    }
  }
  placedBgProps_.clear();
}

void StageSettings::RebuildPlacedBackgroundObjects(Matrix4x4 view) {
  ClearPlacedBackgroundObjects();

  for (size_t i = 0; i < bgLayout_.placedObjects.size(); ++i) {
    const auto &spec = bgLayout_.placedObjects[i];
    try {
      ModelData mData = AssetManager::LoadModel(spec.modelDir, spec.modelFile);
      auto model = std::make_shared<Model>();
      model->Initialize(mData);
      if (mData.subMeshes.empty() || mData.subMeshes[0].textureIndex == -1) {
        if (auto matComp = model->GetComponent<MaterialComponent>()) {
          matComp->SetTexturePath(bgLayout_.waterTexturePath);
        }
        model->SetTexture(texture_->TextureData(bgLayout_.waterTexturePath));
      }
      model->SetLighting(spec.lighting && driftIceLighting_);
      model->SetColor(spec.color);
      model->SetBlend(kBlendModeNormal);

      auto renderObj = std::make_shared<RenderObject>(model);
      renderObj->SetName(spec.name.empty()
                             ? ("BgProp_" + std::to_string(i))
                             : spec.name);
      renderObj->SetIsActive(driftIceEnabled_);
      if (manager_) {
        manager_->AddObject(renderObj);
      }

      PlacedBgPropInstance inst;
      inst.spec = spec;
      inst.model = model;
      inst.renderObj = renderObj;
      inst.currentZ = spec.translate.z;
      inst.currentRotY = spec.rotate.y;
      inst.bobbingPhase = static_cast<float>(i) * 1.13f;
      placedBgProps_.push_back(std::move(inst));
    } catch (const std::exception &) {
      // モデル未存在などの外部データ不備はスキップして続行
    }
  }

  UpdatePlacedBackgroundObjects(view, 0.0f, 0.0f);
}

void StageSettings::UpdatePlacedBackgroundObjects(Matrix4x4 view,
                                                  float currentScroll,
                                                  float timeScale) {
  if (!driftIceEnabled_) {
    return;
  }

  const float dt = Engine::kDefaultDeltaTime * timeScale;
  for (auto &prop : placedBgProps_) {
    if (!prop.renderObj) {
      continue;
    }

    if (prop.spec.scrollWithStage) {
      prop.currentZ -= currentScroll;
      const float loopLen = (std::max)(10.0f, prop.spec.loopLength);
      while (prop.currentZ < prop.spec.loopStartZ) {
        prop.currentZ += loopLen;
      }
    }

    prop.currentRotY += prop.spec.spinSpeed * dt;
    if (prop.currentRotY > kTwoPi) {
      prop.currentRotY -= kTwoPi;
    } else if (prop.currentRotY < 0.0f) {
      prop.currentRotY += kTwoPi;
    }

    prop.bobbingPhase += prop.spec.bobbingSpeed * driftIceBobbingSpeedScale_ * dt;
    if (prop.bobbingPhase > kTwoPi * 10.0f) {
      prop.bobbingPhase -= kTwoPi * 10.0f;
    }

    float y = prop.spec.translate.y;
    if (prop.spec.floatOnWater) {
      const float waterY =
          CalculateWaterHeight(prop.spec.translate.x, prop.currentZ, waterTime_);
      const float bob = std::sin(prop.bobbingPhase) *
                        prop.spec.bobbingAmplitude * driftIceBobbingScale_;
      y = waterY + prop.spec.waterHeightOffset + driftIceHeightOffset_ + bob;
    }

    Transform t;
    t.scale = prop.spec.scale;
    t.rotate = {prop.spec.rotate.x, prop.currentRotY, prop.spec.rotate.z};
    t.translate = {prop.spec.translate.x, y, prop.currentZ};
    prop.renderObj->SetTransform(t);
    prop.renderObj->Update(view, 0.0f);
  }
}

void StageSettings::ResetPlacedBackgroundObjects() {
  for (auto &prop : placedBgProps_) {
    prop.currentZ = prop.spec.translate.z;
    prop.currentRotY = prop.spec.rotate.y;
  }
}

bool StageSettings::LoadBackgroundLayoutFromJson(const std::string &filePath) {
  StageBackgroundLayoutData loaded;
  if (!LevelDataLoader::LoadBackgroundLayout(filePath, loaded)) {
    return false;
  }
  bgLayout_ = std::move(loaded);
  chunkLength_ = bgLayout_.chunkLength;

  // 海面の色を更新
  for (int i = 0; i < 2; ++i) {
    if (sidePlanes_[i] && sidePlanes_[i]->GetObjectBase()) {
      sidePlanes_[i]->GetObjectBase()->SetColor(bgLayout_.waterColor);
    }
  }

  // 流氷・配置済み背景オブジェクトを再構築
  GenerateDriftIce();
  RebuildPlacedBackgroundObjects();
  isDirty_ = true;
  return true;
}

bool StageSettings::LoadSpawnScriptFromJson(const std::string &filePath) {
  StageSpawnScriptData loaded;
  if (!StageSpawnScriptLoader::LoadFromJson(filePath, loaded)) {
    return false;
  }
  spawnScript_ = std::move(loaded);
  maxConsecutiveNoSpawn_ = spawnScript_.maxConsecutiveNoSpawn;
  return true;
}

float StageSettings::GetSpawnYForObstacle(Obstacle::Type type) const {
  switch (type) {
  case Obstacle::Type::Low:
    return spawnScript_.spawnYLow;
  case Obstacle::Type::High:
    return spawnScript_.spawnYHigh;
  case Obstacle::Type::Wall:
    return spawnScript_.spawnYWall;
  case Obstacle::Type::GuideFloor:
    return spawnScript_.spawnYGuideFloor;
  case Obstacle::Type::Bonus:
  case Obstacle::Type::BarrierItem:
  case Obstacle::Type::ClearItem:
  case Obstacle::Type::CameraItem:
  case Obstacle::Type::BossItem:
    return spawnScript_.spawnYItem;
  default:
    return spawnScript_.spawnYWall;
  }
}

void StageSettings::Update(Matrix4x4 view, float timeScale, float waterTime) {
  if (waterTime >= 0.0f) {
    waterTime_ = waterTime;
  } else {
    waterTime_ += Engine::kDefaultDeltaTime * timeScale;
  }

  if (isDirty_) {
    GenerateRoadChunks(view);
    isDirty_ = false;
  }

  if (isGameOver_)
    return;

  // スクロール速度の加速（最大速度まで徐々に上がる）
  // ※ baseScrollSpeed_ が 0 以下の場合は停止状態（リスタートカウントダウン中等）なので加速せず 0 を維持
  if (baseScrollSpeed_ > 0.0f) {
    if (scrollSpeed_ < maxScrollSpeed_) {
      scrollSpeed_ += scrollAcceleration_ * timeScale;
      if (scrollSpeed_ > maxScrollSpeed_) {
        scrollSpeed_ = maxScrollSpeed_;
      }
    }
  } else {
    scrollSpeed_ = 0.0f;
  }

  float currentScroll = scrollSpeed_ * timeScale;

  // 道路チャンクのスクロール
  for (int i = 0; i < kChunkCount_; i++) {
    for (size_t laneIdx = 0; laneIdx < roadTransforms_[i].size(); laneIdx++) {
      roadTransforms_[i][laneIdx].translate.z -= currentScroll;
    }
  }

  // 最も奥にあるチャンクのZ座標を探す
  float maxZ = -999999.0f;
  for (int j = 0; j < kChunkCount_; j++) {
    if (!roadTransforms_[j].empty()) {
      if (roadTransforms_[j][0].translate.z > maxZ) {
        maxZ = roadTransforms_[j][0].translate.z;
      }
    }
  }

  // チャンクが手前の最端（カメラ背後）を通り過ぎたら、一番奥に再配置
  float recycleThreshold =
      -static_cast<float>(kBackwardChunks_ + 1) * chunkLength_;
  for (int i = 0; i < kChunkCount_; i++) {
    if (!roadTransforms_[i].empty() &&
        roadTransforms_[i][0].translate.z < recycleThreshold) {
      float newChunkZ = maxZ + chunkLength_;
      RebuildChunkRow(i, targetLaneCount_, newChunkZ, view);
      maxZ = newChunkZ;
    }

    for (size_t laneIdx = 0; laneIdx < roadChunks_[i].size(); laneIdx++) {
      roadChunks_[i][laneIdx]->SetTransform(roadTransforms_[i][laneIdx]);
    }
  }

  // 1レーン移行時等に外れた外側レーンチャンクの落下更新
  float dt = Engine::kDefaultDeltaTime * timeScale;
  UpdateFallingChunks(view, currentScroll, dt);

  // 海に浮かぶ流氷・外部JSON配置背景物の更新（道路が停止中・カウントダウン中も海の潮の流れによって自然に流れる）
  float driftIceScroll = currentScroll;
  if ((baseScrollSpeed_ <= 0.0f ||
       driftIceScroll < bgLayout_.driftIceFlowSpeedWhenStopped * timeScale) &&
      isDriftIceFlowingWhenStopped_) {
    driftIceScroll = bgLayout_.driftIceFlowSpeedWhenStopped * timeScale;
  }
  UpdateDriftIce(view, driftIceScroll, timeScale);
  UpdatePlacedBackgroundObjects(view, driftIceScroll, timeScale);

  // アイテムのクールタイム減算（実時間・秒単位）
  for (auto &pair : itemCoolDowns_) {
    // スポーン停止中（ボス戦中やカメラ遷移中）はボスアイテムのクールタイムを減算しない
    if (pair.first == Obstacle::Type::BossItem && isSpawningPaused_) {
      continue;
    }
    if (pair.second.currentTimer > 0.0f) {
      pair.second.currentTimer -= dt;
      if (pair.second.currentTimer < 0.0f) {
        pair.second.currentTimer = 0.0f;
      }
    }
  }

  // 障害物・アイテムの定期生成
  distanceSinceLastSpawn_ += currentScroll;
  distanceSinceLastCameraItem_ += currentScroll;

  while (distanceSinceLastSpawn_ >= obstacleInterval_) {
    extraWaveSpacingDistance_ = 0.0f;
    // 奥の固定位置(チャンクの向こう側)に生成
    if (!isSpawningPaused_) {
      SpawnObstacles(spawnObstacleZ_);
    }
    distanceSinceLastSpawn_ -= obstacleInterval_;

    // 次回生成までの間隔を移動速度＋猶予フレームに基づいて動的に再計算
    CalculateNextObstacleInterval();
    if (extraWaveSpacingDistance_ > 0.0f) {
      obstacleInterval_ += extraWaveSpacingDistance_;
      extraWaveSpacingDistance_ = 0.0f;
    }
  }

  // 障害物の更新
  for (int i = 0; i < kMaxObstacles_; i++) {
    obstacles_[i]->StageUpdate(view, currentScroll);
  }

  // 1レーンモードのウェーブ突破カウント更新
  if (isOneLaneWaveSessionActive_) {
    for (int i = 0; i < kMaxObstacles_; i++) {
      if (obstacles_[i] && obstacles_[i]->IsOneLaneWave()) {
        bool passedPlayer =
            obstacles_[i]->GetTransform().translate.z < kOneLaneWavePassZ;
        bool clearedByAction =
            obstacles_[i]->GetIsHit() || !obstacles_[i]->GetIsActive();
        if (passedPlayer || clearedByAction) {
          obstacles_[i]->SetOneLaneWave(false);
          oneLaneClearedWaves_++;
        }
      }
    }
  }
}

void StageSettings::EditorUpdate(Matrix4x4 view, float waterTime) {
  if (waterTime >= 0.0f) {
    waterTime_ = waterTime;
  } else {
    waterTime_ += Engine::kDefaultDeltaTime;
  }

  if (isDirty_) {
    GenerateRoadChunks(view);
    isDirty_ = false;
  }

  // 海に浮かぶ流氷・外部配置背景物の更新（スクロールなしで揺れのみ更新）
  UpdateDriftIce(view, 0.0f, 1.0f);
  UpdatePlacedBackgroundObjects(view, 0.0f, 1.0f);

  // Editor中はスクロールさせないため、スピードを0として更新（WVPのみ更新させる）
  for (int i = 0; i < kMaxObstacles_; i++) {
    obstacles_[i]->StageUpdate(view, 0.0f);
  }
}

void StageSettings::Draw(class Draw &draw) {
#ifdef _USE_IMGUI
  if (showSpawnGizmo_) {
    LineRenderer *lineRenderer = draw.GetLineRenderer();
    if (lineRenderer) {
      float z = spawnObstacleZ_;
      int currentMinLane = GetMinLaneIndexAtZ(z);
      int currentMaxLane = GetMaxLaneIndexAtZ(z);
      float currentLaneWidth = GetEffectiveLaneWidthAtZ(z);

      float xLeft = (static_cast<float>(currentMinLane) - 0.5f) * currentLaneWidth;
      float xRight = (static_cast<float>(currentMaxLane) + 0.5f) * currentLaneWidth;
      float yGround = 0.05f;
      float yTop = 5.5f;

      Vector4 gateColor = {0.0f, 0.9f, 1.0f, 1.0f};      // シアン：スポーンゲート
      Vector4 subGateColor = {0.0f, 0.5f, 0.8f, 0.6f};

      // 外枠ゲート
      lineRenderer->AddLine({xLeft, yGround, z}, {xRight, yGround, z}, gateColor);
      lineRenderer->AddLine({xLeft, yTop, z}, {xRight, yTop, z}, gateColor);
      lineRenderer->AddLine({xLeft, yGround, z}, {xLeft, yTop, z}, gateColor);
      lineRenderer->AddLine({xRight, yGround, z}, {xRight, yTop, z}, gateColor);

      // 各レーンの中心線と高さ指標
      for (int lane = currentMinLane; lane <= currentMaxLane; lane++) {
        float x = static_cast<float>(lane) * currentLaneWidth;

        // レーン中心の縦線
        lineRenderer->AddLine({x, yGround, z}, {x, yTop, z}, subGateColor);

        // Low (木 / ジャンプ) 高さ: 緑
        lineRenderer->AddLine({x - 0.45f, spawnScript_.spawnYLow, z},
                              {x + 0.45f, spawnScript_.spawnYLow, z},
                              {0.2f, 1.0f, 0.3f, 1.0f});

        // High (アーチ / スライド) 高さ: 黄
        lineRenderer->AddLine({x - 0.45f, spawnScript_.spawnYHigh, z},
                              {x + 0.45f, spawnScript_.spawnYHigh, z},
                              {1.0f, 0.9f, 0.2f, 1.0f});

        // Wall (氷壁) 高さ: 赤橙
        lineRenderer->AddLine({x - 0.45f, spawnScript_.spawnYWall, z},
                              {x + 0.45f, spawnScript_.spawnYWall, z},
                              {1.0f, 0.4f, 0.1f, 1.0f});
      }

      // アイテムスポーンライン（オフセット手前）
      float itemZ = z + spawnScript_.itemSpawnZOffset;
      Vector4 itemColor = {1.0f, 0.84f, 0.0f, 0.8f}; // ゴールド
      lineRenderer->AddLine({xLeft, yGround, itemZ}, {xRight, yGround, itemZ}, itemColor);
      lineRenderer->AddLine({xLeft, spawnScript_.spawnYItem, itemZ}, {xRight, spawnScript_.spawnYItem, itemZ}, itemColor);
    }
  }
#endif
}

bool StageSettings::SpawnScriptedThreeLaneWave(
    float baseZ, int currentLaneCount, int currentMinLane,
    float currentLaneWidth, int bonusLane, Obstacle::Type itemType,
    const StageWavePattern *forcedWave) {
  const StageWavePattern *selectedWave = forcedWave;
  if (!selectedWave) {
    std::vector<const StageWavePattern *> candidates;
    float totalWeight = 0.0f;
    for (const auto &wave : spawnScript_.threeLaneWaves) {
      if (wave.rows.empty())
        continue;
      if (currentRunDistance_ < wave.minDistance)
        continue;
      if (wave.maxDistance > 0.0f && currentRunDistance_ > wave.maxDistance)
        continue;
      candidates.push_back(&wave);
      totalWeight += (std::max)(0.01f, wave.weight);
    }
    if (candidates.empty()) {
      return false;
    }

    float pick = RandFloat01() * totalWeight;
    float accum = 0.0f;
    selectedWave = candidates.back();
    for (const auto *w : candidates) {
      accum += (std::max)(0.01f, w->weight);
      if (pick <= accum) {
        selectedWave = w;
        break;
      }
    }
  }

  const bool mirror = selectedWave->allowMirror && (std::rand() % 2 == 1);
  lastSpawnedWaveId_ = selectedWave->id;
  lastSpawnedWaveName_ =
      selectedWave->name + (mirror ? " (反転)" : "");

  float maxRowExtraZ = 0.0f;
  bool itemPlaced = false;

  for (size_t rowIdx = 0; rowIdx < selectedWave->rows.size(); ++rowIdx) {
    const auto &row = selectedWave->rows[rowIdx];
    const float rowExtraZ =
        row.zOffset + row.intervalSteps * obstacleInterval_;
    if (rowExtraZ > maxRowExtraZ) {
      maxRowExtraZ = rowExtraZ;
    }
    const float rowZ = baseZ + rowExtraZ;

    // レーンごとのセル解決
    std::vector<SpawnCellType> resolved(static_cast<size_t>(currentLaneCount),
                                        SpawnCellType::None);
    int wallCount = 0;
    for (int i = 0; i < currentLaneCount; ++i) {
      int srcIdx = mirror ? (currentLaneCount - 1 - i) : i;
      SpawnCellType cell = SpawnCellType::None;
      if (srcIdx >= 0 && srcIdx < static_cast<int>(row.lanes.size())) {
        cell = row.lanes[static_cast<size_t>(srcIdx)];
      }
      if (cell == SpawnCellType::Random) {
        cell = static_cast<SpawnCellType>(std::rand() % 4);
      } else if (cell == SpawnCellType::RandomObstacle) {
        cell = static_cast<SpawnCellType>(1 + (std::rand() % 3));
      }
      resolved[static_cast<size_t>(i)] = cell;
      if (cell == SpawnCellType::Wall) {
        wallCount++;
      }
    }
    // 全レーンWallによる詰み防止ガード
    if (currentLaneCount > 1 && wallCount == currentLaneCount) {
      resolved[static_cast<size_t>(std::rand() % currentLaneCount)] =
          SpawnCellType::None;
    }

    // 先頭行でアイテムを配置
    int rowItemLane = -1;
    if (!itemPlaced && bonusLane != -1 && rowIdx == 0) {
      std::vector<int> obstacleLanes;
      for (int i = 0; i < currentLaneCount; ++i) {
        if (resolved[static_cast<size_t>(i)] != SpawnCellType::None) {
          obstacleLanes.push_back(i);
        }
      }
      rowItemLane = !obstacleLanes.empty()
                        ? obstacleLanes[std::rand() % obstacleLanes.size()]
                        : bonusLane;
      itemPlaced = true;
    }

    for (int i = 0; i < currentLaneCount; ++i) {
      const int lane = currentMinLane + i;
      const float x = static_cast<float>(lane) * currentLaneWidth;

      if (i == rowItemLane) {
        obstacles_[nextObstacleIndex_]->SetType(itemType);
        obstacles_[nextObstacleIndex_]->Spawn(
            x, spawnScript_.spawnYItem, rowZ + spawnScript_.itemSpawnZOffset);
        nextObstacleIndex_ = (nextObstacleIndex_ + 1) % kMaxObstacles_;
      }

      const SpawnCellType cell = resolved[static_cast<size_t>(i)];
      if (cell == SpawnCellType::None) {
        continue;
      }

      Obstacle::Type obsType = Obstacle::Type::Low;
      if (cell == SpawnCellType::Low) {
        obsType = Obstacle::Type::Low;
      } else if (cell == SpawnCellType::High) {
        obsType = Obstacle::Type::High;
      } else if (cell == SpawnCellType::Wall) {
        obsType = Obstacle::Type::Wall;
      } else if (cell == SpawnCellType::Bonus) {
        obsType = Obstacle::Type::Bonus;
      }

      obstacles_[nextObstacleIndex_]->SetType(obsType);
      obstacles_[nextObstacleIndex_]->Spawn(x, GetSpawnYForObstacle(obsType),
                                            rowZ);
      nextObstacleIndex_ = (nextObstacleIndex_ + 1) % kMaxObstacles_;
    }
  }

  extraWaveSpacingDistance_ = maxRowExtraZ;
  return true;
}

void StageSettings::SpawnObstacles(float z) {
  int currentLaneCount = GetLaneCountAtZ(z);
  int currentMinLane = GetMinLaneIndexAtZ(z);
  float currentLaneWidth = GetEffectiveLaneWidthAtZ(z);

  // 1レーンウェーブ管理中：規定ウェーブ数を生成済み、または1レーン床が未到達なら追加スポーンしない
  if (isOneLaneWaveSessionActive_) {
    if (currentLaneCount != 1 || oneLaneSpawnedWaves_ >= oneLaneTotalWaves_) {
      return;
    }
  }

  // === 狭まる区間の専用処理 ===
  if (isNarrowingSection_ && currentLaneCount == 3) {
    // 左右レーンに GuideFloor を配置する
    obstacles_[nextObstacleIndex_]->SetType(Obstacle::Type::GuideFloor);
    obstacles_[nextObstacleIndex_]->Spawn(
        -currentLaneWidth, spawnScript_.spawnYGuideFloor, z);
    nextObstacleIndex_ = (nextObstacleIndex_ + 1) % kMaxObstacles_;

    obstacles_[nextObstacleIndex_]->SetType(Obstacle::Type::GuideFloor);
    obstacles_[nextObstacleIndex_]->Spawn(
        currentLaneWidth, spawnScript_.spawnYGuideFloor, z);
    nextObstacleIndex_ = (nextObstacleIndex_ + 1) % kMaxObstacles_;

    consecutiveNoSpawnCount_ =
        0; // 障害物が配置されたため連続空ウェーブをリセット
    return;
  }
  // =============================

  // === 時々障害物が出ない（空ウェーブ/安全区間）判定 ===
  bool isEmptyWave = false; // 障害物を一切生成しない空ウェーブフラグ
  // 1レーン時は障害物が少なくなるのを防ぐため、空ウェーブを発生させない
  if (currentLaneCount > 1 && consecutiveNoSpawnCount_ < maxConsecutiveNoSpawn_) {
    int roll = std::rand() % 100; // 0〜99の乱数
    int chancePercent =
        static_cast<int>(noSpawnChance_ * 100.0f); // 確率をパーセンテージに変換
    if (roll < chancePercent) {
      isEmptyWave = true;
      consecutiveNoSpawnCount_++; // 連続空ウェーブ回数をカウント
    } else {
      consecutiveNoSpawnCount_ = 0; // 障害物が出るためリセット
    }
  } else {
    consecutiveNoSpawnCount_ = 0; // 連続上限または1レーンのためリセット
  }

  // たまにボーナスまたはアイテムを配置する（各アイテムのクールタイムを考慮）
  int bonusLane =
      -1; // ボーナスまたはアイテムを配置するレーン番号（-1は配置なし）
  Obstacle::Type itemType = Obstacle::Type::Bonus; // アイテムの種類
  if (currentLaneCount > 1) {
    int roll = std::rand() % 100;
    int spawnPercent = static_cast<int>(itemSpawnChance_ * 100.0f);
    if (roll < spawnPercent) {
      // クールタイムが終了している（currentTimer <=
      // 0.0f）アイテムを候補として収集
      std::vector<Obstacle::Type> availableItems;
      for (const auto &pair : itemCoolDowns_) {
        // 1レーン時はCameraItemは除外
        if (currentLaneCount == 1 && pair.first == Obstacle::Type::CameraItem) {
          continue;
        }
        if (pair.second.currentTimer <= 0.0f) {
          availableItems.push_back(pair.first);
        }
      }

      // 候補が存在する場合のみアイテムを配置
      if (!availableItems.empty()) {
        bonusLane = std::rand() % currentLaneCount;
        int selectedIndex = std::rand() % availableItems.size();
        itemType = availableItems[selectedIndex];

        // 選ばれたアイテムのクールタイムを再設定（カウントダウン開始）
        itemCoolDowns_[itemType].currentTimer =
            itemCoolDowns_[itemType].duration;
      }
    }
  } else if (currentLaneCount == 1) {
    // 1レーン時は外部スクリプト設定の確率でボーナス配置
    int roll = std::rand() % 100;
    if (roll < spawnScript_.oneLaneBonusChancePercent) {
      bonusLane = 0;
      itemType = Obstacle::Type::Bonus;
    }
  }

  // 空ウェーブの場合は障害物を配置せず、アイテムのみ生成（または完全な安全区間）
  if (isEmptyWave) {
    lastSpawnedWaveId_ = "empty_wave";
    lastSpawnedWaveName_ = "安全区間 (空ウェーブ)";
    if (bonusLane != -1) {
      int lane = currentMinLane + bonusLane; // アイテム配置対象のレーン番号
      float x =
          static_cast<float>(lane) * currentLaneWidth; // レーンのワールドX座標
      obstacles_[nextObstacleIndex_]->SetType(itemType);
      obstacles_[nextObstacleIndex_]->Spawn(
          x, spawnScript_.spawnYItem, z + spawnScript_.itemSpawnZOffset);
      nextObstacleIndex_ = (nextObstacleIndex_ + 1) % kMaxObstacles_;
    }
    return; // 障害物は出さずに終了
  }

  // === 3レーン外部出現スクリプト（StageSpawnScript.json）による制御 ===
  if (currentLaneCount > 1 && spawnScript_.useScriptedWaves &&
      !spawnScript_.threeLaneWaves.empty() &&
      RandFloat01() < spawnScript_.scriptedWaveChance) {
    if (SpawnScriptedThreeLaneWave(z, currentLaneCount, currentMinLane,
                                   currentLaneWidth, bonusLane, itemType)) {
      return;
    }
  }

  // === フォールバックランダム生成 / 1レーンシーケンス生成 ===
  std::vector<int> laneSpawns(currentLaneCount);
  int wallCount = 0;
  int noneCount = 0;

  if (currentLaneCount == 1) {
    // 1レーン時は外部スクリプトの oneLaneSequence に従って生成
    lastSpawnedWaveId_ = "one_lane_script";
    lastSpawnedWaveName_ = "1レーン外部シーケンス";
    if (!spawnScript_.oneLaneSequence.empty()) {
      const auto &entry =
          spawnScript_.oneLaneSequence[oneLaneScriptCursor_ %
                                       spawnScript_.oneLaneSequence.size()];
      oneLaneScriptCursor_++;
      if (entry.type == SpawnCellType::High) {
        laneSpawns[0] = 2;
      } else if (entry.type == SpawnCellType::Low) {
        laneSpawns[0] = 1;
      } else {
        laneSpawns[0] = 1 + (std::rand() % 2);
      }
    } else {
      laneSpawns[0] = 1 + (std::rand() % 2);
    }
  } else {
    lastSpawnedWaveId_ = "procedural_random";
    lastSpawnedWaveName_ = "プロシージャルランダム";
    for (int i = 0; i < currentLaneCount; i++) {
      laneSpawns[i] = std::rand() % 4; // 0~3
      if (laneSpawns[i] == 3) {
        wallCount++;
      } else if (laneSpawns[i] == 0) {
        noneCount++;
      }
    }

    // すべて「何もない(None)」の場合は、最低1つの障害物を配置する
    if (noneCount == currentLaneCount) {
      int changeIndex = std::rand() % currentLaneCount;
      laneSpawns[changeIndex] = 1 + (std::rand() % 3); // 1, 2, 3 のどれか
    }

    // noneCountの処理でWallが増えた可能性があるのでwallCountを再計算
    wallCount = 0;
    for (int i = 0; i < currentLaneCount; i++) {
      if (laneSpawns[i] == 3) {
        wallCount++;
      }
    }

    // 全てWallの場合は1つを確実に通れるようにする
    if (wallCount == currentLaneCount) {
      int changeIndex = std::rand() % currentLaneCount;
      laneSpawns[changeIndex] = 0;
    }
  }

  // ボーナス配置時に障害物があるレーンを優先する処理（通常ウェーブ時）
  if (bonusLane != -1) {
    std::vector<int> obstacleLanes; // 障害物が存在するレーンのリスト
    for (int i = 0; i < currentLaneCount; i++) {
      if (laneSpawns[i] != 0) {
        obstacleLanes.push_back(i);
      }
    }
    if (!obstacleLanes.empty()) {
      bonusLane = obstacleLanes[std::rand() % obstacleLanes.size()];
    }
  }

  // 決定した内容で各レーンに生成
  for (int i = 0; i < currentLaneCount; i++) {
    if (laneSpawns[i] == 0 && i != bonusLane)
      continue; // None 且つ ボーナスも無いならスキップ

    int lane = currentMinLane + i; // レーンインデックス（-1, 0, 1）
    float x = static_cast<float>(lane) * currentLaneWidth; // レーンのX座標

    // ボーナスまたはアイテムの生成（障害物の手前に配置）
    if (i == bonusLane) {
      obstacles_[nextObstacleIndex_]->SetType(itemType);
      obstacles_[nextObstacleIndex_]->Spawn(
          x, spawnScript_.spawnYItem, z + spawnScript_.itemSpawnZOffset);
      nextObstacleIndex_ = (nextObstacleIndex_ + 1) % kMaxObstacles_;
    }

    // 障害物の生成
    if (laneSpawns[i] != 0) {
      const Obstacle::Type obsType =
          (laneSpawns[i] == 1)
              ? Obstacle::Type::Low
              : ((laneSpawns[i] == 2) ? Obstacle::Type::High
                                      : Obstacle::Type::Wall);

      // 障害物のタイプを設定して配置
      obstacles_[nextObstacleIndex_]->SetType(obsType);
      obstacles_[nextObstacleIndex_]->Spawn(x, GetSpawnYForObstacle(obsType), z);

      if (currentLaneCount == 1 && isOneLaneWaveSessionActive_) {
        obstacles_[nextObstacleIndex_]->SetOneLaneWave(true);
        oneLaneSpawnedWaves_++;
      }

      // 次のインデックスへ（リングバッファ的に使う）
      nextObstacleIndex_ = (nextObstacleIndex_ + 1) % kMaxObstacles_;
    }
  }
}

void StageSettings::ClearObstacles(float safeDistance) {
  // 画面内および奥の障害物を全て非アクティブにしてクリアにする
  for (int i = 0; i < kMaxObstacles_; i++) {
    if (obstacles_[i]) {
      obstacles_[i]->Deactivate();
    }
  }
  nextObstacleIndex_ = 0;
  oneLaneSpawnedWaves_ = 0;
  oneLaneClearedWaves_ = 0;

  // ゲーム開始直後に安全に走れる助走区間（約15m）を設ける
  distanceSinceLastSpawn_ = -safeDistance;
  distanceSinceLastCameraItem_ = 0.0f;

  CalculateNextObstacleInterval();

  // アイテムのクールタイムを開始時用に設定（出現スクリプトJSONから反映）
  auto getInitCd = [this](Obstacle::Type t, float fallback) -> float {
    auto it = spawnScript_.itemInitialCooldowns.find(t);
    return (it != spawnScript_.itemInitialCooldowns.end()) ? it->second
                                                           : fallback;
  };
  itemCoolDowns_[Obstacle::Type::Bonus].currentTimer =
      getInitCd(Obstacle::Type::Bonus, 0.0f);
  itemCoolDowns_[Obstacle::Type::BarrierItem].currentTimer =
      getInitCd(Obstacle::Type::BarrierItem, 0.0f);
  itemCoolDowns_[Obstacle::Type::ClearItem].currentTimer =
      getInitCd(Obstacle::Type::ClearItem, 0.0f);
  itemCoolDowns_[Obstacle::Type::CameraItem].currentTimer =
      getInitCd(Obstacle::Type::CameraItem, kCameraInitialCooldown);
  itemCoolDowns_[Obstacle::Type::BossItem].currentTimer =
      getInitCd(Obstacle::Type::BossItem, kBossInitialCooldown);
}

void StageSettings::Reset() {
  ClearFallingChunks();
  isGameOver_ = false;
  isNarrowingSection_ = false;
  isSpawningPaused_ = false;
  isOneLaneWaveSessionActive_ = false;
  oneLaneSpawnedWaves_ = 0;
  oneLaneClearedWaves_ = 0;
  oneLaneScriptCursor_ = 0;
  extraWaveSpacingDistance_ = 0.0f;
  currentRunDistance_ = 0.0f;

  consecutiveNoSpawnCount_ = 0; // 連続空ウェーブ回数をリセット

  // スクロール速度を初期値にリセット
  scrollSpeed_ = baseScrollSpeed_;

  // 初回生成間隔の計算
  CalculateNextObstacleInterval();

  // 道路チャンクの位置をリセット
  targetLaneCount_ = kDefaultLaneCount;
  laneCount_ = kDefaultLaneCount;
  minLaneIndex_ = kDefaultMinLaneIndex;
  maxLaneIndex_ = kDefaultMaxLaneIndex;
  chunkRowInfos_.resize(kChunkCount_);
  for (int i = 0; i < kChunkCount_; i++) {
    float z = static_cast<float>(i - kBackwardChunks_) * chunkLength_;
    RebuildChunkRow(i, kDefaultLaneCount, z, IdentityMatrix());
  }

  // 海に浮かぶ流氷・外部JSON配置背景物のリセット
  ResetDriftIce();
  ResetPlacedBackgroundObjects();

  // 障害物を全て非アクティブに
  for (int i = 0; i < kMaxObstacles_; i++) {
    obstacles_[i]->Deactivate();
  }
  nextObstacleIndex_ = 0;
  // リセット後も間を空けずすぐに障害物が出現するように設定
  distanceSinceLastSpawn_ = (std::max)(
      0.0f, obstacleInterval_ - spawnScript_.resetSpawnLeadDistance);
  distanceSinceLastCameraItem_ = 0.0f;

  // アイテムのクールタイムをリセット（秒単位）
  auto getInitCd = [this](Obstacle::Type t, float fallback) -> float {
    auto it = spawnScript_.itemInitialCooldowns.find(t);
    return (it != spawnScript_.itemInitialCooldowns.end()) ? it->second
                                                           : fallback;
  };
  itemCoolDowns_[Obstacle::Type::Bonus].currentTimer =
      getInitCd(Obstacle::Type::Bonus, 0.0f);
  itemCoolDowns_[Obstacle::Type::BarrierItem].currentTimer =
      getInitCd(Obstacle::Type::BarrierItem, 0.0f);
  itemCoolDowns_[Obstacle::Type::ClearItem].currentTimer =
      getInitCd(Obstacle::Type::ClearItem, 0.0f);
  itemCoolDowns_[Obstacle::Type::CameraItem].currentTimer =
      getInitCd(Obstacle::Type::CameraItem, kCameraInitialCooldown);
  itemCoolDowns_[Obstacle::Type::BossItem].currentTimer =
      getInitCd(Obstacle::Type::BossItem, kBossInitialCooldown);
}

float StageSettings::GetItemCoolDownDuration(Obstacle::Type type) const {
  auto it = itemCoolDowns_.find(type);
  if (it != itemCoolDowns_.end()) {
    return it->second.duration;
  }
  return 0.0f;
}

void StageSettings::SetItemCoolDownDuration(Obstacle::Type type,
                                            float duration) {
  itemCoolDowns_[type].duration = (std::max)(0.0f, duration);
}

float StageSettings::GetItemCoolDownTimer(Obstacle::Type type) const {
  auto it = itemCoolDowns_.find(type);
  if (it != itemCoolDowns_.end()) {
    return it->second.currentTimer;
  }
  return 0.0f;
}

void StageSettings::SetItemCoolDownTimer(Obstacle::Type type, float timer) {
  itemCoolDowns_[type].currentTimer = (std::max)(0.0f, timer);
}

bool StageSettings::IsItemCoolDownReady(Obstacle::Type type) const {
  auto it = itemCoolDowns_.find(type);
  if (it != itemCoolDowns_.end()) {
    return it->second.currentTimer <= 0.0f;
  }
  return true;
}

#ifdef _USE_IMGUI

void StageSettings::ImGui() {
  // ステージデバッグパネル
  if (ImGui::CollapsingHeader("ステージ設定デバッグ (Stage Settings)")) {
    int currentLane = GetLaneCount();
    ImGui::Text("現在レーン (プレイヤー位置): %d", currentLane);

    int targetLane = GetTargetLaneCount();
    if (ImGui::SliderInt("目標レーン数", &targetLane, 1, 11)) {
      SetLaneCount(targetLane);
    }

    float laneWidth = GetLaneWidth();
    if (ImGui::SliderFloat("レーン幅", &laneWidth, 1.0f, 10.0f)) {
      SetLaneWidth(laneWidth);
    }

    float oneLaneMult = GetOneLaneWidthMultiplier();
    if (ImGui::SliderFloat("1レーン時幅倍率", &oneLaneMult, 1.0f,
                           3.0f, "%.2f")) {
      SetOneLaneWidthMultiplier(oneLaneMult);
    }

    float baseSpeed = GetBaseScrollSpeed();
    if (ImGui::SliderFloat("基本スクロール速度", &baseSpeed, 0.0f, 1.0f)) {
      SetBaseScrollSpeed(baseSpeed);
    }

    float maxSpeed = GetMaxScrollSpeed();
    if (ImGui::SliderFloat("最高スクロール速度", &maxSpeed, baseSpeed, 2.0f)) {
      SetMaxScrollSpeed(maxSpeed);
    }

    float accel = GetScrollAcceleration();
    if (ImGui::SliderFloat("スクロール加速度", &accel, 0.0f, 0.01f)) {
      SetScrollAcceleration(accel);
    }

    float minDistance = GetMinObstacleDistance();
    float maxDistance = GetMaxObstacleDistance();
    if (ImGui::SliderFloat("最小障害物間隔", &minDistance, 3.0f, 30.0f,
                           "%.1f m")) {
      if (minDistance > maxDistance)
        maxDistance = minDistance;
      SetMinObstacleDistance(minDistance);
      SetMaxObstacleDistance(maxDistance);
    }
    if (ImGui::SliderFloat("最大障害物間隔", &maxDistance, 5.0f, 60.0f,
                           "%.1f m")) {
      if (maxDistance < minDistance)
        minDistance = maxDistance;
      SetMinObstacleDistance(minDistance);
      SetMaxObstacleDistance(maxDistance);
    }

    float oneLaneIntervalMult = GetOneLaneObstacleIntervalMultiplier();
    if (ImGui::SliderFloat("1レーン時障害物間隔倍率", &oneLaneIntervalMult,
                           0.5f, 3.0f, "%.2fx")) {
      SetOneLaneObstacleIntervalMultiplier(oneLaneIntervalMult);
      CalculateNextObstacleInterval();
    }

    int oneLaneTotalWaves = GetOneLaneTotalWaves();
    if (ImGui::SliderInt("1レーン終了ウェーブ数", &oneLaneTotalWaves, 1, 30,
                         "%d ウェーブ")) {
      SetOneLaneTotalWaves(oneLaneTotalWaves);
    }
    if (isOneLaneWaveSessionActive_) {
      ImGui::Text("  1レーン進行状況: 突破 %d / %d (生成済 %d)",
                  oneLaneClearedWaves_, oneLaneTotalWaves_,
                  oneLaneSpawnedWaves_);
    }

    float baseActionFrames = GetBaseActionFrames();
    if (ImGui::SliderFloat("基本アクション所要フレーム", &baseActionFrames, 0.0f,
                           60.0f, "%.0f f")) {
      SetBaseActionFrames(baseActionFrames);
    }

    float minGrace = GetMinGraceFrames();
    float maxGrace = GetMaxGraceFrames();
    if (ImGui::SliderFloat("最小猶予フレーム", &minGrace, 5.0f, 60.0f,
                           "%.0f f")) {
      if (minGrace > maxGrace)
        maxGrace = minGrace;
      SetMinGraceFrames(minGrace);
      SetMaxGraceFrames(maxGrace);
    }
    if (ImGui::SliderFloat("最大猶予フレーム", &maxGrace, 5.0f, 80.0f,
                           "%.0f f")) {
      if (maxGrace < minGrace)
        minGrace = maxGrace;
      SetMinGraceFrames(minGrace);
      SetMaxGraceFrames(maxGrace);
    }

    float noSpawnChance = GetNoSpawnChance() * 100.0f;
    if (ImGui::SliderFloat("障害物スキップ確率 (%)", &noSpawnChance, 0.0f, 30.0f,
                           "%.1f %%")) {
      SetNoSpawnChance(noSpawnChance / 100.0f);
    }

    float currentSpeed = GetScrollSpeed();
    float curInterval = GetObstacleInterval();
    float estFrames =
        currentSpeed > 0.0f ? (curInterval / currentSpeed) : 0.0f;
    ImGui::Text("次回スポーン間隔: %.1f m (約 %.0f フレーム / %.2f 秒)",
                curInterval, estFrames, estFrames / 60.0f);
    ImGui::Text("回避可能間隔範囲: %.1f m 〜 %.1f m", minDistance, maxDistance);
    if (ImGui::SliderFloat("障害物スポーンZ距離", &spawnObstacleZ_, 20.0f, 160.0f, "%.1f m")) {
    }
    ImGui::Text("デスポーンZ: %.1f m (プール上限: %d)",
                Obstacle::kPlayerObstacleDespawnZ, kMaxObstacles_);

    Vector4 roadColor = GetRoadColor();
    float roadColorArr[4] = {roadColor.x, roadColor.y, roadColor.z,
                             roadColor.w};
    if (ImGui::ColorEdit4("地面の色 (Ground Color)", roadColorArr)) {
      SetRoadColor({roadColorArr[0], roadColorArr[1],
                    roadColorArr[2], roadColorArr[3]});
    }
    bool roadLighting = GetRoadLighting();
    if (ImGui::Checkbox("地面ライティングを有効化", &roadLighting)) {
      SetRoadLighting(roadLighting);
    }
    ImGui::SameLine();
    bool obsLighting = GetObstacleLighting();
    if (ImGui::Checkbox("障害物ライティングを有効化", &obsLighting)) {
      SetObstacleLighting(obsLighting);
    }
    ImGui::SameLine();
    bool obsReflect = GetObstacleEnvironmentReflection();
    if (ImGui::Checkbox("障害物鏡面反射を有効化", &obsReflect)) {
      SetObstacleEnvironmentReflection(obsReflect);
    }
    if (obsReflect) {
      float coeff = GetObstacleEnvironmentCoefficient();
      if (ImGui::SliderFloat("障害物鏡面反射強度", &coeff, 0.0f, 1.0f, "%.2f")) {
        SetObstacleEnvironmentCoefficient(coeff);
      }
    }

    bool driftIceEnabled = GetDriftIceEnabled();
    if (ImGui::Checkbox("流氷を有効化 (Drift Ice)", &driftIceEnabled)) {
      SetDriftIceEnabled(driftIceEnabled);
    }
    if (driftIceEnabled) {
      Vector4 driftIceColor = GetDriftIceColor();
      float driftIceColorArr[4] = {driftIceColor.x, driftIceColor.y,
                                   driftIceColor.z, driftIceColor.w};
      if (ImGui::ColorEdit4("流氷の色", driftIceColorArr)) {
        SetDriftIceColor(
            {driftIceColorArr[0], driftIceColorArr[1], driftIceColorArr[2],
             driftIceColorArr[3]});
      }
      float bobbingScale = GetDriftIceBobbingScale();
      if (ImGui::SliderFloat("流氷の揺れ幅",
                             &bobbingScale, 0.0f, 3.0f, "%.2f")) {
        SetDriftIceBobbingScale(bobbingScale);
      }
      float bobbingSpeed = GetDriftIceBobbingSpeedScale();
      if (ImGui::SliderFloat("流氷の揺れ速度",
                             &bobbingSpeed, 0.0f, 3.0f, "%.2f")) {
        SetDriftIceBobbingSpeedScale(bobbingSpeed);
      }
      float sizeScale = GetDriftIceSizeScale();
      if (ImGui::SliderFloat("流氷の大きさ倍率", &sizeScale,
                             0.1f, 3.0f, "%.2f")) {
        SetDriftIceSizeScale(sizeScale);
      }
      float thicknessScale = GetDriftIceThicknessScale();
      if (ImGui::SliderFloat("流氷の厚み (縦の太さ)",
                             &thicknessScale, 0.5f, 6.0f, "%.2f")) {
        SetDriftIceThicknessScale(thicknessScale);
      }
      float heightOffset = GetDriftIceHeightOffset();
      if (ImGui::SliderFloat("流氷の浮遊高度", &heightOffset,
                             -1.0f, 5.0f, "%.2f m")) {
        SetDriftIceHeightOffset(heightOffset);
      }
      float distOffset = GetDriftIceDistanceOffset();
      if (ImGui::SliderFloat("流氷の配置間隔 (地面からの距離)",
                             &distOffset, 0.0f, 20.0f, "%.1f m")) {
        SetDriftIceDistanceOffset(distOffset);
      }
      bool lighting = GetDriftIceLighting();
      if (ImGui::Checkbox("流氷ライティングを有効化", &lighting)) {
        SetDriftIceLighting(lighting);
      }
      float sealSpin = GetBabySealSpinSpeed();
      if (ImGui::SliderFloat("アザラシ回転速度",
                             &sealSpin, 0.0f, 10.0f, "%.1f rad/s")) {
        SetBabySealSpinSpeed(sealSpin);
      }
    }

    ImGui::Separator();
    ImGui::Text("後方道路チャンク数: %d 個 (-%.0f m)",
                GetBackwardChunks(),
                static_cast<float>(GetBackwardChunks()) * GetChunkLength());
    float waterForwardExt = GetWaterForwardExtension();
    if (ImGui::SliderFloat("水面・前方拡張距離 (波奥)",
                           &waterForwardExt, 50.0f, 1200.0f, "%.0f m")) {
      SetWaterForwardExtension(waterForwardExt);
    }
    float waterBackwardExt = GetWaterBackwardExtension();
    if (ImGui::SliderFloat("水面・後方拡張距離 (波手前)",
                           &waterBackwardExt, 50.0f, 800.0f, "%.0f m")) {
      SetWaterBackwardExtension(waterBackwardExt);
    }
    float waterWidthScale = GetWaterWidthScale();
    if (ImGui::SliderFloat("水面・横幅スケール", &waterWidthScale,
                           50.0f, 400.0f, "%.0f m")) {
      SetWaterWidthScale(waterWidthScale);
    }
  }

  // 外部データ制御（出現スクリプト＆背景配置・Blender JSON）
  if (ImGui::CollapsingHeader(
          "外部ファイル制御 (Spawn Script & Background/Blender JSON)",
          ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::TextColored(ImVec4(0.3f, 0.9f, 1.0f, 1.0f),
                       "[ 敵・障害物 出現スクリプト (StageSpawnScript.json) ]");
    ImGui::Checkbox("外部出現スクリプトを使用", &spawnScript_.useScriptedWaves);
    float scriptPct = spawnScript_.scriptedWaveChance * 100.0f;
    if (ImGui::SliderFloat("スクリプトウェーブ採用率 (%)", &scriptPct, 0.0f,
                           100.0f, "%.0f %%")) {
      spawnScript_.scriptedWaveChance = scriptPct / 100.0f;
    }
    ImGui::Text("登録3レーンウェーブ数: %zu | 1レーン手順数: %zu | 走行距離: %.1f m",
                spawnScript_.threeLaneWaves.size(),
                spawnScript_.oneLaneSequence.size(), currentRunDistance_);
    ImGui::Text("直近スポーンウェーブ: %s [%s]",
                lastSpawnedWaveName_.c_str(), lastSpawnedWaveId_.c_str());
    if (ImGui::Button("出現スクリプトを再読込 (StageSpawnScript.json)")) {
      LoadSpawnScriptFromJson();
    }

    if (ImGui::TreeNode("スクリプトウェーブ即時テスト生成")) {
      for (size_t i = 0; i < spawnScript_.threeLaneWaves.size(); ++i) {
        const auto &w = spawnScript_.threeLaneWaves[i];
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::SmallButton(w.name.c_str())) {
          int lc = GetLaneCountAtZ(spawnObstacleZ_);
          int minL = GetMinLaneIndexAtZ(spawnObstacleZ_);
          float lw = GetEffectiveLaneWidthAtZ(spawnObstacleZ_);
          SpawnScriptedThreeLaneWave(spawnObstacleZ_, lc, minL, lw, -1,
                                     Obstacle::Type::Bonus, &w);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("(%s / 解放%.0fm〜)", w.id.c_str(), w.minDistance);
        ImGui::PopID();
      }
      ImGui::TreePop();
    }

    ImGui::Separator();
    ImGui::TextColored(
        ImVec4(0.3f, 0.9f, 1.0f, 1.0f),
        "[ 背景物配置・Blender出力JSON (StageBackgroundLayout.json) ]");
    ImGui::Text("流氷ジェネレータ数: %zu | 外部/Blender配置背景物: %zu 個 | 波レイヤー: %zu",
                driftIces_.size(), placedBgProps_.size(),
                bgLayout_.oceanWaves.size());
    if (ImGui::Button(
            "背景配置・Blender JSONを再読込 (StageBackgroundLayout.json)")) {
      LoadBackgroundLayoutFromJson();
    }
  }

  // 障害物スポーン地点・状況モニター
  if (ImGui::CollapsingHeader("Obstacle Spawn & Monitor (障害物スポーン地点・状況)",
                              ImGuiTreeNodeFlags_DefaultOpen)) {
    float currentSpeed = GetScrollSpeed();

    // 1. スポーン地点の位置・設定
    ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "[ スポーン地点の位置・設定 ]");
    ImGui::SliderFloat("Spawn Distance Z (奥の生成距離)", &spawnObstacleZ_,
                       20.0f, 160.0f, "%.1f m");
    ImGui::Text("プリセット:");
    struct SpawnDistPreset {
      const char *label;
      float z;
    };
    static constexpr SpawnDistPreset kSpawnDistPresets[] = {
        {"50m", 50.0f},
        {"80m", 80.0f},
        {"105m(標準)", kDefaultSpawnObstacleZ},
        {"130m", 130.0f},
    };
    for (const auto &preset : kSpawnDistPresets) {
      ImGui::SameLine();
      if (ImGui::SmallButton(preset.label)) {
        spawnObstacleZ_ = preset.z;
      }
    }

    float framesToPlayer = currentSpeed > 0.0f ? (spawnObstacleZ_ / currentSpeed) : 0.0f;
    ImGui::Text("スポーン位置: Z = +%.1f m (プレイヤーから前方 %.1f m)", spawnObstacleZ_, spawnObstacleZ_);
    ImGui::Text("到達予測時間: 約 %.0f フレーム (%.2f 秒) [@ 速度 %.3f]",
                framesToPlayer, framesToPlayer / 60.0f, currentSpeed);

    ImGui::Checkbox("3Dビューにスポーンゲート・マーカーを描画 (Show 3D Spawn Gate)",
                    &showSpawnGizmo_);
    if (showSpawnGizmo_) {
      ImGui::TextDisabled("  シアン: 外枠ゲート | 緑: Low(2.5m) | 黄: High(4.6m) | 赤橙: Wall(3.5m) | 金: アイテム");
    }

    ImGui::Separator();

    // 2. 各レーンのスポーン座標 (X, Y, Z)
    ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "[ 各レーンのスポーン座標 (Z = +%.1f m) ]", spawnObstacleZ_);
    int currentLaneCount = GetLaneCountAtZ(spawnObstacleZ_);
    int currentMinLane = GetMinLaneIndexAtZ(spawnObstacleZ_);
    int currentMaxLane = GetMaxLaneIndexAtZ(spawnObstacleZ_);
    float currentLaneWidth = GetEffectiveLaneWidthAtZ(spawnObstacleZ_);

    ImGui::Text("レーン数: %d | レーン幅: %.2f m (範囲: %d 〜 %d)",
                currentLaneCount, currentLaneWidth, currentMinLane, currentMaxLane);

    if (ImGui::BeginTable("SpawnPointsTable", 6,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn("レーン", ImGuiTableColumnFlags_WidthFixed, 80.0f);
      ImGui::TableSetupColumn("World X", ImGuiTableColumnFlags_WidthFixed, 80.0f);
      ImGui::TableSetupColumn("Low(木/飛越)", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableSetupColumn("High(氷/潜り)", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableSetupColumn("Wall(氷壁/回避)", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableSetupColumn("Item(アイテム)", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableHeadersRow();

      for (int lane = currentMinLane; lane <= currentMaxLane; lane++) {
        ImGui::TableNextRow();
        float x = static_cast<float>(lane) * currentLaneWidth;

        ImGui::TableSetColumnIndex(0);
        static constexpr const char *kLaneDirLabels[3] = {"左", "中央", "右"};
        const int dirIdx = (lane < 0) ? 0 : ((lane > 0) ? 2 : 1);
        ImGui::Text("%s (%+d)", kLaneDirLabels[dirIdx], lane);

        ImGui::TableSetColumnIndex(1);
        ImGui::Text("%+.2f m", x);

        ImGui::TableSetColumnIndex(2);
        ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.3f, 1.0f), "Y=%.2fm", kObstacleSpawnYLow);

        ImGui::TableSetColumnIndex(3);
        ImGui::TextColored(ImVec4(1.0f, 0.9f, 0.2f, 1.0f), "Y=%.2fm", kObstacleSpawnYHigh);

        ImGui::TableSetColumnIndex(4);
        ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.1f, 1.0f), "Y=%.2fm", kObstacleSpawnYWall);

        ImGui::TableSetColumnIndex(5);
        ImGui::TextColored(ImVec4(1.0f, 0.84f, 0.0f, 1.0f), "Y=%.2fm (Z%+.1fm)",
                           kItemSpawnY, kItemSpawnZOffset);
      }
      ImGui::EndTable();
    }

    ImGui::Separator();

    // 3. 次回スポーン進行度・タイミング
    ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "[ 次回スポーン進行度 ]");
    if (isSpawningPaused_) {
      ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "状態: 一時停止中 (PAUSED)");
    } else {
      ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.4f, 1.0f), "状態: スポーン稼働中 (ACTIVE)");
    }

    float remainingDist = (std::max)(0.0f, obstacleInterval_ - distanceSinceLastSpawn_);
    float remFrames = currentSpeed > 0.0f ? (remainingDist / currentSpeed) : 0.0f;
    float remSec = remFrames / 60.0f;

    if (distanceSinceLastSpawn_ < 0.0f) {
      ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f),
                         "助走区間中: 残り %.1f m 走行後に通常スポーン開始",
                         -distanceSinceLastSpawn_);
    } else {
      float progress = (obstacleInterval_ > 0.0f)
                           ? (distanceSinceLastSpawn_ / obstacleInterval_)
                           : 0.0f;
      if (progress < 0.0f) progress = 0.0f;
      if (progress > 1.0f) progress = 1.0f;

      char progressBuf[96];
      snprintf(progressBuf, sizeof(progressBuf),
               "次回まで: %.1f m / %.1f m (約 %.0f f / %.2f s)",
               remainingDist, obstacleInterval_, remFrames, remSec);
      ImGui::ProgressBar(progress, ImVec2(-1, 0), progressBuf);
    }

    // 4. スポーン操作・テスト
    if (ImGui::Button("今すぐスポーン実行 (Spawn Now)")) {
      SpawnObstacles(spawnObstacleZ_);
    }
    ImGui::SameLine();
    if (ImGui::Button(isSpawningPaused_ ? "スポーン再開 (Resume)" : "一時停止 (Pause)")) {
      isSpawningPaused_ = !isSpawningPaused_;
    }
    ImGui::SameLine();
    if (ImGui::Button("全障害物を消去 (Clear All)")) {
      ClearObstacles();
    }

    ImGui::Separator();

    // 5. 出現中の障害物一覧
    int activeCount = 0;
    for (int i = 0; i < kMaxObstacles_; i++) {
      if (obstacles_[i] && obstacles_[i]->GetIsActive()) {
        activeCount++;
      }
    }

    char activeHeader[64];
    snprintf(activeHeader, sizeof(activeHeader), "出現中の障害物一覧 (%d / %d 個使用中)###ActiveObsList",
             activeCount, kMaxObstacles_);
    if (ImGui::TreeNode(activeHeader)) {
      if (activeCount == 0) {
        ImGui::TextDisabled("現在アクティブな障害物はありません。");
      } else {
        if (ImGui::BeginTable("ActiveObstaclesTable", 6,
                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
                              ImVec2(0.0f, 180.0f))) {
          ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_WidthFixed, 40.0f);
          ImGui::TableSetupColumn("種別", ImGuiTableColumnFlags_WidthFixed, 130.0f);
          ImGui::TableSetupColumn("座標 (X, Y, Z)", ImGuiTableColumnFlags_WidthStretch);
          ImGui::TableSetupColumn("プレイヤー距離", ImGuiTableColumnFlags_WidthFixed, 90.0f);
          ImGui::TableSetupColumn("到達予測", ImGuiTableColumnFlags_WidthFixed, 80.0f);
          ImGui::TableSetupColumn("状態", ImGuiTableColumnFlags_WidthFixed, 70.0f);
          ImGui::TableHeadersRow();

          for (int i = 0; i < kMaxObstacles_; i++) {
            Obstacle *obs = obstacles_[i].get();
            if (!obs || !obs->GetIsActive())
              continue;

            ImGui::TableNextRow();
            const Transform &t = obs->GetTransform();
            float distZ = t.translate.z; // プレイヤーは Z ≈ 0
            float etaSec = (distZ > 0.0f && currentSpeed > 0.0f)
                               ? (distZ / currentSpeed / 60.0f)
                               : 0.0f;

            ImGui::TableSetColumnIndex(0);
            ImGui::Text("#%d", i);

            ImGui::TableSetColumnIndex(1);
            const char *typeName = obs->GetDebugTypeName();
            Vector4 col = obs->GetDebugTypeColor();
            ImVec4 typeColor(col.x, col.y, col.z, col.w);
            ImGui::TextColored(typeColor, "%s", typeName);

            ImGui::TableSetColumnIndex(2);
            ImGui::Text("(%+.1f, %+.1f, %+.1f)", t.translate.x, t.translate.y,
                        t.translate.z);

            ImGui::TableSetColumnIndex(3);
            if (distZ > 0.0f) {
              ImGui::Text("%+.1f m", distZ);
            } else {
              ImGui::TextDisabled("通過済み (%+.1fm)", distZ);
            }

            ImGui::TableSetColumnIndex(4);
            if (distZ > 0.0f && currentSpeed > 0.0f) {
              if (etaSec < 1.0f) {
                ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f), "%.2f s (近接!)",
                                   etaSec);
              } else if (etaSec < 2.5f) {
                ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "%.2f s", etaSec);
              } else {
                ImGui::Text("%.2f s", etaSec);
              }
            } else {
              ImGui::TextDisabled("---");
            }

            ImGui::TableSetColumnIndex(5);
            if (obs->GetIsHit()) {
              ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f), "衝突");
            } else if (distZ < 0.0f) {
              ImGui::TextDisabled("通過");
            } else {
              ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.4f, 1.0f), "接近中");
            }
          }
          ImGui::EndTable();
        }
      }
      ImGui::TreePop();
    }
  }

  // アイテムクールタイム設定
  if (ImGui::CollapsingHeader("アイテムクールタイム設定 (Item CoolDowns)",
                              ImGuiTreeNodeFlags_DefaultOpen)) {
    float spawnChance = GetItemSpawnChance() * 100.0f;
    if (ImGui::SliderFloat("アイテム生成確率 (%)", &spawnChance, 0.0f,
                           100.0f, "%.1f %%")) {
      SetItemSpawnChance(spawnChance / 100.0f);
    }
    ImGui::Separator();

    struct ItemInfo {
      Obstacle::Type type;
      const char *name;
      const char *desc;
    };
    ItemInfo items[] = {
        {Obstacle::Type::Bonus, "Bonus (ボーナス)", "スコア加算"},
        {Obstacle::Type::BarrierItem, "Barrier (バリア)", "ミスを1回防御"},
        {Obstacle::Type::ClearItem, "Clear (障害物全消去)",
         "画面内の障害物を一掃"},
        {Obstacle::Type::CameraItem, "Camera (視点切替)",
         "1レーンモードへ移行"},
        {Obstacle::Type::BossItem, "Boss (ボス戦突入)", "ボスバトル開始"},
    };

    for (const auto &item : items) {
      ImGui::PushID(static_cast<int>(item.type));
      float duration = GetItemCoolDownDuration(item.type);
      float current = GetItemCoolDownTimer(item.type);

      ImGui::Text("%s - %s", item.name, item.desc);
      if (ImGui::SliderFloat("クールタイム (秒)", &duration, 0.0f, 120.0f,
                             "%.1f s")) {
        SetItemCoolDownDuration(item.type, duration);
      }

      if (current <= 0.0f) {
        ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f),
                           "  状態: 出現可能 (READY)");
      } else {
        ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f),
                           "  状態: クールダウン中 (残り %.1f 秒)", current);
      }

      ImGui::SameLine();
      if (ImGui::SmallButton("即時可能にする (リセット)")) {
        SetItemCoolDownTimer(item.type, 0.0f);
      }
      ImGui::SameLine();
      if (ImGui::SmallButton("クールダウン開始")) {
        SetItemCoolDownTimer(item.type, duration);
      }
      ImGui::Separator();
      ImGui::PopID();
    }
  }
}
#else

void StageSettings::ImGui() {}
#endif

