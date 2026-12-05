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
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <imgui.h>
#include <nlohmann/json.hpp>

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
  currentEffectiveInterval_ = attackIntervalFrames_;
  currentReflectLane_ = kNoReflectLane;
  attackQueue_.clear();
  lastPatternIndex_ = -1;
  lastScriptedPatternId_.clear();
  currentPattern_ = PatternType::Standard;
  currentPatternName_ = "通常";
}

namespace {
Obstacle::Type ParseBossAttackType(const std::string &str) {
  std::string lower = str;
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (lower == "bossattackreflectable" || lower == "reflect" ||
      lower == "reflectable") {
    return Obstacle::Type::BossAttackReflectable;
  }
  if (lower == "bossattacklow" || lower == "low" || lower == "jump") {
    return Obstacle::Type::BossAttackLow;
  }
  if (lower == "bossattackhigh" || lower == "high" || lower == "slide") {
    return Obstacle::Type::BossAttackHigh;
  }
  return Obstacle::Type::BossAttack;
}

Vector3 ReadBossVec3(const nlohmann::json &j, const Vector3 &fallback) {
  if (j.is_array() && j.size() >= 3 && j[0].is_number() && j[1].is_number() &&
      j[2].is_number()) {
    return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()};
  }
  return fallback;
}

Vector4 ReadBossVec4(const nlohmann::json &j, const Vector4 &fallback) {
  if (j.is_array() && j.size() >= 4 && j[0].is_number() && j[1].is_number() &&
      j[2].is_number() && j[3].is_number()) {
    return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>(),
            j[3].get<float>()};
  }
  return fallback;
}
} // namespace

