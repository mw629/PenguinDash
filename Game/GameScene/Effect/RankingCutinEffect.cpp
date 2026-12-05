#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "RankingCutinEffect.h"
#include <Graphics/Render/Draw.h>
#include <Resource/Texture.h>
#include <System/SoundManager.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <imgui.h>

namespace {

struct CutinPlateConfig {
  Vector2 pos;
  Vector2 size;
  Vector4 tint;
  Vector4 accentTint;
  const char *text;
  Vector2 textOffset;
  float fontSize;
  Vector4 textColor;
  Vector4 outlineColor;
  float outlineWidth;
  float outlineSoftness;
};

struct CutinSpeedLineConfig {
  bool isVertical;
  int count;
  float start;
  float step;
  float waveAmp;
  Vector4 accentColor;
};

struct CutinThemeConfig {
  const char *texturePath;
  const char *fallbackTexturePath;
  const char *buttonLabel;
  const char *displayName;

  // 上下帯カラー
  Vector4 topBarColor;
  Vector4 bottomBarColor;
  Vector4 accentLineColor;

  // 紙吹雪の速度係数 (vx = speed*(cosX*cos + sinX*sin), vy = speed*(cosY*cos + sinY*sin) + biasY)
  float shardCosX;
  float shardSinX;
  float shardCosY;
  float shardSinY;
  float shardBiasY;
  std::array<Vector4, 4> shardPalette;

  // モーション設定
  float angleSign;          // +1: 右上がり, -1: 左上がり, 0: 水平
  Vector2 slideStartAbsPos; // 絶対開始座標（マスク=1の軸のみ使用）
  Vector2 slideStartMask;   // 1.0fの軸で絶対開始座標へ補間
  Vector2 holdDrift;
  Vector2 exitMove;
  Vector2 exitScaleAxis;
  Vector2 eyeGlintOffset;

  // 背景・集中線・切断ライン
  Vector3 dimRgb;
  CutinSpeedLineConfig speedLine;

