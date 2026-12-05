#include "GameSceneEffect.h"
#include "Graphics/Render/Draw.h"
#include "Graphics/Render/LineRenderer.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <imgui.h>

GameSceneEffect::GameSceneEffect() {
  dustEffect_ = std::make_unique<Emitter>();
  snowEffect_ = std::make_unique<Emitter>();
  diamondDustEffect_ = std::make_unique<Emitter>();
  jumpEffect_ = std::make_unique<Emitter>();
  landEffect_ = std::make_unique<Emitter>();
  slideEffect_ = std::make_unique<Emitter>();
  speedTrailEffect_ = std::make_unique<Emitter>();
  oneLaneWindEffect_ = std::make_unique<Emitter>();
  itemGetEffect_ = std::make_unique<Emitter>();
  obstacleBreakEffect_ = std::make_unique<Emitter>();
  playerHitEffect_ = std::make_unique<Emitter>();
  barrierBreakEffect_ = std::make_unique<Emitter>();
  bossImpactEffect_ = std::make_unique<Emitter>();
  barrier_ = std::make_unique<HexBarrier>();
}

void GameSceneEffect::Initialize() {
  // 六角形バリアの初期化
  if (barrier_) {
    barrier_->Initialize("Resources/Texture/white64x64.png");
    barrier_->SetRadius(kDefaultHexRadius);
    barrier_->SetShape(HexBarrierShape::Honeycomb);
  }

  // 走行ダスト
  dustEffect_->Initialize();
  dustEffect_->LoadFromJson("Dustparticle");
  dustEffect_->SetName("Dust Effect");
  dustEffect_->generatorBehavior = nullptr;
  dustEffect_->SetStop(true);
  dustEffect_->SetSaveFileName("Dustparticle");

  // 雪パーティクルの初期化
  snowEffect_->Initialize();
  snowEffect_->LoadFromJson("Snowparticle");
  snowEffect_->SetName("Snow Effect");
  snowEffect_->generatorBehavior = nullptr;
  snowEffect_->SetStop(false);
  snowEffect_->SetLoop(true);
  snowEffect_->SetSaveFileName("Snowparticle");

  // ダイヤモンドダスト（きらめく微粒子）
  diamondDustEffect_->Initialize();
  diamondDustEffect_->LoadFromJson("DiamondDustparticle");
  diamondDustEffect_->SetName("Diamond Dust Effect");
  diamondDustEffect_->generatorBehavior = nullptr;
  diamondDustEffect_->SetStop(false);
  diamondDustEffect_->SetLoop(true);
  diamondDustEffect_->SetSaveFileName("DiamondDustparticle");

  // ジャンプ踏み込みリング
  jumpEffect_->Initialize();
  jumpEffect_->LoadFromJson("JumpRingparticle");
  jumpEffect_->SetName("Jump Ring Effect");
  jumpEffect_->generatorBehavior = nullptr;
  jumpEffect_->SetStop(true);
  jumpEffect_->SetLoop(false);
  jumpEffect_->SetSaveFileName("JumpRingparticle");

  // 着地スノーバースト
  landEffect_->Initialize();
  landEffect_->LoadFromJson("LandBlastparticle");
  landEffect_->SetName("Landing Snow Blast");
  landEffect_->generatorBehavior = nullptr;
  landEffect_->SetStop(true);
  landEffect_->SetLoop(false);
  landEffect_->SetSaveFileName("LandBlastparticle");

  // スライディング（お腹滑り）雪しぶき
  slideEffect_->Initialize();
  slideEffect_->LoadFromJson("SlideSprayparticle");
  slideEffect_->SetName("Sliding Snow Spray");
  slideEffect_->generatorBehavior = nullptr;
  slideEffect_->SetStop(true);
  slideEffect_->SetLoop(false);
  slideEffect_->SetSaveFileName("SlideSprayparticle");

  // スピードライン（疾走風粒子）
  speedTrailEffect_->Initialize();
  speedTrailEffect_->LoadFromJson("SpeedTrailparticle");
  speedTrailEffect_->SetName("Speed Trail Effect");
  speedTrailEffect_->generatorBehavior = nullptr;
  speedTrailEffect_->SetStop(true);
  speedTrailEffect_->SetLoop(true);
  speedTrailEffect_->SetSaveFileName("SpeedTrailparticle");
  speedTrailBaseVelocityZ_ = speedTrailEffect_->GetMovementData().baseVelocity.z;

  // 1レーン時・プレイヤー後方(-Z)への風パーティクル
  oneLaneWindEffect_->Initialize();
  oneLaneWindEffect_->LoadFromJson("OneLaneWindparticle");
  oneLaneWindEffect_->SetName("OneLane Wind Effect");
  oneLaneWindEffect_->generatorBehavior = nullptr;
  oneLaneWindEffect_->SetStop(true);
  oneLaneWindEffect_->SetLoop(true);
  oneLaneWindEffect_->SetSaveFileName("OneLaneWindparticle");
  oneLaneWindBaseVelocityZ_ =
      oneLaneWindEffect_->GetMovementData().baseVelocity.z;

  // 1レーン時・3D流線風リボン＆ストリークの初期化
  oneLaneWindRibbons_.clear();
  oneLaneWindRibbons_.resize(kOneLaneWindRibbonCount);
  const Vector3 kRibbonOffsets[kOneLaneWindRibbonCount] = {
      {0.28f, 0.45f, -0.45f},
      {-0.32f, 0.10f, -0.50f},
      {0.35f, -0.15f, -0.45f},
      {-0.22f, -0.45f, -0.55f},
  };
  for (int i = 0; i < kOneLaneWindRibbonCount; ++i) {
    oneLaneWindRibbons_[i].offset = kRibbonOffsets[i];
    oneLaneWindRibbons_[i].wavePhase = static_cast<float>(i) * 1.57f;
    oneLaneWindRibbons_[i].waveAmpY = 0.06f + 0.02f * static_cast<float>(i % 2);
    oneLaneWindRibbons_[i].waveAmpX = 0.03f + 0.015f * static_cast<float>((i + 1) % 2);
    oneLaneWindRibbons_[i].waveFreq = 6.5f + static_cast<float>(i) * 0.9f;
  }
  oneLaneWindStreaks_.clear();
  oneLaneWindStreaks_.resize(kOneLaneWindStreakCount);

  // アイテム取得スパークル
  itemGetEffect_->Initialize();
  itemGetEffect_->LoadFromJson("ItemGetparticle");
  itemGetEffect_->SetName("Item Pickup Sparkle");
  itemGetEffect_->generatorBehavior = nullptr;
  itemGetEffect_->SetStop(true);
  itemGetEffect_->SetLoop(false);
  itemGetEffect_->SetSaveFileName("ItemGetparticle");

  // 障害物粉砕バースト
  obstacleBreakEffect_->Initialize();
  obstacleBreakEffect_->LoadFromJson("ObstacleBreakparticle");
  obstacleBreakEffect_->SetName("Obstacle Shatter Blast");
  obstacleBreakEffect_->generatorBehavior = nullptr;
  obstacleBreakEffect_->SetStop(true);
  obstacleBreakEffect_->SetLoop(false);
  obstacleBreakEffect_->SetSaveFileName("ObstacleBreakparticle");

  // プレイヤー被弾クラッシュ
  playerHitEffect_->Initialize();
  playerHitEffect_->LoadFromJson("PlayerHitparticle");
  playerHitEffect_->SetName("Player Hit Crash");
  playerHitEffect_->generatorBehavior = nullptr;
  playerHitEffect_->SetStop(true);
  playerHitEffect_->SetLoop(false);
  playerHitEffect_->SetSaveFileName("PlayerHitparticle");

  // バリア破壊氷結晶
  barrierBreakEffect_->Initialize();
  barrierBreakEffect_->LoadFromJson("BarrierBreakparticle");
  barrierBreakEffect_->SetName("Barrier Shatter Effect");
  barrierBreakEffect_->generatorBehavior = nullptr;
  barrierBreakEffect_->SetStop(true);
  barrierBreakEffect_->SetLoop(false);
  barrierBreakEffect_->SetSaveFileName("BarrierBreakparticle");

  // ボス攻撃着地・ヒットエフェクト
  bossImpactEffect_->Initialize();
  bossImpactEffect_->LoadFromJson("BossImpactparticle");
  bossImpactEffect_->SetName("Boss Impact Effect");
  bossImpactEffect_->generatorBehavior = nullptr;
  bossImpactEffect_->SetStop(true);
  bossImpactEffect_->SetLoop(false);
  bossImpactEffect_->SetSaveFileName("BossImpactparticle");
}

