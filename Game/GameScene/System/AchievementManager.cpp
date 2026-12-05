#include "AchievementManager.h"
#include "ScoreManager.h"
#include "SoundManager.h"
#include <Draw.h>
#include <Resource/Texture.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <imgui.h>
#include <nlohmann/json.hpp>


AchievementManager::AchievementManager() = default;

void AchievementManager::Initialize() {
  achievements_.clear();
  activeNotifications_.clear();
  pendingNotifications_.clear();
  totalScoreEarned_ = 0.0f;

  Texture tex;
  toastBgTexture_ = tex.CreateTexture("Resources/Texture/UI/ui_card_bg.png");
  toastFrameTexture_ =
      tex.CreateTexture("Resources/Texture/UI/ui_card_frame_white.png");

  if (!LoadFromJson(kDefaultAchievementsFilePath)) {
    RegisterDefaultAchievements();
  }
}

namespace {
AchievementRarity ParseRarityString(const std::string &str) {
  if (str == "Rare")
    return AchievementRarity::Rare;
  if (str == "SuperRare")
    return AchievementRarity::SuperRare;
  if (str == "Secret")
    return AchievementRarity::Secret;
  return AchievementRarity::Common;
}

ValueGetterFunc ResolveProgressMetricGetter(const std::string &metric) {
  if (metric == "distance")
    return [](const AchievementContext &c) { return c.distance; };
  if (metric == "bonusEnemyHitCount")
    return [](const AchievementContext &c) {
      return static_cast<float>(c.bonusEnemyHitCount);
    };
  if (metric == "score")
    return [](const AchievementContext &c) { return c.score; };
  if (metric == "jumpCount")
    return [](const AchievementContext &c) {
      return static_cast<float>(c.jumpCount);
    };
  if (metric == "rollCount")
    return [](const AchievementContext &c) {
      return static_cast<float>(c.rollCount);
    };
  if (metric == "laneChangeCount")
    return [](const AchievementContext &c) {
      return static_cast<float>(c.laneChangeCount);
    };
  if (metric == "oneLaneClearCount")
    return [](const AchievementContext &c) {
      return static_cast<float>(c.oneLaneClearCount);
    };
  if (metric == "unMovedTime")
    return [](const AchievementContext &c) { return c.unMovedTime; };
  if (metric == "barrierBlockCount")
    return [](const AchievementContext &c) {
      return static_cast<float>(c.barrierBlockCount);
    };
  if (metric == "clearBombCount")
    return [](const AchievementContext &c) {
      return static_cast<float>(c.clearBombCount);
    };
  if (metric == "itemGetCount")
    return [](const AchievementContext &c) {
      return static_cast<float>(c.itemGetCount);
    };
  if (metric == "playTime")
    return [](const AchievementContext &c) { return c.playTime; };
  if (metric == "bossReflectCount")
    return [](const AchievementContext &c) {
      return static_cast<float>(c.bossReflectCount);
    };
  return nullptr;
}

AchievementConditionFunc ResolveConditionMetricFunc(const std::string &metric) {
  if (metric == "isOneLaneMode")
    return [](const AchievementContext &c) { return c.isOneLaneMode; };
  if (metric == "isBossBattle")
    return [](const AchievementContext &c) { return c.isBossBattle; };
  if (metric == "isBossDefeated")
    return [](const AchievementContext &c) { return c.isBossDefeated; };
  if (metric == "isFirstPerson")
    return [](const AchievementContext &c) { return c.isFirstPerson; };
  if (metric == "isDistanceFirstPlace")
    return [](const AchievementContext &c) { return c.isDistanceFirstPlace; };
  return nullptr;
}
} // namespace