bool BossBattleController::LoadConfigFromJson(const std::string &filePath,
                                              Boss *boss) {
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

    // 1. ボスステータス・演出パラメータ
    if (boss && root.contains("bossStatus") && root["bossStatus"].is_object()) {
      const auto &bs = root["bossStatus"];
      if (bs.contains("maxHP"))
        boss->SetMaxHP(bs["maxHP"].get<int>());
      if (bs.contains("startPos"))
        boss->SetDefaultStartPos(
            ReadBossVec3(bs["startPos"], boss->GetDefaultStartPos()));
      if (bs.contains("targetPos"))
        boss->SetDefaultTargetPos(
            ReadBossVec3(bs["targetPos"], boss->GetDefaultTargetPos()));
      if (bs.contains("scale"))
        boss->SetDefaultScale(
            ReadBossVec3(bs["scale"], boss->GetDefaultScale()));
      if (bs.contains("damageFlashDuration"))
        boss->SetDamageFlashDuration(bs["damageFlashDuration"].get<float>());
      if (bs.contains("damageColor"))
        boss->SetDamageColor(
            ReadBossVec4(bs["damageColor"], boss->GetDamageColor()));
      if (bs.contains("appearanceDuration"))
        boss->SetAppearanceDuration(bs["appearanceDuration"].get<float>());
      if (bs.contains("appearanceMaxShake"))
        boss->SetAppearanceMaxShake(bs["appearanceMaxShake"].get<float>());
      if (bs.contains("battleAnimSpeed"))
        boss->SetBattleAnimSpeed(bs["battleAnimSpeed"].get<float>());
      if (bs.contains("battleBobbingAmplitude"))
        boss->SetBattleBobbingAmplitude(
            bs["battleBobbingAmplitude"].get<float>());
      if (bs.contains("defeatDuration"))
        boss->SetDefeatDuration(bs["defeatDuration"].get<float>());
      if (bs.contains("defeatSinkSpeed"))
        boss->SetDefeatSinkSpeed(bs["defeatSinkSpeed"].get<float>());
      if (bs.contains("victoryRiseSpeed"))
        boss->SetVictoryRiseSpeed(bs["victoryRiseSpeed"].get<float>());
    }

    // 2. 戦闘ルールパラメータ
    if (root.contains("combat") && root["combat"].is_object()) {
      const auto &cb = root["combat"];
      if (cb.contains("attackIntervalFrames"))
        attackIntervalFrames_ =
            (std::max)(15.0f, cb["attackIntervalFrames"].get<float>());
      if (cb.contains("bossAABBSize"))
        bossAABBSize_ = (std::max)(0.5f, cb["bossAABBSize"].get<float>());
      if (cb.contains("attackReflectMaxZ"))
        attackReflectMaxZ_ = cb["attackReflectMaxZ"].get<float>();
      if (cb.contains("reflectHitMinProgress"))
        reflectHitMinProgress_ =
            std::clamp(cb["reflectHitMinProgress"].get<float>(), 0.0f, 1.0f);
      if (cb.contains("spawnY") && cb["spawnY"].is_object()) {
        const auto &sy = cb["spawnY"];
        if (sy.contains("normal"))
          spawnYNormal_ = sy["normal"].get<float>();
        if (sy.contains("reflectable"))
          spawnYReflectable_ = sy["reflectable"].get<float>();
        if (sy.contains("low"))
          spawnYLow_ = sy["low"].get<float>();
        if (sy.contains("high"))
          spawnYHigh_ = sy["high"].get<float>();
      }
      currentEffectiveInterval_ = attackIntervalFrames_;
    }

    // 3. 外部スクリプト攻撃パターン
    if (root.contains("patterns") && root["patterns"].is_array() &&
        !root["patterns"].empty()) {
      scriptedPatterns_.clear();
      for (const auto &pj : root["patterns"]) {
        if (!pj.is_object())
          continue;
        ScriptedBossPattern pat;
        pat.id = pj.value("id", "pattern");
        pat.name = pj.value("name", pat.id);
        pat.allowMirror = pj.value("allowMirror", false);
        pat.intervalMultiplier =
            (std::max)(0.3f, pj.value("intervalMultiplier", 1.0f));
        if (pj.contains("attacks") && pj["attacks"].is_array()) {
          for (const auto &aj : pj["attacks"]) {
            if (!aj.is_object())
              continue;
            ScriptedAttackCommand cmd;
            cmd.delayFrames = (std::max)(0.0f, aj.value("delayFrames", 0.0f));
            if (aj.contains("lane")) {
              if (aj["lane"].is_number_integer()) {
                cmd.fixedLane = std::clamp(aj["lane"].get<int>(), 0, kLaneCount - 1);
                cmd.laneMode.clear();
              } else if (aj["lane"].is_string()) {
                cmd.fixedLane = -1;
                cmd.laneMode = aj["lane"].get<std::string>();
              }
            }
            cmd.type = ParseBossAttackType(
                aj.value("type", std::string("BossAttack")));
            pat.attacks.push_back(std::move(cmd));
          }
        }
        if (!pat.attacks.empty()) {
          scriptedPatterns_.push_back(std::move(pat));
        }
      }
      useScriptedPatterns_ = !scriptedPatterns_.empty();
    }

    // 4. HP段階別フェーズテーブル
    if (root.contains("hpPhases") && root["hpPhases"].is_array() &&
        !root["hpPhases"].empty()) {
      hpPhases_.clear();
      for (const auto &phj : root["hpPhases"]) {
        if (!phj.is_object())
          continue;
        BossHpPhaseConfig phase;
        phase.name = phj.value("name", "Phase");
        phase.minHp = phj.value("minHp", 0);
        phase.attackIntervalMultiplier =
            (std::max)(0.3f, phj.value("attackIntervalMultiplier", 1.0f));
        if (phj.contains("patternIds") && phj["patternIds"].is_array()) {
          for (const auto &idj : phj["patternIds"]) {
            if (idj.is_string()) {
              phase.patternIds.push_back(idj.get<std::string>());
            }
          }
        }
        if (!phase.patternIds.empty()) {
          hpPhases_.push_back(std::move(phase));
        }
      }
      std::sort(hpPhases_.begin(), hpPhases_.end(),
                [](const BossHpPhaseConfig &a, const BossHpPhaseConfig &b) {
                  return a.minHp > b.minHp;
                });
    }

    return true;
  } catch (const std::exception &) {
    return false;
  }
}

const BossBattleController::ScriptedBossPattern *
BossBattleController::FindScriptedPattern(const std::string &id) const {
  for (const auto &pat : scriptedPatterns_) {
    if (pat.id == id) {
      return &pat;
    }
  }
  return nullptr;
}

void BossBattleController::EnqueueScriptedPattern(
    const ScriptedBossPattern &pattern, float phaseIntervalMult) {
  const bool mirror = pattern.allowMirror && (std::rand() % 2 == 1);
  const int safeLane = std::rand() % kLaneCount;
  const int reflectLane =
      (safeLane + 1 + std::rand() % (kLaneCount - 1)) % kLaneCount;
  const int randomEdgeLane = (std::rand() % 2 == 0) ? 0 : (kLaneCount - 1);

  currentPatternName_ = pattern.name + (mirror ? " (反転)" : "");
  currentEffectiveInterval_ =
      attackIntervalFrames_ * phaseIntervalMult * pattern.intervalMultiplier;

  for (const auto &cmd : pattern.attacks) {
    if (cmd.fixedLane >= 0) {
      int lane = mirror ? (kLaneCount - 1 - cmd.fixedLane) : cmd.fixedLane;
      attackQueue_.push_back({cmd.delayFrames, lane, cmd.type});
      continue;
    }

    if (cmd.laneMode == "all") {
      for (int i = 0; i < kLaneCount; ++i) {
        attackQueue_.push_back({cmd.delayFrames, i, cmd.type});
      }
    } else if (cmd.laneMode == "reflect") {
      attackQueue_.push_back({cmd.delayFrames, reflectLane, cmd.type});
    } else if (cmd.laneMode == "safe") {
      attackQueue_.push_back({cmd.delayFrames, safeLane, cmd.type});
    } else if (cmd.laneMode == "other") {
      for (int i = 0; i < kLaneCount; ++i) {
        if (i != safeLane && i != reflectLane) {
          attackQueue_.push_back({cmd.delayFrames, i, cmd.type});
        }
      }
    } else if (cmd.laneMode == "randomEdge") {
      attackQueue_.push_back({cmd.delayFrames, randomEdgeLane, cmd.type});
    } else {
      int lane = std::rand() % kLaneCount;
      attackQueue_.push_back({cmd.delayFrames, lane, cmd.type});
    }
  }
}