void GameSceneEffect::PlayingUpdate(const Matrix4x4 &view,
                                    const Vector3 &playerPos) {
  UpdateBarrier(view, playerPos);
  if (dustEffect_) {
    dustEffect_->Update(view);
  }
  if (snowEffect_) {
    Vector3 snowPos = {playerPos.x * kSnowPosScaleX, kSnowPosY, playerPos.z + kSnowPosZOffset};
    snowEffect_->SetPosition(snowPos);
    snowEffect_->Update(view);
  }
  if (diamondDustEffect_) {
    Vector3 diamondPos = {playerPos.x * 0.5f, playerPos.y + 4.0f, playerPos.z + 8.0f};
    diamondDustEffect_->SetPosition(diamondPos);
    diamondDustEffect_->Update(view);
  }
  if (jumpEffect_) {
    jumpEffect_->Update(view);
  }
  if (landEffect_) {
    landEffect_->Update(view);
  }
  if (slideEffect_) {
    slideEffect_->Update(view);
  }
  if (speedTrailEffect_) {
    if (speedTrailActive_) {
      Vector3 trailPos = {playerPos.x, playerPos.y + 1.0f, playerPos.z + 4.0f};
      speedTrailEffect_->SetPosition(trailPos);
      ParticleMovementData moveData = speedTrailEffect_->GetMovementData();
      moveData.baseVelocity.z = speedTrailBaseVelocityZ_ * speedTrailSpeedScale_;
      speedTrailEffect_->SetMovementData(moveData);
      speedTrailEffect_->SetStop(false);
    } else {
      speedTrailEffect_->SetStop(true);
    }
    speedTrailEffect_->Update(view);
  }
  if (oneLaneWindEffect_) {
    if (oneLaneWindActive_) {
      Vector3 windPos = {playerPos.x, playerPos.y - 0.05f, playerPos.z - 0.6f};
      oneLaneWindEffect_->SetPosition(windPos);
      ParticleMovementData moveData = oneLaneWindEffect_->GetMovementData();
      moveData.baseVelocity.z =
          oneLaneWindBaseVelocityZ_ * oneLaneWindSpeedScale_;
      oneLaneWindEffect_->SetMovementData(moveData);
      oneLaneWindEffect_->SetStop(false);
    } else {
      oneLaneWindEffect_->SetStop(true);
    }
    oneLaneWindEffect_->Update(view);
  }
  UpdateOneLaneWindLines(playerPos, Engine::kDefaultDeltaTime);
  if (itemGetEffect_) {
    itemGetEffect_->Update(view);
  }
  if (obstacleBreakEffect_) {
    obstacleBreakEffect_->Update(view);
  }
  if (playerHitEffect_) {
    playerHitEffect_->Update(view);
  }
  if (barrierBreakEffect_) {
    barrierBreakEffect_->Update(view);
  }
  if (bossImpactEffect_) {
    bossImpactEffect_->Update(view);
  }
}