  // 上下バナーとサブティッカー
  CutinPlateConfig topPlate;
  CutinPlateConfig bottomPlate;
  const char *subTickerText;
  Vector2 subTickerPos;
  Vector4 subTickerColor;
};

constexpr std::array<CutinThemeConfig, 3> kCutinThemes = {{
    // CutinType::Score
    {
        "Resources/Texture/RankingCutin_Score.png",
        "Resources/Texture/RankingCutin.png",
        "スコア1位カットイン再生",
        "スコア1位 (Score)",
        {1.0f, 0.72f, 0.12f, 0.98f},
        {0.10f, 0.12f, 0.20f, 0.95f},
        {0.95f, 0.22f, 0.25f, 1.0f},
        1.0f, 0.0f, 0.0f, -1.0f, 40.0f,
        {{
            {1.0f, 0.78f, 0.15f, 0.98f},
            {0.95f, 0.22f, 0.25f, 0.95f},
            {0.20f, 0.85f, 0.45f, 0.95f},
            {1.0f, 1.0f, 1.0f, 0.95f},
        }},
        1.0f,
        {-570.0f, 0.0f}, {1.0f, 0.0f},
        {15.0f, 0.0f},
        {1600.0f, 0.0f},
        {0.1f, 0.0f},
        {35.0f, -75.0f},
        {0.06f, 0.02f, 0.04f},
        {false, 7, 60.0f, 95.0f, 6.0f, {1.0f, 0.40f, 0.65f, 0.35f}},
        {
            {45.0f, 52.0f}, {500.0f, 70.0f},
            {1.0f, 0.74f, 0.14f, 0.98f}, {0.98f, 0.28f, 0.28f, 0.95f},
            "★ スコア最高記録更新!! ★",
            {22.0f, 15.0f}, 36.0f,
            {1.0f, 1.0f, 1.0f, 1.0f}, {0.12f, 0.14f, 0.22f, 1.0f}, 0.18f, 0.14f,
        },
        {
            {720.0f, 592.0f}, {510.0f, 64.0f},
            {0.12f, 0.15f, 0.26f, 0.98f}, {1.0f, 0.76f, 0.18f, 0.98f},
            "HIGH SCORE No.1 // スコア第1位",
            {22.0f, 16.0f}, 28.0f,
            {1.0f, 0.92f, 0.35f, 1.0f}, {0.95f, 0.22f, 0.25f, 1.0f}, 0.16f, 0.12f,
        },
        ">>> SCORE RECORD BREAKER >>>",
        {55.0f, 132.0f},
        {1.0f, 0.88f, 0.3f, 0.95f},
    },
    // CutinType::Distance
    {
        "Resources/Texture/RankingCutin_Distance.png",
        nullptr,
        "走行距離1位カットイン再生",
        "走行距離1位 (Distance)",
        {0.15f, 0.72f, 0.98f, 0.95f},
        {0.06f, 0.14f, 0.24f, 0.95f},
        {0.25f, 0.98f, 0.70f, 1.0f},
        -1.0f, 0.0f, 0.0f, -1.0f, 40.0f,
        {{
            {0.20f, 0.78f, 1.0f, 0.95f},
            {0.30f, 0.98f, 0.75f, 0.95f},
            {1.0f, 0.92f, 0.35f, 0.95f},
            {1.0f, 1.0f, 1.0f, 0.90f},
        }},
        -1.0f,
        {1850.0f, 0.0f}, {1.0f, 0.0f},
        {-15.0f, 0.0f},
        {-1600.0f, 0.0f},
        {0.1f, 0.0f},
        {-105.0f, -55.0f},
        {0.02f, 0.04f, 0.07f},
        {false, 7, 60.0f, 95.0f, 6.0f, {0.15f, 0.75f, 1.0f, 0.35f}},
        {
            {715.0f, 52.0f}, {520.0f, 70.0f},
            {0.18f, 0.74f, 1.0f, 0.98f}, {0.32f, 1.0f, 0.78f, 0.98f},
            "★ 走行距離 最高記録更新!! ★",
            {18.0f, 15.0f}, 34.0f,
            {1.0f, 1.0f, 1.0f, 1.0f}, {0.05f, 0.20f, 0.35f, 1.0f}, 0.18f, 0.14f,
        },
        {
            {45.0f, 592.0f}, {520.0f, 64.0f},
            {0.08f, 0.18f, 0.28f, 0.98f}, {0.24f, 0.92f, 0.76f, 0.98f},
            "MAX DISTANCE No.1 // 走行距離第1位",
            {20.0f, 16.0f}, 26.0f,
            {0.45f, 0.98f, 0.88f, 1.0f}, {0.08f, 0.45f, 0.80f, 1.0f}, 0.16f, 0.12f,
        },
        "<<< DISTANCE RECORD BREAKER <<<",
        {860.0f, 132.0f},
        {0.40f, 0.95f, 0.85f, 0.95f},
    },
    // CutinType::Double
    {
        "Resources/Texture/RankingCutin_Double.png",
        nullptr,
        "ダブル1位カットイン再生",
        "ダブル1位 (Double Champion)",
        {1.0f, 0.82f, 0.15f, 0.98f},
        {0.18f, 0.05f, 0.25f, 0.95f},
        {1.0f, 0.32f, 0.75f, 1.0f},
        0.0f, 1.5f, 1.0f, 0.0f, 0.0f,
        {{
            {1.0f, 0.85f, 0.20f, 0.98f},
            {0.95f, 0.25f, 0.45f, 0.95f},
            {0.25f, 0.85f, 1.0f, 0.95f},
            {1.0f, 1.0f, 1.0f, 0.95f},
        }},
        0.0f,
        {0.0f, -450.0f}, {0.0f, 1.0f},
        {0.0f, 15.0f},
        {0.0f, 1000.0f},
        {0.0f, 0.1f},
        {0.0f, -80.0f},
        {0.05f, 0.02f, 0.06f},
        {true, 9, 80.0f, 140.0f, 8.0f, {1.0f, 0.82f, 0.20f, 0.40f}},
        {
            {310.0f, 42.0f}, {660.0f, 70.0f},
            {1.0f, 0.82f, 0.18f, 0.98f}, {1.0f, 0.34f, 0.78f, 0.98f},
            "★ スコア＆走行距離 両方最高記録更新!! ★",
            {22.0f, 16.0f}, 32.0f,
            {1.0f, 1.0f, 1.0f, 1.0f}, {0.35f, 0.10f, 0.25f, 1.0f}, 0.18f, 0.14f,
        },
        {
            {290.0f, 594.0f}, {700.0f, 64.0f},
            {0.22f, 0.07f, 0.30f, 0.98f}, {1.0f, 0.84f, 0.22f, 0.98f},
            "★ SCORE No.1  &  DISTANCE No.1  2冠達成!! ★",
            {42.0f, 15.0f}, 28.0f,
            {1.0f, 0.95f, 0.35f, 1.0f}, {0.95f, 0.25f, 0.70f, 1.0f}, 0.16f, 0.12f,
        },
        nullptr,
        {0.0f, 0.0f},
        {1.0f, 1.0f, 1.0f, 1.0f},
    },
}};

constexpr std::array<const char *, 5> kStateNames = {
    "Inactive", "FlashAndSlash", "BannerHold", "SlashExit", "Finished",
};

size_t ToTypeIndex(RankingCutinEffect::CutinType type) {
  size_t idx = static_cast<size_t>(type);
  return (idx < kCutinThemes.size()) ? idx : 0;
}

const CutinThemeConfig &GetThemeConfig(RankingCutinEffect::CutinType type) {
  return kCutinThemes[ToTypeIndex(type)];
}

float EaseOutExpo(float t) {
  return (t >= 1.0f) ? 1.0f : 1.0f - std::pow(2.0f, -10.0f * t);
}

float EaseOutBack(float t, float s = 1.70158f) {
  float f = t - 1.0f;
  return f * f * ((s + 1.0f) * f + s) + 1.0f;
}
} // namespace