bool BossBattleController::TriggerScriptedPattern(const std::string &patternId) {
  const ScriptedBossPattern *pat = FindScriptedPattern(patternId);
  if (!pat) {
    return false;
  }
  attackQueue_.clear();
  lastScriptedPatternId_ = pat->id;
  EnqueueScriptedPattern(*pat, 1.0f);
  return true;
}

void BossBattleController::TriggerNextPatternByHP(int bossHP) {
  if (useScriptedPatterns_ && !scriptedPatterns_.empty()) {
    const BossHpPhaseConfig *activePhase = nullptr;
    for (const auto &phase : hpPhases_) {
      if (bossHP >= phase.minHp) {
        activePhase = &phase;
        break;
      }
    }

    if (activePhase && !activePhase->patternIds.empty()) {
      const auto &pool = activePhase->patternIds;
      std::string chosenId = pool[std::rand() % pool.size()];
      if (pool.size() > 1 && chosenId == lastScriptedPatternId_) {
        chosenId = pool[(std::rand() + 1) % pool.size()];
      }
      if (const ScriptedBossPattern *pat = FindScriptedPattern(chosenId)) {
        lastScriptedPatternId_ = pat->id;
        EnqueueScriptedPattern(*pat, activePhase->attackIntervalMultiplier);
        return;
      }
    }

    const auto &pat = scriptedPatterns_[std::rand() % scriptedPatterns_.size()];
    lastScriptedPatternId_ = pat.id;
    EnqueueScriptedPattern(pat, 1.0f);
    return;
  }

  PatternType nextPattern = SelectNextPattern(bossHP);
  EnqueuePattern(nextPattern);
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
  const BossAttackSpawnSpec kSpawnSpecs[] = {
      {Obstacle::Type::BossAttack, spawnYNormal_, true},
      {Obstacle::Type::BossAttackReflectable, spawnYReflectable_, true},
      {Obstacle::Type::BossAttackLow, spawnYLow_, false},
      {Obstacle::Type::BossAttackHigh, spawnYHigh_, false},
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

    // キューが空のときにインターバルタイマーを進める
    if (attackQueue_.empty()) {
      bossAttackTimer_ += timeScale;
      if (bossAttackTimer_ >= currentEffectiveInterval_) {
        bossAttackTimer_ -= currentEffectiveInterval_;
        TriggerNextPatternByHP(boss->GetHP());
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
        Collision::MakeAABB(boss->GetTransform(), bossAABBSize_, bossAABBSize_,
                            bossAABBSize_);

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
        if (z > bossAttackReflectMinZ_ && z < attackReflectMaxZ_) {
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

        if ((obs->GetReflectProgress() >= reflectHitMinProgress_ &&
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
      ImGui::Text("攻撃パターン (%s):",
                  useScriptedPatterns_ ? "外部JSONスクリプト駆動" : "内蔵フォールバック");
      ImGui::Text("現在のパターン: %s", currentPatternName_.c_str());
      ImGui::Text("待機中攻撃数: %zu 発", attackQueue_.size());
      ImGui::Text("攻撃間隔タイマー: %.1f / %.1f", bossAttackTimer_,
                  currentEffectiveInterval_);
      if (ImGui::Button("ボス設定・攻撃パターン再読込 (BossAttackPatterns.json)")) {
        LoadConfigFromJson(kDefaultBossConfigPath, boss);
      }

      if (useScriptedPatterns_ && !scriptedPatterns_.empty()) {
        for (size_t i = 0; i < scriptedPatterns_.size(); ++i) {
          if (i % 2 == 1) {
            ImGui::SameLine();
          }
          std::string label = "発動: " + scriptedPatterns_[i].id;
          if (ImGui::Button(label.c_str())) {
            TriggerScriptedPattern(scriptedPatterns_[i].id);
          }
        }
      } else {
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

