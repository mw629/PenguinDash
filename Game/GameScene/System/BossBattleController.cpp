#include "BossBattleController.h"
#include "../Camera/GameCameraController.h"
#include "../Effect/GameSceneEffect.h"
#include "SoundManager.h"
#include <Engine.h>
#include <Entity/Boss.h>
#include <Entity/Collision.h>
#include <Input/GamePadInput.h>
#include <Input/Input.h>
#include <Stage/StageSettings.h>
#include <cmath>
#include <cstdlib>
#include <imgui.h>

// =========================================================================
// IBossAttackPattern（Strategyパターンによる攻撃パターン分離）
// =========================================================================

class IBossAttackPattern {
public:
  virtual ~IBossAttackPattern() = default;
  virtual BossBattleController::PatternType GetType() const = 0;
  virtual void
  BuildAttacks(std::vector<BossBattleController::QueuedAttack> &outQueue,
               int laneCount) const = 0;
};

class StandardBossAttackPattern final : public IBossAttackPattern {
public:
  BossBattleController::PatternType GetType() const override {
    return BossBattleController::PatternType::Standard;
  }
  void BuildAttacks(std::vector<BossBattleController::QueuedAttack> &outQueue,
                    int laneCount) const override {
    // 3レーンのうち、1つを安全地帯、1つを白(通常)、1つを緑(跳ね返し)にする
    int safeLane = rand() % laneCount;
    int greenLane = (safeLane + 1 + rand() % (laneCount - 1)) % laneCount;

    for (int i = 0; i < laneCount; i++) {
      if (i == safeLane)
        continue;
      Obstacle::Type type = (i == greenLane)
                                ? Obstacle::Type::BossAttackReflectable
                                : Obstacle::Type::BossAttack;
      outQueue.push_back({0.0f, i, type});
    }
  }
};

class ActionWaveBossAttackPattern final : public IBossAttackPattern {
public:
  constexpr ActionWaveBossAttackPattern(BossBattleController::PatternType type,
                                        Obstacle::Type waveObstacle)
      : type_(type), waveObstacle_(waveObstacle) {}

  BossBattleController::PatternType GetType() const override { return type_; }
  void BuildAttacks(std::vector<BossBattleController::QueuedAttack> &outQueue,
                    int laneCount) const override {
    // 全レーンにアクション回避障害物 ＋ 追撃の緑反射弾
    for (int i = 0; i < laneCount; i++) {
      outQueue.push_back({0.0f, i, waveObstacle_});
    }
    int greenLane = rand() % laneCount;
    outQueue.push_back(
        {40.0f, greenLane, Obstacle::Type::BossAttackReflectable});
  }

private:
  BossBattleController::PatternType type_;
  Obstacle::Type waveObstacle_;
};

class SequentialWaveBossAttackPattern final : public IBossAttackPattern {
public:
  BossBattleController::PatternType GetType() const override {
    return BossBattleController::PatternType::SequentialWave;
  }
  void BuildAttacks(std::vector<BossBattleController::QueuedAttack> &outQueue,
                    int /*laneCount*/) const override {
    // 左→中→右 または 右→中→左 の時間差ウェーブ連続落下
    bool leftToRight = (rand() % 2 == 0);
    int lanes[3] = {0, 1, 2};
    if (!leftToRight) {
      lanes[0] = 2;
      lanes[2] = 0;
    }
    constexpr float kStepDelay = 16.0f;
    outQueue.push_back({0.0f, lanes[0], Obstacle::Type::BossAttack});
    outQueue.push_back({kStepDelay, lanes[1], Obstacle::Type::BossAttack});
    outQueue.push_back(
        {kStepDelay * 2.0f, lanes[2], Obstacle::Type::BossAttackReflectable});
  }
};