Sprite *RankingCutinEffect::GetCurrentCutinSprite() {
  const auto &sp = cutinSprites_[ToTypeIndex(currentType_)];
  return sp ? sp.get() : nullptr;
}

void RankingCutinEffect::Initialize(Texture *texture) {
  if (!texture)
    return;

  // テクスチャの読み込み（テーブル駆動）
  for (size_t i = 0; i < kCutinTypeCount; ++i) {
    const auto &theme = kCutinThemes[i];
    int handle = texture->CreateTexture(theme.texturePath);
    if (handle < 0 && theme.fallbackTexturePath) {
      handle = texture->CreateTexture(theme.fallbackTexturePath);
    }
    if (handle < 0 && i > 0) {
      handle = cutinTextureHandles_[0];
    }
    cutinTextureHandles_[i] = handle;
  }

  // 単色スプライト用の共通白テクスチャ & カットインバナーUIテクスチャ
  whiteTextureHandle_ =
      texture->CreateTexture("Resources/Texture/white64x64.png");
  cutinBannerTextureHandle_ =
      texture->CreateTexture("Resources/Texture/UI/ui_cutin_banner.png");
  cutinCardFrameTextureHandle_ =
      texture->CreateTexture("Resources/Texture/UI/ui_card_frame_white.png");

  // メインカットインスプライトの共通データ
  cutinSpriteData_.transform.scale = {1.0f, 1.0f, 1.0f};
  cutinSpriteData_.transform.translate = {bannerCenterPos_.x,
                                          bannerCenterPos_.y, 0.0f};
  cutinSpriteData_.transform.rotate = {0.0f, 0.0f, bannerAngle_};
  cutinSpriteData_.size = bannerSize_;
  cutinSpriteData_.pivot = {0.5f, 0.5f};
  cutinSpriteData_.textureArea[0] = {0.0f, 0.12f};
  cutinSpriteData_.textureArea[1] = {1.0f, 0.88f};
  cutinSpriteData_.scaleMode = SpriteScaleMode::Fit;
  cutinSpriteData_.anchor = SpriteAnchor::None;

  auto createSprite = [&](int texHandle) {
    auto sp = std::make_unique<Sprite>();
    sp->Initialize(cutinSpriteData_, texHandle);
    sp->GetMaterial()->SetColor({1.0f, 1.0f, 1.0f, 1.0f});
    sp->SettingWvp();
    return sp;
  };

  for (size_t i = 0; i < kCutinTypeCount; ++i) {
    cutinSprites_[i] = createSprite(cutinTextureHandles_[i]);
  }

  // 上下スラッシュ帯（白テクスチャを色付け）
  auto createSlantBar = [&](int texHandle, const Vector2 &size,
                            const Vector4 &color) {
    SpriteData data;
    data.transform.scale = {1.0f, 1.0f, 1.0f};
    data.transform.translate = {bannerCenterPos_.x, bannerCenterPos_.y, 0.0f};
    data.transform.rotate = {0.0f, 0.0f, bannerAngle_};
    data.size = size;
    data.pivot = {0.5f, 0.5f};
    data.textureArea[0] = {0.0f, 0.0f};
    data.textureArea[1] = {1.0f, 1.0f};
    data.scaleMode = SpriteScaleMode::None;
    data.anchor = SpriteAnchor::None;

    auto sp = std::make_unique<Sprite>();
    sp->Initialize(data, texHandle);
    sp->GetMaterial()->SetColor(color);
    sp->SettingWvp();
    return sp;
  };

  topBarSprite_ = createSlantBar(whiteTextureHandle_, {1500.0f, 26.0f},
                                 {1.0f, 0.72f, 0.12f, 0.95f});
  bottomBarSprite_ = createSlantBar(whiteTextureHandle_, {1500.0f, 26.0f},
                                    {0.10f, 0.12f, 0.20f, 0.95f});
  accentLineSprite_ = createSlantBar(whiteTextureHandle_, {1500.0f, 6.0f},
                                     {0.95f, 0.22f, 0.25f, 1.0f});
  eyeGlintSprite_ = createSlantBar(whiteTextureHandle_, {36.0f, 36.0f},
                                   {1.0f, 1.0f, 0.85f, 1.0f});
}