bool AchievementManager::LoadFromJson(const std::string &filePath) {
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

    if (!root.contains("achievements") || !root["achievements"].is_array() ||
        root["achievements"].empty()) {
      return false;
    }

    achievements_.clear();
    activeNotifications_.clear();
    pendingNotifications_.clear();
    totalScoreEarned_ = 0.0f;

    for (const auto &aj : root["achievements"]) {
      if (!aj.is_object())
        continue;
      std::string id = aj.value("id", "");
      std::string title = aj.value("title", id);
      std::string desc = aj.value("description", "");
      float reward = aj.value("scoreReward", 0.0f);
      std::string kind = aj.value("kind", "progress");
      std::string metric = aj.value("metric", "");
      AchievementRarity rarity =
          ParseRarityString(aj.value("rarity", std::string("Common")));

      if (id.empty() || metric.empty())
        continue;

      if (kind == "condition") {
        auto condFunc = ResolveConditionMetricFunc(metric);
        if (condFunc) {
          RegisterCondition(id, title, desc, reward, std::move(condFunc),
                            rarity);
        }
      } else {
        auto getter = ResolveProgressMetricGetter(metric);
        if (getter) {
          float targetVal = aj.value("targetValue", 1.0f);
          std::string unit = aj.value("unit", "");
          RegisterProgress(id, title, desc, reward, targetVal,
                           std::move(getter), unit, rarity);
        }
      }
    }

    return !achievements_.empty();
  } catch (const std::exception &) {
    return false;
  }
}

Achievement *
AchievementManager::AddAchievement(std::unique_ptr<Achievement> achievement) {
  if (!achievement)
    return nullptr;
  Achievement *ptr = achievement.get();
  achievements_.push_back(std::move(achievement));
  return ptr;
}

Achievement *AchievementManager::RegisterProgress(
    const std::string &id, const std::string &title,
    const std::string &description, float scoreReward, float targetValue,
    ValueGetterFunc valueGetter, const std::string &unit,
    AchievementRarity rarity) {
  auto ach = std::make_unique<ProgressAchievement>(
      id, title, description, scoreReward, targetValue, std::move(valueGetter),
      unit, rarity);
  return AddAchievement(std::move(ach));
}

Achievement *AchievementManager::RegisterCondition(
    const std::string &id, const std::string &title,
    const std::string &description, float scoreReward,
    AchievementConditionFunc conditionFunc, AchievementRarity rarity,
    AchievementProgressFunc progressFunc,
    AchievementProgressTextFunc progressTextFunc) {
  auto ach = std::make_unique<ConditionAchievement>(
      id, title, description, scoreReward, std::move(conditionFunc), rarity,
      std::move(progressFunc), std::move(progressTextFunc));
  return AddAchievement(std::move(ach));
}