class DoubleWaveBossAttackPattern final : public IBossAttackPattern {
public:
  BossBattleController::PatternType GetType() const override {
    return BossBattleController::PatternType::DoubleWave;
  }
  void BuildAttacks(std::vector<BossBattleController::QueuedAttack> &outQueue,
                    int /*laneCount*/) const override {
    // 2連波状攻撃（第1波: 左右通常、第2波: 中央通常＋左右どちらかに反射弾）
    outQueue.push_back({0.0f, 0, Obstacle::Type::BossAttack});
    outQueue.push_back({0.0f, 2, Obstacle::Type::BossAttack});
    int greenLane = (rand() % 2 == 0) ? 0 : 2;
    outQueue.push_back({32.0f, 1, Obstacle::Type::BossAttack});
    outQueue.push_back(
        {32.0f, greenLane, Obstacle::Type::BossAttackReflectable});
  }
};

const IBossAttackPattern *
BossBattleController::ResolvePattern(PatternType pattern) {
  static const StandardBossAttackPattern kStandard;
  static const ActionWaveBossAttackPattern kJumpAction(
      PatternType::JumpAction, Obstacle::Type::BossAttackLow);
  static const ActionWaveBossAttackPattern kSlideAction(
      PatternType::SlideAction, Obstacle::Type::BossAttackHigh);
  static const SequentialWaveBossAttackPattern kSequentialWave;
  static const DoubleWaveBossAttackPattern kDoubleWave;

  static const IBossAttackPattern *const kPatternTable[static_cast<size_t>(
      PatternType::Count)] = {
      &kStandard,
      &kJumpAction,
      &kSlideAction,
      &kSequentialWave,
      &kDoubleWave,
  };
  const size_t idx = static_cast<size_t>(pattern);
  return (idx < static_cast<size_t>(PatternType::Count)) ? kPatternTable[idx]
                                                         : &kStandard;
}

void BossBattleController::Reset() {
  bossAttackTimer_ = 0.0f;
  currentReflectLane_ = kNoReflectLane;
  attackQueue_.clear();
  lastPatternIndex_ = -1;
  currentPattern_ = PatternType::Standard;
}

void BossBattleController::SpawnAttack(StageSettings *stageSettings, int lane,
                                       Obstacle::Type type) {
  if (!stageSettings)
    return;

  struct BossAttackSpawnSpec {
    Obstacle::Type type;
    float baseY;
    bool addHalfHeight;
  };
  static constexpr BossAttackSpawnSpec kSpawnSpecs[] = {
      {Obstacle::Type::BossAttack, kBaseSpawnY, true},
      {Obstacle::Type::BossAttackReflectable, kBaseSpawnY, true},
      {Obstacle::Type::BossAttackLow, 2.5f, false},  // StageSettings::kObstacleSpawnYLow
      {Obstacle::Type::BossAttackHigh, 4.6f, false}, // StageSettings::kObstacleSpawnYHigh
  };
  float targetY = kBaseSpawnY;
  bool addHalfHeight = false;
  for (const auto &spec : kSpawnSpecs) {
    if (spec.type == type) {
      targetY = spec.baseY;
      addHalfHeight = spec.addHalfHeight;
      break;
    }
  }

  for (int j = 0; j < stageSettings->GetMaxObstacles(); j++) {
    Obstacle *obs = stageSettings->GetObstacle(j);
    if (!obs->GetIsActive()) {
      obs->SetType(type);
      obs->SetDropHeight(bossAttackDropHeight_);
      obs->SetFallDuration(bossAttackFallDuration_);
      obs->SetReflectArcHeight(bossReflectArcHeight_);
      obs->SetReflectDuration(bossReflectDuration_);
      float x = (lane - 1) * stageSettings->GetLaneWidth();
      float finalY =
          targetY + (addHalfHeight ? obs->GetCollisionHeight() * kHalfFactor : 0.0f);
      obs->Spawn(x, finalY, bossAttackSpawnZ_);
      break;
    }
  }
}

void BossBattleController::EnqueuePattern(PatternType pattern) {
  if (const IBossAttackPattern *strategy = ResolvePattern(pattern)) {
    EnqueuePattern(*strategy);
  }
}

void BossBattleController::EnqueuePattern(const IBossAttackPattern &pattern) {
  currentPattern_ = pattern.GetType();
  pattern.BuildAttacks(attackQueue_, kLaneCount);
}