void RankingCutinEffect::Trigger(CutinType type) {
  state_ = State::FlashAndSlash;
  currentType_ = type;
  timer_ = 0.0f;
  screenShake_ = 12.0f;
  isSoundPlayedImpact_ = false;
  isSoundPlayedHold_ = false;
  isSoundPlayedExit_ = false;

  // 上下帯のテーマカラー設定（テーブル参照）
  if (topBarSprite_ && bottomBarSprite_ && accentLineSprite_) {
    const auto &theme = GetThemeConfig(currentType_);
    topBarSprite_->GetMaterial()->SetColor(theme.topBarColor);
    bottomBarSprite_->GetMaterial()->SetColor(theme.bottomBarColor);
    accentLineSprite_->GetMaterial()->SetColor(theme.accentLineColor);
  }

  SpawnShards();

  // 開幕インパクト音（決定音 + 祝福音）
  auto sound = SoundManager::GetInstance();
  if (sound) {
    sound->PlaySE(SoundManager::SE::BossReflect, 0.9f);
    sound->PlaySE(SoundManager::SE::ClearBomb, 0.75f);
  }
}

void RankingCutinEffect::Reset() {
  state_ = State::Inactive;
  timer_ = 0.0f;
  screenShake_ = 0.0f;
  shards_.clear();
}

void RankingCutinEffect::RequestSkip() {
  // 最低0.4秒以上経過していればユーザー操作（決定・ジャンプ等）でリザルトへスキップ可能
  if (IsActive() && timer_ >= 0.40f) {
    state_ = State::Finished;
  }
}