void AchievementManager::RegisterDefaultAchievements() {
  // ==========================================================================================
  // 【実績の追加ガイド】
  // ここに実績をどんどん追加していくことができます！
  //
  // ■ 目標値型（距離、スコア、撃破数など）:
  //   RegisterProgress("ID", "タイトル", "説明文", 加点スコア, 目標値,
  //                    [](const AchievementContext& ctx) { return ctx.xxx; },
  //                    "単位", AchievementRarity::Common / Rare / SuperRare / Secret);
  //
  // ■ 条件判定型（フラグ、複合条件など）:
  //   RegisterCondition("ID", "タイトル", "説明文", 加点スコア,
  //                     [](const AchievementContext& ctx) { return ctx.xxx; },
  //                     AchievementRarity::Common / Rare / SuperRare / Secret);
  //
  // ※ AchievementRarity::Secret を指定した実績は、タイトル画面の実績一覧（モーダル）に
  //    表示されない隠し実績（シークレット）になります。解除時には特別な金枠で通知されます。
  //
  // ■ 独自クラス型（複雑な状態を持つ実績など）:
  //   AddAchievement(std::make_unique<MyCustomAchievement>(...));
  // ==========================================================================================

  // --- 1. 走行距離系実績 ---
  RegisterProgress(
      "dist_500", "ペンギン散歩", "走行距離500mを突破する", 200.0f, 500.0f,
      [](const AchievementContext &ctx) { return ctx.distance; }, "m",
      AchievementRarity::Common);

  RegisterProgress(
      "dist_1000", "俊足のランナー", "走行距離1000mを突破する", 500.0f, 1000.0f,
      [](const AchievementContext &ctx) { return ctx.distance; }, "m",
      AchievementRarity::Common);

  RegisterProgress(
      "dist_2000", "氷原の覇者", "走行距離2000mを突破する", 1000.0f, 2000.0f,
      [](const AchievementContext &ctx) { return ctx.distance; }, "m",
      AchievementRarity::Rare);

  RegisterProgress(
      "dist_5000", "南極点到達！", "走行距離5000mを突破する", 2000.0f, 5000.0f,
      [](const AchievementContext &ctx) { return ctx.distance; }, "m",
      AchievementRarity::SuperRare);

  // --- 2. ボーナス敵撃破系実績 ---
  RegisterProgress(
      "bonus_1", "初撃破！", "ボーナス敵を1体吹っ飛ばす", 300.0f, 1.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.bonusEnemyHitCount);
      },
      "体", AchievementRarity::Common);

  RegisterProgress(
      "bonus_3", "ボーナスコレクター", "ボーナス敵を累計3体吹っ飛ばす", 800.0f,
      3.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.bonusEnemyHitCount);
      },
      "体", AchievementRarity::Rare);

  RegisterProgress(
      "bonus_5", "ボーナスハンター", "ボーナス敵を累計5体吹っ飛ばす", 1500.0f,
      5.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.bonusEnemyHitCount);
      },
      "体", AchievementRarity::SuperRare);

  RegisterProgress(
      "bonus_10", "雪だるまバスター", "ボーナス敵を累計10体吹っ飛ばす", 2500.0f,
      10.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.bonusEnemyHitCount);
      },
      "体", AchievementRarity::SuperRare);

  // --- 3. スコア到達系実績 ---
  RegisterProgress(
      "score_1000", "スコアスターター", "スコア1,000ptを突破する", 300.0f,
      1000.0f, [](const AchievementContext &ctx) { return ctx.score; }, "pt",
      AchievementRarity::Common);

  RegisterProgress(
      "score_3000", "ハイスコアラー", "スコア3,000ptを突破する", 1000.0f,
      3000.0f, [](const AchievementContext &ctx) { return ctx.score; }, "pt",
      AchievementRarity::Rare);

  RegisterProgress(
      "score_5000", "スコアマスター", "スコア5,000ptを突破する", 2500.0f,
      5000.0f, [](const AchievementContext &ctx) { return ctx.score; }, "pt",
      AchievementRarity::SuperRare);

  RegisterProgress(
      "score_10000", "レジェンドペンギン", "スコア10,000ptを突破する", 3000.0f,
      10000.0f, [](const AchievementContext &ctx) { return ctx.score; }, "pt",
      AchievementRarity::SuperRare);

  // --- 4. アクション・特殊モード系実績 ---
  RegisterProgress(
      "jump_10", "ジャンピングスター", "ジャンプを累計10回行う", 300.0f, 10.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.jumpCount);
      },
      "回", AchievementRarity::Common);

  RegisterProgress(
      "jump_30", "空飛ぶペンギン", "ジャンプを累計30回行う", 800.0f, 30.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.jumpCount);
      },
      "回", AchievementRarity::Rare);

  RegisterProgress(
      "roll_10", "スライディング職人", "スライディングを累計10回行う", 300.0f,
      10.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.rollCount);
      },
      "回", AchievementRarity::Common);

  RegisterProgress(
      "roll_30", "氷上の曲芸師", "スライディングを累計30回行う", 800.0f, 30.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.rollCount);
      },
      "回", AchievementRarity::Rare);

  RegisterProgress(
      "lane_15", "華麗なるステップ", "レーン移動を累計15回行う", 300.0f, 15.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.laneChangeCount);
      },
      "回", AchievementRarity::Common);

  RegisterProgress(
      "lane_40", "氷上のダンサー", "レーン移動を累計40回行う", 800.0f, 40.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.laneChangeCount);
      },
      "回", AchievementRarity::Rare);

  RegisterCondition(
      "speed_zone", "トップスピード", "1レーンモードに突入する", 500.0f,
      [](const AchievementContext &ctx) { return ctx.isOneLaneMode; },
      AchievementRarity::Rare);

  RegisterProgress(
      "speed_zone_clear", "疾風の突破者", "1レーンモードを完走する",
      1000.0f, 1.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.oneLaneClearCount);
      },
      "回", AchievementRarity::Rare);

  /*RegisterCondition(
      "first_person", "臨場感マックス", "一人称視点に切り替えて走る", 300.0f,
      [](const AchievementContext &ctx) { return ctx.isFirstPerson; },
      AchievementRarity::Common);*/

  RegisterProgress(
      "unmoved_3s", "不動の精神", "3秒間動かずに留まる", 500.0f, 3.0f,
      [](const AchievementContext &ctx) { return ctx.unMovedTime; }, "秒",
      AchievementRarity::Rare);

  RegisterProgress(
      "unmoved_5s", "石像の境地", "5秒間動かずに留まる", 1000.0f, 5.0f,
      [](const AchievementContext &ctx) { return ctx.unMovedTime; }, "秒",
      AchievementRarity::SuperRare);

  // --- 5. アイテム・サバイバル系実績 ---
  RegisterProgress(
      "barrier_block_1", "九死に一生", "バリアで障害物の激突を1回防ぐ", 400.0f,
      1.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.barrierBlockCount);
      },
      "回", AchievementRarity::Common);

  RegisterProgress(
      "barrier_block_3", "鉄壁のペンギン", "バリアで障害物の激突を累計3回防ぐ",
      1200.0f, 3.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.barrierBlockCount);
      },
      "回", AchievementRarity::Rare);

  RegisterProgress(
      "clear_bomb_1", "一掃ボマー", "ボムアイテムで障害物を一掃する", 400.0f,
      1.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.clearBombCount);
      },
      "回", AchievementRarity::Common);

  RegisterProgress(
      "item_collector_5", "アイテムコレクター", "アイテムを累計5個取得する",
      800.0f, 5.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.itemGetCount);
      },
      "個", AchievementRarity::Rare);

  RegisterProgress(
      "survive_60s", "氷原のサバイバー", "1回のプレイで60秒間生き残る", 500.0f,
      60.0f, [](const AchievementContext &ctx) { return ctx.playTime; }, "秒",
      AchievementRarity::Common);

  RegisterProgress(
      "survive_120s", "不屈の鉄人", "1回のプレイで120秒間生き残る", 1200.0f,
      120.0f, [](const AchievementContext &ctx) { return ctx.playTime; }, "秒",
      AchievementRarity::Rare);

  // --- 6. ボス戦系実績 ---
  RegisterCondition(
      "boss_encounter", "氷雪の王と対峙", "ボス戦に突入する", 500.0f,
      [](const AchievementContext &ctx) { return ctx.isBossBattle; },
      AchievementRarity::Rare);

  RegisterProgress(
      "boss_reflect_1", "カウンターストライク", "ボス戦で魚を1回跳ね返す",
      400.0f, 1.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.bossReflectCount);
      },
      "回", AchievementRarity::Common);

  RegisterProgress(
      "boss_reflect_5", "反射の達人", "ボス戦で魚を累計5回跳ね返す", 1200.0f,
      5.0f,
      [](const AchievementContext &ctx) {
        return static_cast<float>(ctx.bossReflectCount);
      },
      "回", AchievementRarity::Rare);

  RegisterCondition(
      "boss_defeat", "アイスキング討伐！", "ボスを撃破する", 3000.0f,
      [](const AchievementContext &ctx) { return ctx.isBossDefeated; },
      AchievementRarity::SuperRare);

  // --- 7. シークレット実績（実績一覧には表示されない隠し実績） ---
  RegisterCondition(
      "secret_zenjin_mitou", "前人未踏", "走行距離ランキングで1位に到達する", 0.0f,
      [](const AchievementContext &ctx) { return ctx.isDistanceFirstPlace; },
      AchievementRarity::Secret);
}