void GameSceneEffect::PlayerHitUpdate(const Matrix4x4 &view) {
  UpdateBarrier(view, lastPlayerPos_);
  if (dustEffect_) dustEffect_->Update(view);
  if (snowEffect_) snowEffect_->Update(view);
  if (diamondDustEffect_) diamondDustEffect_->Update(view);
  if (jumpEffect_) jumpEffect_->Update(view);
  if (landEffect_) landEffect_->Update(view);
  if (slideEffect_) slideEffect_->Update(view);
  if (speedTrailEffect_) {
    speedTrailEffect_->SetStop(true);
    speedTrailEffect_->Update(view);
  }
  if (oneLaneWindEffect_) {
    oneLaneWindActive_ = false;
    oneLaneWindEffect_->SetStop(true);
    oneLaneWindEffect_->Update(view);
  }
  UpdateOneLaneWindLines(lastPlayerPos_, Engine::kDefaultDeltaTime);
  if (itemGetEffect_) itemGetEffect_->Update(view);
  if (obstacleBreakEffect_) obstacleBreakEffect_->Update(view);
  if (playerHitEffect_) playerHitEffect_->Update(view);
  if (barrierBreakEffect_) barrierBreakEffect_->Update(view);
  if (bossImpactEffect_) bossImpactEffect_->Update(view);
}

void GameSceneEffect::EditorUpdate(const Matrix4x4 &view) {
  UpdateBarrier(view, lastPlayerPos_);
  if (dustEffect_) dustEffect_->SettingWvp(view);
  if (snowEffect_) snowEffect_->SettingWvp(view);
  if (diamondDustEffect_) diamondDustEffect_->SettingWvp(view);
  if (jumpEffect_) jumpEffect_->SettingWvp(view);
  if (landEffect_) landEffect_->SettingWvp(view);
  if (slideEffect_) slideEffect_->SettingWvp(view);
  if (speedTrailEffect_) speedTrailEffect_->SettingWvp(view);
  if (oneLaneWindEffect_) oneLaneWindEffect_->SettingWvp(view);
  if (itemGetEffect_) itemGetEffect_->SettingWvp(view);
  if (obstacleBreakEffect_) obstacleBreakEffect_->SettingWvp(view);
  if (playerHitEffect_) playerHitEffect_->SettingWvp(view);
  if (barrierBreakEffect_) barrierBreakEffect_->SettingWvp(view);
  if (bossImpactEffect_) bossImpactEffect_->SettingWvp(view);
}