void RankingCutinEffect::SpawnShards() {
  shards_.clear();
  shards_.reserve(32);

  const auto &theme = GetThemeConfig(currentType_);

  // かわいい紙吹雪・キラキラスパークルパーティクル
  for (int i = 0; i < 28; ++i) {
    ShardParticle s;
    s.pos = {640.0f + static_cast<float>((std::rand() % 1000) - 500),
             360.0f + static_cast<float>((std::rand() % 400) - 200)};
    float speed = 80.0f + static_cast<float>(std::rand() % 260);
    float angle = -0.5f + static_cast<float>(std::rand() % 100) * 0.01f;
    float cosA = std::cos(angle);
    float sinA = std::sin(angle);
    s.velocity = {
        speed * (theme.shardCosX * cosA + theme.shardSinX * sinA),
        speed * (theme.shardCosY * cosA + theme.shardSinY * sinA) +
            theme.shardBiasY};
    s.rotation = static_cast<float>(std::rand() % 314) * 0.02f;
    s.rotSpeed = (std::rand() % 2 == 0 ? 1.0f : -1.0f) *
                 (1.5f + static_cast<float>(std::rand() % 4));
    float sz = 10.0f + static_cast<float>(std::rand() % 20);
    s.size = {sz, sz * (0.5f + static_cast<float>(std::rand() % 10) * 0.08f)};
    s.life = 0.0f;
    s.maxLife = 1.3f + static_cast<float>(std::rand() % 10) * 0.08f;
    s.floatPhase = static_cast<float>(std::rand() % 314) * 0.02f;

    s.color = theme.shardPalette[static_cast<size_t>(std::rand() % 4)];
    shards_.push_back(s);
  }
}

void RankingCutinEffect::UpdateShards(float dt) {
  for (auto &s : shards_) {
    s.life += dt;
    s.floatPhase += dt * 4.0f;
    // ふわふわ舞う紙吹雪の挙動
    s.pos.x += (s.velocity.x + std::sin(s.floatPhase) * 25.0f) * dt;
    s.pos.y += (s.velocity.y + 40.0f * (s.life / s.maxLife)) * dt;
    s.rotation += s.rotSpeed * dt;
  }
}