BossBattleController::PatternType
BossBattleController::SelectNextPattern(int bossHP) {
  struct HpPhasePool {
    int minHp;
    std::vector<PatternType> pool;
  };
  static const HpPhasePool kHpPhasePools[] = {
      // 序盤: 基本攻撃、時間差ウェーブ、ジャンプアクション
      {4,
       {PatternType::Standard, PatternType::SequentialWave,
        PatternType::JumpAction, PatternType::Standard}},
      // 中盤: 全パターンがバランスよく登場
      {2,
       {PatternType::Standard, PatternType::JumpAction,
        PatternType::SlideAction, PatternType::SequentialWave,
        PatternType::DoubleWave}},
      // 終盤（激化）: アクション強制やウェーブ攻撃の比率が増加
      {0,
       {PatternType::JumpAction, PatternType::SlideAction,
        PatternType::SequentialWave, PatternType::DoubleWave}},
  };

  const std::vector<PatternType> *selectedPool = &kHpPhasePools[2].pool;
  for (const auto &phase : kHpPhasePools) {
    if (bossHP >= phase.minHp) {
      selectedPool = &phase.pool;
      break;
    }
  }
  const auto &pool = *selectedPool;

  // 直前と同じパターンが連続しにくいように選択
  PatternType selected = pool[rand() % pool.size()];
  if (pool.size() > 1 && static_cast<int>(selected) == lastPatternIndex_) {
    selected = pool[(rand() + 1) % pool.size()];
  }
  lastPatternIndex_ = static_cast<int>(selected);
  return selected;
}