void GameSceneEffect::EmitDust(const Vector3 &playerPos) {
  EmitterData ed = dustEffect_->GetEmitterData();
  ed.transform.translate = playerPos;
  ed.transform.translate.y -= kDustYOffset; // ペンギンの足元（地面Y=2.0付近）に発生させる
  dustEffect_->SetEmitterData(ed);
  dustEffect_->Emit();
}

void GameSceneEffect::EmitJump(const Vector3 &playerPos) {
  if (!jumpEffect_) return;
  EmitterCircle ec = jumpEffect_->GetEmitterCircle();
  ec.translate = playerPos;
  ec.translate.y -= kDustYOffset;
  jumpEffect_->SetEmitterCircle(ec);
  jumpEffect_->TriggerBurst();
}

void GameSceneEffect::EmitLand(const Vector3 &playerPos) {
  if (!landEffect_) return;
  EmitterSphere es = landEffect_->GetEmitterSphere();
  es.translate = playerPos;
  es.translate.y -= 0.3f; // 地面に深くめり込ませず、足元の地面直上から吹き上がらせる
  landEffect_->SetEmitterSphere(es);
  landEffect_->TriggerBurst();
}

void GameSceneEffect::EmitSlide(const Vector3 &playerPos) {
  if (!slideEffect_) return;
  EmitterData ed = slideEffect_->GetEmitterData();
  ed.transform.translate = playerPos;
  ed.transform.translate.y -= (kDustYOffset + 0.1f);
  slideEffect_->SetEmitterData(ed);
  slideEffect_->Emit();
}

void GameSceneEffect::EmitItemGet(const Vector3 &pos, int itemType) {
  if (!itemGetEffect_) return;
  EmitterSphere es = itemGetEffect_->GetEmitterSphere();
  es.translate = pos;
  itemGetEffect_->SetEmitterSphere(es);

  // アイテム種別に応じたカラーグラデーション（テーブル参照）
  struct ColorGradient {
    Vector4 start;
    Vector4 end;
  };
  static constexpr ColorGradient kItemGetColors[] = {
      {{1.0f, 0.9f, 0.2f, 1.0f}, {1.0f, 0.6f, 0.0f, 0.0f}}, // 0: スコア/魚 (ゴールド)
      {{0.3f, 0.9f, 1.0f, 1.0f}, {0.0f, 0.5f, 1.0f, 0.0f}}, // 1: バリア (シアン/スカイブルー)
      {{1.0f, 0.4f, 0.1f, 1.0f}, {1.0f, 0.1f, 0.0f, 0.0f}}, // 2: ボム/クリア (ファイアレッド/オレンジ)
      {{0.9f, 0.4f, 1.0f, 1.0f}, {0.5f, 0.1f, 0.9f, 0.0f}}, // 3: ボス/ワンレーン (マゼンタ/パープル)
  };
  constexpr int kColorCount = static_cast<int>(sizeof(kItemGetColors) / sizeof(kItemGetColors[0]));
  const auto &grad =
      kItemGetColors[(itemType >= 0 && itemType < kColorCount) ? itemType : 0];
  itemGetEffect_->SetColorOverLifetime(true, grad.start, grad.end);
  itemGetEffect_->TriggerBurst();
}

void GameSceneEffect::EmitObstacleBreak(const Vector3 &pos) {
  if (!obstacleBreakEffect_) return;
  EmitterSphere es = obstacleBreakEffect_->GetEmitterSphere();
  es.translate = pos;
  obstacleBreakEffect_->SetEmitterSphere(es);
  obstacleBreakEffect_->TriggerBurst();
}

void GameSceneEffect::EmitPlayerHit(const Vector3 &pos) {
  if (!playerHitEffect_) return;
  EmitterSphere es = playerHitEffect_->GetEmitterSphere();
  es.translate = pos;
  playerHitEffect_->SetEmitterSphere(es);
  playerHitEffect_->TriggerBurst();
}

void GameSceneEffect::EmitBarrierBreak(const Vector3 &pos) {
  if (!barrierBreakEffect_) return;
  EmitterSphere es = barrierBreakEffect_->GetEmitterSphere();
  es.translate = pos;
  barrierBreakEffect_->SetEmitterSphere(es);
  barrierBreakEffect_->TriggerBurst();
}

void GameSceneEffect::EmitBossImpact(const Vector3 &pos) {
  if (!bossImpactEffect_) return;
  EmitterCircle ec = bossImpactEffect_->GetEmitterCircle();
  ec.translate = pos;
  bossImpactEffect_->SetEmitterCircle(ec);
  bossImpactEffect_->TriggerBurst();
}