void RankingCutinEffect::Update(float dt) {
  if (!IsActive())
    return;

  timer_ += dt;
  screenShake_ = (std::max)(0.0f, screenShake_ - dt * 26.0f);
  UpdateShards(dt);

  // タイムライン制御
  if (timer_ < kSlideInDuration) {
    state_ = State::FlashAndSlash;
  } else if (timer_ < kExitStartTimer) {
    state_ = State::BannerHold;
    if (!isSoundPlayedHold_) {
      isSoundPlayedHold_ = true;
      auto sound = SoundManager::GetInstance();
      if (sound) {
        sound->PlaySE(SoundManager::SE::BossHit, 0.85f);
      }
    }
  } else if (timer_ < totalDuration_) {
    state_ = State::SlashExit;
    if (!isSoundPlayedExit_) {
      isSoundPlayedExit_ = true;
      auto sound = SoundManager::GetInstance();
      if (sound) {
        sound->PlaySE(SoundManager::SE::BarrierBreak, 0.9f);
        sound->PlaySE(SoundManager::SE::Start, 0.75f);
      }
    }
  } else {
    state_ = State::Finished;
  }

  // アクティブなカットインスプライトの更新
  Sprite *activeSprite = GetCurrentCutinSprite();
  if (!activeSprite)
    return;

  const auto &theme = GetThemeConfig(currentType_);

  Vector2 curPos = bannerCenterPos_;
  Vector2 curScale = {1.0f, 1.0f};
  float curAngle = std::abs(bannerAngle_) * theme.angleSign;

  if (state_ == State::FlashAndSlash) {
    float t = std::clamp(timer_ / kSlideInDuration, 0.0f, 1.0f);
    float ease = EaseOutExpo(t);
    float s = 1.30f - 0.30f * ease;
    curScale = {s, s};

    Vector2 startPos = {
        bannerCenterPos_.x +
            (theme.slideStartAbsPos.x - bannerCenterPos_.x) *
                theme.slideStartMask.x,
        bannerCenterPos_.y +
            (theme.slideStartAbsPos.y - bannerCenterPos_.y) *
                theme.slideStartMask.y};
    curPos.x = startPos.x + (bannerCenterPos_.x - startPos.x) * ease;
    curPos.y = startPos.y + (bannerCenterPos_.y - startPos.y) * ease;
  } else if (state_ == State::BannerHold) {
    // 中央で構え、カットイン方向へわずかに進む
    float t = std::clamp((timer_ - kSlideInDuration) /
                             (kExitStartTimer - kSlideInDuration),
                         0.0f, 1.0f);
    curPos.x = bannerCenterPos_.x + theme.holdDrift.x * t;
    curPos.y = bannerCenterPos_.y + theme.holdDrift.y * t;
    float s = 1.0f + 0.04f * t;
    curScale = {s, s};
  } else if (state_ == State::SlashExit) {
    // カットイン方向へ高速で抜ける
    float t = std::clamp((timer_ - kExitStartTimer) /
                             (totalDuration_ - kExitStartTimer),
                         0.0f, 1.0f);
    float ease = EaseInQuad(t);
    curPos.x = bannerCenterPos_.x + theme.holdDrift.x + theme.exitMove.x * ease;
    curPos.y = bannerCenterPos_.y + theme.holdDrift.y + theme.exitMove.y * ease;
    curScale = {1.04f + theme.exitScaleAxis.x * t,
                1.04f + theme.exitScaleAxis.y * t};
  }

  // 画面揺れの加算
  if (screenShake_ > 0.001f) {
    float offsetX = ((std::rand() % 100) / 50.0f - 1.0f) * screenShake_;
    float offsetY = ((std::rand() % 100) / 50.0f - 1.0f) * screenShake_;
    curPos.x += offsetX;
    curPos.y += offsetY;
  }

  Transform ct = cutinSpriteData_.transform;
  ct.translate = {curPos.x, curPos.y, 0.0f};
  ct.scale = {curScale.x, curScale.y, 1.0f};
  ct.rotate = {0.0f, 0.0f, curAngle};
  activeSprite->SetTransform(ct);
  activeSprite->SettingWvp();

  // 上下スラッシュボーダーの同期配置
  if (topBarSprite_ && bottomBarSprite_ && accentLineSprite_) {
    // 上帯
    Transform tt = ct;
    tt.translate.y -= (bannerSize_.y * 0.5f * curScale.y + 10.0f);
    topBarSprite_->SetTransform(tt);
    topBarSprite_->SettingWvp();

    // 下帯
    Transform bt = ct;
    bt.translate.y += (bannerSize_.y * 0.5f * curScale.y + 10.0f);
    bottomBarSprite_->SetTransform(bt);
    bottomBarSprite_->SettingWvp();

    // アクセントライン
    Transform at = ct;
    at.translate.y += (bannerSize_.y * 0.5f * curScale.y);
    accentLineSprite_->SetTransform(at);
    accentLineSprite_->SettingWvp();
  }

  // 瞳・ゴーグルの星型スパークル
  if (eyeGlintSprite_) {
    if (timer_ >= kEyeGlintStart &&
        timer_ <= (kEyeGlintStart + kEyeGlintDuration)) {
      float gt = (timer_ - kEyeGlintStart) / kEyeGlintDuration;
      float glintScale = (gt < 0.35f) ? (gt / 0.35f) * 1.5f
                                      : (1.0f - (gt - 0.35f) / 0.65f) * 1.5f;
      float rot = gt * 3.14159f;

      Vector2 glintPos = {curPos.x + theme.eyeGlintOffset.x,
                          curPos.y + theme.eyeGlintOffset.y};
      Transform eg;
      eg.scale = {glintScale, glintScale, 1.0f};
      eg.translate = {glintPos.x, glintPos.y, 0.0f};
      eg.rotate = {0.0f, 0.0f, rot + 0.785f};
      eyeGlintSprite_->SetTransform(eg);
      eyeGlintSprite_->SettingWvp();
    }
  }
}