void AchievementManager::Update(float deltaTime, const AchievementContext &ctx,
                                ScoreManager *scoreManager) {
  // 1. 未達成の実績を判定
  for (auto &ach : achievements_) {
    if (!ach->IsUnlocked()) {
      if (ach->CheckCondition(ctx)) {
        TriggerUnlock(ach.get(), scoreManager);
      }
    }
  }

  // 2. 表示中の全通知のタイマーを更新し、表示終了したものを削除
  for (auto it = activeNotifications_.begin(); it != activeNotifications_.end();) {
    it->timer += deltaTime;
    if (it->timer >= AchievementNotification::kDuration) {
      it = activeNotifications_.erase(it);
    } else {
      ++it;
    }
  }

  // 3. 表示枠に空きがあれば待機キューから順次追加
  while (activeNotifications_.size() < kMaxVisibleNotifications &&
         !pendingNotifications_.empty()) {
    AchievementNotification nextNotif = std::move(pendingNotifications_.front());
    pendingNotifications_.pop_front();
    nextNotif.timer = 0.0f;
    float targetY =
        kToastBaseY + static_cast<float>(activeNotifications_.size()) * kToastPanelStepY;
    if (!activeNotifications_.empty()) {
      targetY = (std::max)(targetY, activeNotifications_.back().currentY + kToastPanelStepY);
    }
    nextNotif.currentY = targetY;
    nextNotif.isPositionInitialized = true;
    activeNotifications_.push_back(std::move(nextNotif));
  }

  // 4. 上の通知が消えた際に下の通知が滑らかに上へ詰まるようY座標を補間
  constexpr float kSlideFollowSpeed = 12.0f;
  float followFactor = 1.0f - std::exp(-kSlideFollowSpeed * (std::max)(0.0f, deltaTime));
  for (size_t i = 0; i < activeNotifications_.size(); ++i) {
    auto &notif = activeNotifications_[i];
    float targetY = kToastBaseY + static_cast<float>(i) * kToastPanelStepY;
    if (!notif.isPositionInitialized) {
      notif.currentY = targetY;
      notif.isPositionInitialized = true;
    } else {
      notif.currentY += (targetY - notif.currentY) * followFactor;
    }
  }
}