void GameSceneEffect::SetBarrierParent(GameObject *parent) {
  barrierParent_ = parent;
  if (barrier_ && barrierState_ != BarrierEffectState::Breaking) {
    barrier_->SetParent(barrierParent_);
  }
}

void GameSceneEffect::EmitBarrier(const Vector3 &playerPos) {
  barrierState_ = BarrierEffectState::Deploying;
  barrierDeployTimer_ = 0.0f;
  barrierPulseTimer_ = 0.0f;
  lastPlayerPos_ = playerPos;
  if (barrier_) {
    barrier_->SetParent(barrierParent_);
  }
}

void GameSceneEffect::BreakBarrier(const Vector3 &playerPos) {
  barrierState_ = BarrierEffectState::Breaking;
  barrierBreakTimer_ = 0.0f;
  lastPlayerPos_ = playerPos;
  // 破壊演出中はその場で砕け散るよう一時的に親から切り離す
  if (barrier_) {
    barrier_->SetParent(nullptr);
  }
}

void GameSceneEffect::ClearBarrier() {
  barrierState_ = BarrierEffectState::Inactive;
}

bool GameSceneEffect::IsBarrierActive() const {
  return barrierState_ != BarrierEffectState::Inactive;
}

void GameSceneEffect::UpdateBarrier(const Matrix4x4 &view,
                                    const Vector3 &playerPos, float deltaTime) {
  if (!barrier_ || barrierState_ == BarrierEffectState::Inactive) {
    return;
  }

  lastPlayerPos_ = playerPos;

  Vector3 currentScale = barrierBaseScale_;
  Vector4 currentColor = barrierBaseColor_;

  if (barrierState_ == BarrierEffectState::Deploying) {
    barrierDeployTimer_ += deltaTime;
    float t =
        std::clamp(barrierDeployTimer_ / barrierDeployDuration_, 0.0f, 1.0f);
    // EaseOutBack風の弾む展開アニメーション
    float s = std::sin(t * kPiOver2);
    float overshoot = 1.0f + kDeployOvershootStrength * std::sin(t * kPi);
    float scaleFactor = s * overshoot;
    currentScale.x *= scaleFactor;
    currentScale.y *= scaleFactor;
    currentScale.z *= scaleFactor;

    // 展開時は白フラッシュからベースカラーへ移行
    currentColor.x =
        barrierFlashColor_.x * (1.0f - t) + barrierBaseColor_.x * t;
    currentColor.y =
        barrierFlashColor_.y * (1.0f - t) + barrierBaseColor_.y * t;
    currentColor.z =
        barrierFlashColor_.z * (1.0f - t) + barrierBaseColor_.z * t;
    currentColor.w = barrierBaseColor_.w;

    if (barrierDeployTimer_ >= barrierDeployDuration_) {
      barrierState_ = BarrierEffectState::Active;
    }
  } else if (barrierState_ == BarrierEffectState::Active) {
    barrierPulseTimer_ += deltaTime;
    // 呼吸のようなパルス（拡縮と発光明滅）
    float pulse = 1.0f + kPulseScaleAmplitude * std::sin(barrierPulseTimer_ * kPulseFrequency);
    float bright = kPulseBrightnessBase + kPulseBrightnessAmplitude * std::sin(barrierPulseTimer_ * kPulseFrequency);

    currentScale.x *= pulse;
    currentScale.y *= pulse;
    currentScale.z *= pulse;

    currentColor.x = barrierBaseColor_.x * bright;
    currentColor.y = barrierBaseColor_.y * bright;
    currentColor.z = barrierBaseColor_.z * bright;
    currentColor.w = barrierBaseColor_.w;
  } else if (barrierState_ == BarrierEffectState::Breaking) {
    barrierBreakTimer_ += deltaTime;
    float t =
        std::clamp(barrierBreakTimer_ / barrierBreakDuration_, 0.0f, 1.0f);

    // 急速に拡大しながらフェードアウト
    float expand = 1.0f + kBreakExpandStrength * t;
    currentScale.x *= expand;
    currentScale.y *= expand;
    currentScale.z *= expand;

    // 最初の一瞬はフラッシュ、その後減衰
    float fade = (1.0f - t > 0.0f) ? (1.0f - t) : 0.0f;
    if (t < kBreakFlashThreshold) {
      currentColor = barrierFlashColor_;
    } else {
      currentColor.x = barrierBaseColor_.x * fade;
      currentColor.y = barrierBaseColor_.y * fade;
      currentColor.z = barrierBaseColor_.z * fade;
      currentColor.w = barrierBaseColor_.w * fade;
    }

    if (barrierBreakTimer_ >= barrierBreakDuration_) {
      barrierState_ = BarrierEffectState::Inactive;
    }
  }

  // マテリアルカラーを更新
  if (auto mat = barrier_->GetComponent<MaterialComponent>()) {
    if (auto factory = mat->GetMaterialFactory()) {
      factory->SetColor(currentColor);
    }
  }

  // プレイヤーの前方に配置（親オブジェクト設定時はシーングラフのローカルオフセットで追従）
  Transform barrierTransform;
  barrierTransform.scale = currentScale;
  barrierTransform.rotate = {0.0f, 0.0f, 0.0f};
  if (barrier_->GetParent() != nullptr) {
    barrierTransform.translate = barrierOffset_;
  } else {
    barrierTransform.translate = {playerPos.x + barrierOffset_.x,
                                  playerPos.y + barrierOffset_.y,
                                  playerPos.z + barrierOffset_.z};
  }

  barrier_->SetTransform(barrierTransform);
  barrier_->SettingWvp(view);
}