void RankingCutinEffect::Render(Draw &draw) {
  if (!IsActive())
    return;

  const Vector2 fullScreenSize(1280.0f, 720.0f);
  const auto &theme = GetThemeConfig(currentType_);

  // 1. 背景の劇的ディミング
  float bgDimAlpha = 0.88f;
  if (timer_ < 0.15f) {
    bgDimAlpha = (timer_ / 0.15f) * 0.88f;
  }
  Vector4 dimColor(theme.dimRgb.x, theme.dimRgb.y, theme.dimRgb.z, bgDimAlpha);
  draw.DrawFillRect(Vector2(0.0f, 0.0f), fullScreenSize, dimColor);

  // 2. スピードライン／集中線の背景装飾
  if (state_ == State::FlashAndSlash || state_ == State::BannerHold) {
    const auto &sl = theme.speedLine;
    for (int i = 0; i < sl.count; ++i) {
      float coord = sl.start + i * sl.step +
                    std::sin(timer_ * 12.0f + i) * sl.waveAmp;
      float thickness = (i % 2 == 0) ? 6.0f : 14.0f;
      Vector4 col = (i % 3 == 0) ? sl.accentColor
                                 : Vector4(0.0f, 0.0f, 0.0f, 0.45f);
      Vector2 rectPos =
          sl.isVertical ? Vector2(coord, 0.0f) : Vector2(0.0f, coord);
      Vector2 rectSize = sl.isVertical ? Vector2(thickness, 720.0f)
                                       : Vector2(1280.0f, thickness);
      draw.DrawFillRect(rectPos, rectSize, col);
    }
  }

  // 3. 上下斜めバーの描画
  if (topBarSprite_) {
    draw.DrawSprite(topBarSprite_.get());
  }
  if (bottomBarSprite_) {
    draw.DrawSprite(bottomBarSprite_.get());
  }
  if (accentLineSprite_) {
    draw.DrawSprite(accentLineSprite_.get());
  }

  // 4. メインのペンギンカットイン画像描画
  Sprite *activeSprite = GetCurrentCutinSprite();
  if (activeSprite) {
    draw.DrawSprite(activeSprite);
  }

  // 5. 紙吹雪・スターパーティクルの描画
  for (const auto &s : shards_) {
    if (s.life < s.maxLife) {
      float alpha = 1.0f - (s.life / s.maxLife);
      Vector4 c = s.color;
      c.w *= alpha;
      draw.DrawFillRect(s.pos, s.size, c);
    }
  }

  // 6. 瞳・ゴーグルの輝き（スパークル）描画
  if (eyeGlintSprite_ && timer_ >= kEyeGlintStart &&
      timer_ <= (kEyeGlintStart + kEyeGlintDuration)) {
    draw.DrawSprite(eyeGlintSprite_.get());
  }

  // 7. スラントタイポグラフィ（クリスタルバナー＆文字演出）
  if (state_ == State::BannerHold || state_ == State::FlashAndSlash) {
    auto drawCutinPlate = [&](const CutinPlateConfig &plate) {
      if (cutinBannerTextureHandle_ >= 0) {
        draw.DrawNineSlice(cutinBannerTextureHandle_,
                           Vector2(plate.pos.x - 4.0f, plate.pos.y - 4.0f),
                           Vector2(plate.size.x + 8.0f, plate.size.y + 8.0f),
                           24.0f, 20.0f, 24.0f, 20.0f,
                           0.09375f, 0.25f, 0.09375f, 0.25f, plate.tint);
      }
      if (cutinCardFrameTextureHandle_ >= 0) {
        draw.DrawNineSlice(cutinCardFrameTextureHandle_,
                           Vector2(plate.pos.x - 2.0f, plate.pos.y - 2.0f),
                           Vector2(plate.size.x + 4.0f, plate.size.y + 4.0f),
                           14.0f, 0.125f, plate.accentTint);
      }
      draw.DrawMSDFString(
          plate.text,
          Vector2(plate.pos.x + plate.textOffset.x,
                  plate.pos.y + plate.textOffset.y),
          plate.fontSize, plate.textColor, true, plate.outlineColor,
          plate.outlineWidth, plate.outlineSoftness);
    };

    drawCutinPlate(theme.topPlate);
    drawCutinPlate(theme.bottomPlate);

    if (theme.subTickerText) {
      draw.DrawMSDFString(theme.subTickerText, theme.subTickerPos, 20.0f,
                          theme.subTickerColor, true,
                          Vector4(0.0f, 0.0f, 0.0f, 1.0f), 0.15f, 0.10f);
    }

    // スキップガイド
    if (timer_ >= 0.45f) {
      draw.DrawMSDFString("[SPACE / A-BUTTON] SKIP", Vector2(530.0f, 680.0f),
                          17.0f, Vector4(0.85f, 0.85f, 0.85f, 0.75f), true,
                          Vector4(0.0f, 0.0f, 0.0f, 1.0f), 0.12f);
    }
  }

  // 8. 開幕フラッシュ
  if (timer_ < kFlashDuration) {
    float flashAlpha = 1.0f - (timer_ / kFlashDuration);
    draw.DrawFillRect(Vector2(0.0f, 0.0f), fullScreenSize,
                      Vector4(1.0f, 0.98f, 0.90f, flashAlpha));
  }

  // 9. 切断エフェクト
  if (state_ == State::SlashExit) {
    float exitT =
        (timer_ - kExitStartTimer) / (totalDuration_ - kExitStartTimer);
    float slashW = 12.0f + 60.0f * exitT;
    float slashAlpha = (1.0f - exitT);
    Vector2 slashPos = theme.speedLine.isVertical
                           ? Vector2(640.0f - slashW * 0.5f, 0.0f)
                           : Vector2(0.0f, 360.0f - slashW * 0.5f);
    Vector2 slashSize = theme.speedLine.isVertical
                            ? Vector2(slashW, 720.0f)
                            : Vector2(1280.0f, slashW);
    draw.DrawFillRect(slashPos, slashSize,
                      Vector4(1.0f, 1.0f, 1.0f, slashAlpha));
  }
}