void AchievementManager::TriggerUnlock(Achievement *ach,
                                       ScoreManager *scoreManager) {
  if (!ach || ach->IsUnlocked())
    return;

  ach->Unlock();
  totalScoreEarned_ += ach->GetScoreReward();

  // スコアマネージャーへ実績ボーナス加点
  if (scoreManager && ach->GetScoreReward() > 0.0f) {
    scoreManager->AddAchievementScore(ach->GetScoreReward());
  }

  // 解除SEの再生
  SoundManager::GetInstance()->PlaySE(SoundManager::SE::ItemGet);

  // 通知ポップアップを追加（同時表示上限未満なら即座に下へ並べて表示、超過分は待機キューへ）
  AchievementNotification notif;
  notif.id = ach->GetId();
  notif.title = ach->GetTitle();
  notif.description = ach->GetDescription();
  notif.scoreReward = ach->GetScoreReward();
  notif.rarity = ach->GetRarity();
  notif.timer = 0.0f;
  if (activeNotifications_.size() < kMaxVisibleNotifications) {
    float targetY =
        kToastBaseY + static_cast<float>(activeNotifications_.size()) * kToastPanelStepY;
    if (!activeNotifications_.empty()) {
      targetY = (std::max)(targetY, activeNotifications_.back().currentY + kToastPanelStepY);
    }
    notif.currentY = targetY;
    notif.isPositionInitialized = true;
    activeNotifications_.push_back(std::move(notif));
  } else {
    pendingNotifications_.push_back(std::move(notif));
  }
}

bool AchievementManager::Unlock(const std::string &id,
                                ScoreManager *scoreManager) {
  Achievement *ach = FindAchievement(id);
  if (ach && !ach->IsUnlocked()) {
    TriggerUnlock(ach, scoreManager);
    return true;
  }
  return false;
}

Achievement *AchievementManager::FindAchievement(const std::string &id) const {
  for (const auto &ach : achievements_) {
    if (ach->GetId() == id) {
      return ach.get();
    }
  }
  return nullptr;
}

std::vector<Achievement *> AchievementManager::GetVisibleAchievements() const {
  std::vector<Achievement *> visible;
  visible.reserve(achievements_.size());
  for (const auto &ach : achievements_) {
    if (ach && ach->IsVisibleInList()) {
      visible.push_back(ach.get());
    }
  }
  return visible;
}

int AchievementManager::GetVisibleTotalCount() const {
  int count = 0;
  for (const auto &ach : achievements_) {
    if (ach && ach->IsVisibleInList()) {
      count++;
    }
  }
  return count;
}