void BossBattleController::Update(float timeScale, Boss *boss,
                                  StageSettings *stageSettings,
                                  GameSceneEffect *effectManager,
                                  GameCameraController *cameraController) {
  if (!boss || !stageSettings)
    return;

  // ボス戦中はボスアイテムのクールタイムを満タンに維持
  float bossItemDuration =
      stageSettings->GetItemCoolDownDuration(Obstacle::Type::BossItem);
  stageSettings->SetItemCoolDownTimer(Obstacle::Type::BossItem,
                                      bossItemDuration);

  currentReflectLane_ = kNoReflectLane;

  if (boss->GetIsActive() && boss->GetState() == BossState::Battle) {
    // 攻撃キューの更新・スポーン
    if (!attackQueue_.empty()) {
      for (auto it = attackQueue_.begin(); it != attackQueue_.end();) {
        it->delayFrames -= timeScale;
        if (it->delayFrames <= 0.0f) {
          SpawnAttack(stageSettings, it->lane, it->type);
          it = attackQueue_.erase(it);
        } else {
          ++it;
        }
      }
    }

    // キューが空のときにインターバルタイマーを進める（約2秒に1回）
    if (attackQueue_.empty()) {
      bossAttackTimer_ += timeScale;
      if (bossAttackTimer_ >= kAttackIntervalFrames) {
        bossAttackTimer_ -= kAttackIntervalFrames;
        PatternType nextPattern = SelectNextPattern(boss->GetHP());
        EnqueuePattern(nextPattern);
      }
    }

    // 跳ね返し入力判定 (キーボード 1/2/3 または コントローラー X/Y/B)
    struct ReflectInputBinding {
      int key;
      int numpadKey;
      WORD padButton;
    };
    static constexpr ReflectInputBinding kReflectBindings[kLaneCount] = {
        {DIK_1, DIK_NUMPAD1, XINPUT_GAMEPAD_X},
        {DIK_2, DIK_NUMPAD2, XINPUT_GAMEPAD_Y},
        {DIK_3, DIK_NUMPAD3, XINPUT_GAMEPAD_B},
    };
    bool pushLane[kLaneCount];
    for (int laneIdx = 0; laneIdx < kLaneCount; ++laneIdx) {
      const auto &b = kReflectBindings[laneIdx];
      pushLane[laneIdx] = Input::PushKey(b.key) ||
                          Input::PushKey(b.numpadKey) ||
                          GamePadInput::PushButton(b.padButton);
    }

    AABB bossAABB =
        Collision::MakeAABB(boss->GetTransform(), kBossAABBSize, kBossAABBSize,
                            kBossAABBSize);

    for (int j = 0; j < stageSettings->GetMaxObstacles(); j++) {
      Obstacle *obs = stageSettings->GetObstacle(j);
      if (!obs || !obs->GetIsActive())
        continue;

      // 着地時の砂煙エフェクト＆着地音
      if (obs->GetJustLanded()) {
        if (effectManager) {
          effectManager->EmitDust(obs->GetTransform().translate);
          effectManager->EmitBossImpact(obs->GetTransform().translate);
        }
        SoundManager::GetInstance()->PlaySE(SoundManager::SE::BossLand);
      }

      if (obs->GetType() == Obstacle::Type::BossAttackReflectable &&
          !obs->GetIsReflected() && !obs->GetIsFalling()) {
        float obsX = obs->GetTransform().translate.x;
        float laneW = stageSettings->GetLaneWidth();
        int lane = 1; // 0:画面左([1]/X), 1:画面中央([2]/Y), 2:画面右([3]/B)
        // ボス戦カメラ（Y回転180度）ではワールド+Xが画面左、ワールド-Xが画面右に見える
        float halfLaneW = laneW * kHalfFactor;
        if (obsX > halfLaneW)
          lane = 0;
        else if (obsX < -halfLaneW)
          lane = 2;

        float z = obs->GetTransform().translate.z;
        if (z > bossAttackReflectMinZ_ && z < kAttackReflectMaxZ) {
          currentReflectLane_ = lane;

          if (lane >= 0 && lane < kLaneCount && pushLane[lane]) {
            obs->SetReflectArcHeight(bossReflectArcHeight_);
            obs->SetReflectDuration(bossReflectDuration_);
            obs->SetReflected(true);
            obs->SetReflectedTarget(boss->GetTransform().translate);
            totalReflectCount_++;
            SoundManager::GetInstance()->PlaySE(SoundManager::SE::BossReflect);
            GamePadInput::Rumble(kReflectRumbleDuration, kReflectRumbleSpeed,
                                 kReflectRumbleSpeed);
            if (effectManager) {
              effectManager->EmitItemGet(obs->GetTransform().translate, 1);
            }
            if (cameraController) {
              cameraController->ShakeReflect();
            }
          }
        }
      } else if (obs->GetIsReflected()) {
        // ボスの最新位置を追従
        obs->SetReflectedTarget(boss->GetTransform().translate);

        // 跳ね返った障害物とボスとの当たり判定
        AABB obsAABB = Collision::MakeAABB(
            obs->GetTransform(), obs->GetCollisionWidth(),
            obs->GetCollisionHeight(), obs->GetCollisionDepth());

        if ((obs->GetReflectProgress() >= kReflectHitMinProgress &&
             Collision::CheckAABB(bossAABB, obsAABB)) ||
            obs->GetReflectProgress() >= 1.0f) {
          obs->Deactivate();
          boss->OnDamage();
          SoundManager::GetInstance()->PlaySE(SoundManager::SE::BossHit);
          if (effectManager) {
            effectManager->EmitObstacleBreak(boss->GetTransform().translate);
            effectManager->EmitBossImpact(boss->GetTransform().translate);
          }
          if (cameraController) {
            cameraController->ShakeDefeat();
          }

          if (boss->GetState() == BossState::Defeat) {
            SoundManager::GetInstance()->PlaySE(SoundManager::SE::BossDefeat);
            GamePadInput::Rumble(kDefeatRumbleDuration, kMaxRumbleSpeed,
                                 kMaxRumbleSpeed);
            if (effectManager) {
              effectManager->EmitItemGet(boss->GetTransform().translate, 0);
              effectManager->EmitObstacleBreak(boss->GetTransform().translate);
              effectManager->EmitBossImpact(boss->GetTransform().translate);
            }
            if (cameraController) {
              cameraController->ShakeBossDefeat();
            }
            attackQueue_.clear();
            // 画面内のボス攻撃をすべて消す
            for (int k = 0; k < stageSettings->GetMaxObstacles(); k++) {
              Obstacle *o = stageSettings->GetObstacle(k);
              if (o && o->GetIsActive() && o->IsBossAttackType()) {
                o->OnBlowAway();
              }
            }
          }
        }
      }
    }
  }
}