void RankingCutinEffect::ImGui() {
#ifdef _USE_IMGUI
  if (ImGui::TreeNode("ペンギン1位カットイン演出設定")) {
    for (size_t i = 0; i < kCutinTypeCount; ++i) {
      if (i > 0) {
        ImGui::SameLine();
      }
      if (ImGui::Button(kCutinThemes[i].buttonLabel, ImVec2(180, 32))) {
        Trigger(static_cast<CutinType>(i));
      }
    }
    ImGui::SameLine();
    if (ImGui::Button("リセット", ImVec2(80, 32))) {
      Reset();
    }

    ImGui::Text("現在の演出タイプ: %s",
                GetThemeConfig(currentType_).displayName);

    size_t stateIdx = static_cast<size_t>(state_);
    const char *stateStr =
        (stateIdx < kStateNames.size()) ? kStateNames[stateIdx] : "Finished";
    ImGui::Text("状態: %s (Timer: %.2f / %.2f)", stateStr, timer_,
                totalDuration_);

    ImGui::DragFloat2("帯サイズ", &bannerSize_.x, 2.0f, 200.0f, 1920.0f);
    ImGui::DragFloat2("中心座標", &bannerCenterPos_.x, 2.0f, 0.0f, 1280.0f);
    ImGui::DragFloat("傾き(rad)", &bannerAngle_, 0.005f, -0.3f, 0.3f);
    ImGui::DragFloat("総演出時間(秒)", &totalDuration_, 0.05f, 0.5f, 5.0f);

    ImGui::TreePop();
  }
#endif
}