void GameSceneEffect::ClearOneLaneWind() {
  oneLaneWindActive_ = false;
  oneLaneWindStreakSpawnTimer_ = 0.0f;
  if (oneLaneWindEffect_) {
    oneLaneWindEffect_->SetStop(true);
  }
  for (auto &ribbon : oneLaneWindRibbons_) {
    ribbon.nodes.clear();
  }
  for (auto &streak : oneLaneWindStreaks_) {
    streak.active = false;
  }
}

void GameSceneEffect::UpdateOneLaneWindLines(const Vector3 &playerPos,
                                             float deltaTime) {
  oneLaneWindTimer_ += deltaTime;
  float flowStepZ = 0.42f * oneLaneWindSpeedScale_;

  // 1. プレイヤーの背中から後ろ(-Z)へたなびく流線ウィンドリボン更新
  for (auto &ribbon : oneLaneWindRibbons_) {
    for (auto &node : ribbon.nodes) {
      node.pos.z -= flowStepZ;
      node.age += deltaTime;
      float waveY =
          std::sin(oneLaneWindTimer_ * ribbon.waveFreq + ribbon.wavePhase +
                   node.age * 14.0f) *
          ribbon.waveAmpY * deltaTime * 2.5f;
      float waveX =
          std::cos(oneLaneWindTimer_ * (ribbon.waveFreq * 0.8f) +
                   ribbon.wavePhase + node.age * 11.0f) *
          ribbon.waveAmpX * deltaTime * 2.5f;
      node.pos.y += waveY;
      node.pos.x += waveX;
    }

    if (oneLaneWindActive_) {
      WindRibbonNode head;
      head.pos = {
          playerPos.x + ribbon.offset.x,
          playerPos.y + ribbon.offset.y +
              std::sin(oneLaneWindTimer_ * ribbon.waveFreq + ribbon.wavePhase) *
                  0.04f,
          playerPos.z + ribbon.offset.z,
      };
      head.age = 0.0f;
      ribbon.nodes.push_front(head);
      while (ribbon.nodes.size() > kOneLaneWindRibbonMaxNodes) {
        ribbon.nodes.pop_back();
      }
    } else if (!ribbon.nodes.empty()) {
      // 終了時は先頭追加を止め、古い頂点から自然に消滅させる
      while (!ribbon.nodes.empty() && ribbon.nodes.back().age > 0.35f) {
        ribbon.nodes.pop_back();
      }
      if (!ribbon.nodes.empty()) {
        ribbon.nodes.pop_back();
      }
    }
  }

  // 2. プレイヤー周囲から後ろ(-Z)へ勢いよく吹き抜ける独立風ストリーク更新
  for (auto &streak : oneLaneWindStreaks_) {
    if (!streak.active) {
      continue;
    }
    streak.age += deltaTime;
    streak.headPos.z -= streak.speed * oneLaneWindSpeedScale_;
    if (streak.age >= streak.lifeTime) {
      streak.active = false;
    }
  }

  if (oneLaneWindActive_) {
    oneLaneWindStreakSpawnTimer_ += deltaTime;
    constexpr float kStreakSpawnInterval = 0.045f;
    while (oneLaneWindStreakSpawnTimer_ >= kStreakSpawnInterval) {
      oneLaneWindStreakSpawnTimer_ -= kStreakSpawnInterval;
      for (auto &streak : oneLaneWindStreaks_) {
        if (!streak.active) {
          float randX =
              (static_cast<float>(std::rand() % 1000) / 1000.0f - 0.5f) * 1.5f;
          float randY =
              (static_cast<float>(std::rand() % 1000) / 1000.0f - 0.45f) * 1.4f;
          float randZ =
              -0.25f - (static_cast<float>(std::rand() % 1000) / 1000.0f) * 0.7f;
          streak.active = true;
          streak.headPos = {playerPos.x + randX, playerPos.y + randY,
                            playerPos.z + randZ};
          streak.length =
              2.2f + (static_cast<float>(std::rand() % 1000) / 1000.0f) * 2.4f;
          streak.speed =
              0.48f + (static_cast<float>(std::rand() % 1000) / 1000.0f) * 0.30f;
          streak.age = 0.0f;
          streak.lifeTime =
              0.32f + (static_cast<float>(std::rand() % 1000) / 1000.0f) * 0.22f;
          streak.wavePhase =
              (static_cast<float>(std::rand() % 628) / 100.0f);
          streak.waveAmp =
              0.04f + (static_cast<float>(std::rand() % 100) / 1000.0f);
          break;
        }
      }
    }
  }
}