int AchievementManager::GetUnlockedCount() const {
  int count = 0;
  for (const auto &ach : achievements_) {
    if (ach->IsUnlocked()) {
      count++;
    }
  }
  return count;
}

void AchievementManager::Reset() {
  for (auto &ach : achievements_) {
    ach->Reset();
  }
  activeNotifications_.clear();
  pendingNotifications_.clear();
  totalScoreEarned_ = 0.0f;
}

void AchievementManager::DrawUI(Draw &draw) {
  if (activeNotifications_.empty())
    return;

  // 表示中の全通知を画面右上（1レーン表示・ボスHPより下）に重ならないよう縦に並べて描画
  for (size_t i = 0; i < activeNotifications_.size(); ++i) {
    const auto &notif = activeNotifications_[i];

    // フェードイン / フェードアウト（右からのスライドイン・右へのスライドアウトで上下の重なりを防止）
    float alpha = 1.0f;
    float offsetX = 0.0f;
    if (notif.timer < AchievementNotification::kFadeDuration) {
      float t = std::clamp(notif.timer / AchievementNotification::kFadeDuration, 0.0f, 1.0f);
      float easeOut = 1.0f - (1.0f - t) * (1.0f - t);
      alpha = t;
      offsetX = (1.0f - easeOut) * 30.0f;
    } else if (notif.timer > AchievementNotification::kDuration -
                                 AchievementNotification::kFadeDuration) {
      float t = std::clamp((AchievementNotification::kDuration - notif.timer) /
                               AchievementNotification::kFadeDuration,
                           0.0f, 1.0f);
      float easeIn = t * t;
      alpha = t;
      offsetX = (1.0f - easeIn) * 30.0f;
    }

    float panelY = notif.isPositionInitialized
                       ? notif.currentY
                       : (kToastBaseY + static_cast<float>(i) * kToastPanelStepY);
    Vector2 panelPos = {kToastBaseX + offsetX, panelY};
    Vector2 panelSize = {kToastPanelWidth, kToastPanelHeight};

    // レア度に応じた枠の色と通知プレフィックス（テーブル参照）
    const auto &rarityMeta = GetAchievementRarityMeta(notif.rarity);
    Vector4 borderMainColor = rarityMeta.borderColor;
    borderMainColor.w = alpha;

    // 氷クリスタル通知パネル背景＆レア度カラー枠（9スライス）
    constexpr float kOutset = 3.0f;
    Vector2 drawPos(panelPos.x - kOutset, panelPos.y - kOutset);
    Vector2 drawSize(panelSize.x + kOutset * 2.0f, panelSize.y + kOutset * 2.0f);
    if (toastBgTexture_ >= 0) {
      draw.DrawNineSlice(toastBgTexture_, drawPos, drawSize, 14.0f, 0.125f,
                         Vector4(1.0f, 1.0f, 1.0f, 0.95f * alpha));
    }
    if (toastFrameTexture_ >= 0) {
      draw.DrawNineSlice(toastFrameTexture_, drawPos, drawSize, 14.0f, 0.125f,
                         borderMainColor);
    }

    // テキスト1行目: ★ 実績解除！ [タイトル] (+500 pt) ★（白文字、シークレットは特別な冠表記）
    char titleBuf[128];
    const char *prefix = rarityMeta.unlockPrefix;
    if (notif.scoreReward > 0.0f) {
      snprintf(titleBuf, sizeof(titleBuf), "%s [%s]  +%.0f pt",
               prefix, notif.title.c_str(), notif.scoreReward);
    } else {
      snprintf(titleBuf, sizeof(titleBuf), "%s [%s]",
               prefix, notif.title.c_str());
    }

    draw.DrawMSDFString(titleBuf, Vector2(panelPos.x + 16.0f, panelPos.y + 12.0f),
                        19.0f, Vector4(1.0f, 1.0f, 1.0f, alpha), true,
                        Vector4(0.0f, 0.05f, 0.15f, 0.85f * alpha), 0.08f);

    // テキスト2行目: 説明文（白文字）
    draw.DrawMSDFString(notif.description.c_str(),
                        Vector2(panelPos.x + 16.0f, panelPos.y + 38.0f), 15.0f,
                        Vector4(1.0f, 1.0f, 1.0f, 0.95f * alpha), true,
                        Vector4(0.0f, 0.05f, 0.15f, 0.75f * alpha), 0.08f);
  }
}