void BossBattleController::ImGui(Boss *boss,
                                 GameCameraController *cameraController,
                                 bool isPlayingBoss,
                                 bool isCameraTransitioning) {
#ifdef _USE_IMGUI
  if (boss && boss->GetIsActive()) {
    if (ImGui::TreeNode("ボス情報")) {
      ImGui::Text("HP: %d / %d", boss->GetHP(), boss->GetMaxHP());
      Vector3 targetPos = boss->GetTargetPos();
      if (ImGui::DragFloat3("ボス目標位置", &targetPos.x, 0.1f)) {
        boss->SetTargetPos(targetPos);
      }
      ImGui::DragFloat("攻撃生成距離 Z", &bossAttackSpawnZ_, 0.5f, -100.0f,
                       0.0f, "%.1f m");
      ImGui::DragFloat("攻撃落下開始高度", &bossAttackDropHeight_, 0.5f,
                       5.0f, 40.0f, "%.1f m");
      ImGui::DragFloat("攻撃落下フレーム数", &bossAttackFallDuration_, 1.0f,
                       5.0f, 60.0f, "%.0f frames");
      ImGui::DragFloat("反射可能最小距離 Z", &bossAttackReflectMinZ_, 0.5f, -40.0f,
                       0.0f, "%.1f m");
      ImGui::DragFloat("反射円弧の高さ", &bossReflectArcHeight_, 0.2f,
                       1.0f, 25.0f, "%.1f m");
      ImGui::DragFloat("反射飛翔フレーム数", &bossReflectDuration_, 1.0f,
                       10.0f, 120.0f, "%.0f frames");
      ImGui::Text("プレイヤーまでの攻撃生成距離: %.1f m", -bossAttackSpawnZ_);

      ImGui::Separator();
      ImGui::Text("攻撃パターン:");
      const char *patternNames[] = {
          "通常 (安全1 / ボム1 / 反射弾1)",
          "ジャンプアクション (低波 + 反射弾)",
          "スライドアクション (高アーチ + 反射弾)",
          "連続ウェーブ (左->右 または 右->左)",
          "二重ウェーブ (2段メテオ)"};
      ImGui::Text("現在のパターン: %s",
                  patternNames[static_cast<int>(currentPattern_)]);
      ImGui::Text("待機中攻撃数: %zu 発", attackQueue_.size());
      ImGui::Text("攻撃間隔タイマー: %.1f / %.1f", bossAttackTimer_,
                  kAttackIntervalFrames);

      struct PatternTriggerButton {
        const char *label;
        PatternType type;
        bool sameLine;
      };
      static constexpr PatternTriggerButton kPatternButtons[] = {
          {"発動: 通常", PatternType::Standard, false},
          {"発動: ジャンプ", PatternType::JumpAction, true},
          {"発動: スライド", PatternType::SlideAction, false},
          {"発動: 連続ウェーブ", PatternType::SequentialWave, true},
          {"発動: 二重ウェーブ", PatternType::DoubleWave, false},
      };
      for (const auto &btn : kPatternButtons) {
        if (btn.sameLine) {
          ImGui::SameLine();
        }
        if (ImGui::Button(btn.label)) {
          TriggerPattern(btn.type);
        }
      }

      ImGui::Separator();
      ImGui::Text("ボスカメラ設定:");
      if (ImGui::DragFloat3("ボスカメラ位置", &bossCameraTranslate_.x, 0.1f)) {
        if (isPlayingBoss && !isCameraTransitioning && cameraController) {
          Transform ct = cameraController->GetTransform();
          ct.translate = bossCameraTranslate_;
          cameraController->SetTransform(ct);
        }
      }
      if (ImGui::DragFloat3("ボスカメラ回転", &bossCameraRotate_.x, 0.01f)) {
        if (isPlayingBoss && !isCameraTransitioning && cameraController) {
          Transform ct = cameraController->GetTransform();
          ct.rotate = bossCameraRotate_;
          cameraController->SetTransform(ct);
        }
      }
      ImGui::TreePop();
    }
  }
#endif
}