void GameSceneEffect::DrawOneLaneWindLines(class Draw &draw) {
  LineRenderer *lineRenderer = draw.GetLineRenderer();
  if (!lineRenderer) {
    return;
  }

  // 1. プレイヤー後方ウィンドリボン描画
  for (const auto &ribbon : oneLaneWindRibbons_) {
    if (ribbon.nodes.size() < 2) {
      continue;
    }
    const size_t segCount = ribbon.nodes.size() - 1;
    for (size_t i = 0; i < segCount; ++i) {
      float t = static_cast<float>(i) / static_cast<float>(segCount);
      // 先頭はスッと立ち上がり、後ろに向かって滑らかにフェードアウト
      float fadeIn = (std::min)(1.0f, t * 5.0f);
      float fadeOut = (1.0f - t) * (1.0f - t);
      float alpha = 0.78f * fadeIn * fadeOut;
      if (alpha <= 0.01f) {
        continue;
      }
      Vector4 color = {0.82f + 0.16f * (1.0f - t), 0.94f + 0.05f * (1.0f - t),
                       1.0f, alpha};
      lineRenderer->AddLine(ribbon.nodes[i].pos, ribbon.nodes[i + 1].pos,
                            color);
    }
  }

  // 2. 独立風ストリーク描画（波打つ短い流線）
  constexpr int kStreakSegments = 4;
  for (const auto &streak : oneLaneWindStreaks_) {
    if (!streak.active || streak.lifeTime <= 0.0f) {
      continue;
    }
    float lifeT = std::clamp(streak.age / streak.lifeTime, 0.0f, 1.0f);
    float lifeAlpha = std::sin(lifeT * kPi); // 0 -> 1 -> 0
    if (lifeAlpha <= 0.01f) {
      continue;
    }

    Vector3 prevPt = streak.headPos;
    for (int s = 1; s <= kStreakSegments; ++s) {
      float segT = static_cast<float>(s) / static_cast<float>(kStreakSegments);
      float zOff = -streak.length * segT;
      float yOff = std::sin(streak.wavePhase + segT * 4.0f +
                            oneLaneWindTimer_ * 10.0f) *
                   streak.waveAmp;
      Vector3 nextPt = {streak.headPos.x, streak.headPos.y + yOff,
                        streak.headPos.z + zOff};

      float segFade = 1.0f - std::abs(segT - 0.45f) * 1.6f;
      segFade = std::clamp(segFade, 0.15f, 1.0f);
      Vector4 color = {0.86f, 0.96f, 1.0f, 0.72f * lifeAlpha * segFade};
      lineRenderer->AddLine(prevPt, nextPt, color);
      prevPt = nextPt;
    }
  }
}

void GameSceneEffect::Draw(class Draw &draw) {
  if (dustEffect_) {
    dustEffect_->Draw(draw);
  }
  if (snowEffect_) {
    snowEffect_->Draw(draw);
  }
  if (diamondDustEffect_) {
    diamondDustEffect_->Draw(draw);
  }
  if (jumpEffect_) {
    jumpEffect_->Draw(draw);
  }
  if (landEffect_) {
    landEffect_->Draw(draw);
  }
  if (slideEffect_) {
    slideEffect_->Draw(draw);
  }
  if (speedTrailEffect_) {
    speedTrailEffect_->Draw(draw);
  }
  if (oneLaneWindEffect_) {
    oneLaneWindEffect_->Draw(draw);
  }
  DrawOneLaneWindLines(draw);
  if (itemGetEffect_) {
    itemGetEffect_->Draw(draw);
  }
  if (obstacleBreakEffect_) {
    obstacleBreakEffect_->Draw(draw);
  }
  if (playerHitEffect_) {
    playerHitEffect_->Draw(draw);
  }
  if (barrierBreakEffect_) {
    barrierBreakEffect_->Draw(draw);
  }
  if (bossImpactEffect_) {
    bossImpactEffect_->Draw(draw);
  }

  // バリア描画
  if (barrier_ && barrierState_ != BarrierEffectState::Inactive) {
    draw.DrawObj(barrier_.get());
  }
}