void AchievementManager::ImGui(const AchievementContext &ctx,
                               ScoreManager *scoreManager) {
#ifdef _USE_IMGUI
  if (ImGui::CollapsingHeader("実績システム (Achievement System)",
                              ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Text("解除状況: %d / %d  (獲得ボーナス: +%.0f pt)",
                GetUnlockedCount(), GetTotalCount(), totalScoreEarned_);

    if (ImGui::Button("全実績を解除 (デバッグ)")) {
      for (auto &ach : achievements_) {
        if (!ach->IsUnlocked()) {
          TriggerUnlock(ach.get(), scoreManager);
        }
      }
    }
    ImGui::SameLine();
    if (ImGui::Button("全実績をリセット")) {
      Reset();
    }
    ImGui::SameLine();
    if (ImGui::Button("実績JSON再読込")) {
      LoadFromJson();
    }

    ImGui::Separator();

    // リアルタイムトラッキング情報
    if (ImGui::TreeNode("判定値モニター (動かない時間・各種進行度)")) {
      ImGui::TextColored(ImVec4(0.3f, 0.9f, 1.0f, 1.0f),
                         "★ 動かない時間 (未操作): %.2f 秒", ctx.unMovedTime);
      ImGui::Text("走行距離: %.1f m | スコア: %.0f pt | 敵撃破: %d 体",
                  ctx.distance, ctx.score, ctx.bonusEnemyHitCount);
      ImGui::Text("アクション累計: ジャンプ %d 回 / スライディング %d 回 / レーン移動 %d 回",
                  ctx.jumpCount, ctx.rollCount, ctx.laneChangeCount);
      ImGui::Text("プレイ時間: %.1f 秒 | 1レーン: %s (完走 %d 回) | ボス戦: %s",
                  ctx.playTime, ctx.isOneLaneMode ? "ON" : "OFF",
                  ctx.oneLaneClearCount, ctx.isBossBattle ? "ON" : "OFF");
      ImGui::Text("アイテム取得: %d 個 | バリア防御: %d 回 | ボム一掃: %d 回 | 魚反射: %d 回",
                  ctx.itemGetCount, ctx.barrierBlockCount, ctx.clearBombCount,
                  ctx.bossReflectCount);
      ImGui::Text("視点: %s | 走行距離1位: %s",
                  ctx.isFirstPerson ? "一人称" : "三人称",
                  ctx.isDistanceFirstPlace ? "★ 1位到達！" : "NO");
      ImGui::TreePop();
    }

    ImGui::Separator();

    for (size_t i = 0; i < achievements_.size(); ++i) {
      auto &ach = achievements_[i];
      ImGui::PushID(static_cast<int>(i));

      bool unlocked = ach->IsUnlocked();
      float progress = ach->GetProgress(ctx);
      std::string progText = ach->GetProgressText(ctx);

      if (unlocked) {
        ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.3f, 1.0f), "[解除済]");
      } else {
        ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "[未解除]");
      }
      ImGui::SameLine();

      const auto &rarityMeta = GetAchievementRarityMeta(ach->GetRarity());
      ImVec4 rarityImColor(rarityMeta.imguiColor.x, rarityMeta.imguiColor.y,
                           rarityMeta.imguiColor.z, rarityMeta.imguiColor.w);
      ImGui::TextColored(rarityImColor, "[%s]", rarityMeta.name);
      ImGui::SameLine();
      ImGui::Text("%s (+%.0f pt) - %s", ach->GetTitle().c_str(),
                  ach->GetScoreReward(), ach->GetDescription().c_str());

      // 進捗バー
      char overlayBuf[64];
      snprintf(overlayBuf, sizeof(overlayBuf), "%s", progText.c_str());
      ImGui::ProgressBar(progress, ImVec2(300.0f, 0.0f), overlayBuf);

      ImGui::SameLine();
      if (!unlocked) {
        if (ImGui::Button("解除")) {
          TriggerUnlock(ach.get(), scoreManager);
        }
      } else {
        ImGui::TextDisabled("解除済み");
      }

      ImGui::PopID();
    }
  }
#endif
}