void GameSceneEffect::ImGui() {
#ifdef _USE_IMGUI
  if (ImGui::CollapsingHeader("バリアエフェクト")) {
    const char *stateNames[] = {"非アクティブ", "展開中", "アクティブ", "破壊中"};
    ImGui::Text("現在の状態: %s",
                stateNames[static_cast<int>(barrierState_)]);

    if (ImGui::Button("バリア展開")) {
      EmitBarrier(lastPlayerPos_);
    }
    ImGui::SameLine();
    if (ImGui::Button("バリア破壊")) {
      BreakBarrier(lastPlayerPos_);
    }
    ImGui::SameLine();
    if (ImGui::Button("バリア消去")) {
      ClearBarrier();
    }

    ImGui::Separator();
    ImGui::DragFloat3("バリア位置オフセット", &barrierOffset_.x, 0.05f);
    ImGui::DragFloat3("バリアスケール", &barrierBaseScale_.x, 0.05f, 0.1f,
                      10.0f);
    ImGui::ColorEdit4("バリアカラー", &barrierBaseColor_.x);
    ImGui::ColorEdit4("フラッシュカラー", &barrierFlashColor_.x);

    if (barrier_) {
      float r = barrier_->GetRadius();
      if (ImGui::DragFloat("ヘキサゴン半径", &r, 0.02f, 0.1f, 5.0f)) {
        barrier_->SetRadius(r);
      }

      bool pointy = barrier_->GetPointyTopped();
      if (ImGui::Checkbox("頂点上向き (Pointy Topped)", &pointy)) {
        barrier_->SetPointyTopped(pointy);
      }

      int shapeType = static_cast<int>(barrier_->GetShape());
      const char *shapes[] = {"単一六角形 (Single)", "ハニカム (7セル)"};
      if (ImGui::Combo("形状", &shapeType, shapes, IM_ARRAYSIZE(shapes))) {
        barrier_->SetShape(static_cast<HexBarrierShape>(shapeType));
      }

      if (auto mat = barrier_->GetComponent<MaterialComponent>()) {
        int blendMode = static_cast<int>(mat->GetBlend());
        const char *blendNames[] = {"なし (None)",     "通常 (Normal)",   "加算 (Add)",
                                    "減算 (Subtract)", "乗算 (Multiply)", "スクリーン (Screen)"};
        if (ImGui::Combo("ブレンドモード", &blendMode, blendNames,
                         IM_ARRAYSIZE(blendNames))) {
          mat->SetBlend(static_cast<BlendMode>(blendMode));
        }
      }
    }
  }

  if (ImGui::CollapsingHeader("パーティクル一覧")) {
    ImGui::Checkbox("スピードライン有効", &speedTrailActive_);
    ImGui::SameLine();
    ImGui::Checkbox("1レーン後方風有効", &oneLaneWindActive_);

    if (ImGui::Button("テスト: ジャンプエフェクト")) {
      EmitJump(lastPlayerPos_);
    }
    ImGui::SameLine();
    if (ImGui::Button("テスト: 着地エフェクト")) {
      EmitLand(lastPlayerPos_);
    }
    ImGui::SameLine();
    if (ImGui::Button("テスト: アイテム取得")) {
      EmitItemGet(lastPlayerPos_, 0);
    }
    if (ImGui::Button("テスト: 障害物粉砕")) {
      EmitObstacleBreak(lastPlayerPos_);
    }
    ImGui::SameLine();
    if (ImGui::Button("テスト: プレイヤー被弾")) {
      EmitPlayerHit(lastPlayerPos_);
    }
    ImGui::SameLine();
    if (ImGui::Button("テスト: ボス衝撃")) {
      EmitBossImpact(lastPlayerPos_);
    }

    if (dustEffect_) dustEffect_->ImGui();
    if (snowEffect_) snowEffect_->ImGui();
    if (diamondDustEffect_) diamondDustEffect_->ImGui();
    if (jumpEffect_) jumpEffect_->ImGui();
    if (landEffect_) landEffect_->ImGui();
    if (slideEffect_) slideEffect_->ImGui();
    if (speedTrailEffect_) speedTrailEffect_->ImGui();
    if (oneLaneWindEffect_) oneLaneWindEffect_->ImGui();
    if (itemGetEffect_) itemGetEffect_->ImGui();
    if (obstacleBreakEffect_) obstacleBreakEffect_->ImGui();
    if (playerHitEffect_) playerHitEffect_->ImGui();
    if (barrierBreakEffect_) barrierBreakEffect_->ImGui();
    if (bossImpactEffect_) bossImpactEffect_->ImGui();
  }
#endif
}

