#pragma once
#include "GameObject.h"
#include "State/IBossState.h"
#include <Engine.h>
#include <memory>

class Boss : public GameObject {
private:
  static constexpr int kMaxHP = 5;
  static constexpr float kDamageFlashDuration = 0.5f;
  static constexpr Vector3 kDefaultStartPos = {-18.0f, 20.0f, -40.0f};
  static constexpr Vector3 kDefaultTargetPos = {-6.0f, 3.0f, -2.0f};
  static constexpr Vector3 kDefaultBossScale = {5.0f, 5.0f, 5.0f};
  static constexpr Vector4 kDamageColor = {2.0f, 0.4f, 0.4f, 1.0f};
  static constexpr Vector4 kNormalColor = {1.0f, 1.0f, 1.0f, 1.0f};
  static constexpr float kScaleOffsetFactor = 0.5f;
  static constexpr float kDefaultSpeedMultiplier = 1.0f;

private:
  std::unique_ptr<Model> model_ = std::make_unique<Model>();
  bool lightingEnabled_ = true;
  int maxHP_ = kMaxHP;
  int hp_ = kMaxHP;
  float damageFlashDuration_ = kDamageFlashDuration;
  Vector4 damageColor_ = kDamageColor;
  Vector3 defaultStartPos_ = kDefaultStartPos;
  Vector3 defaultTargetPos_ = kDefaultTargetPos;
  Vector3 defaultScale_ = kDefaultBossScale;

  // ステート演出パラメータ（外部JSON調整対応）
  float appearanceDuration_ = 2.0f;
  float appearanceMaxShake_ = 2.0f;
  float battleAnimSpeed_ = 0.05f;
  float battleBobbingAmplitude_ = 1.0f;
  float defeatDuration_ = 3.0f;
  float defeatSinkSpeed_ = 0.1f;
  float victoryRiseSpeed_ = 0.1f;

  bool isHit_ = false;
  float hitTimer_ = 0.0f;
  std::unique_ptr<IBossState> currentState_;

  Vector3 startPos_;
  Vector3 targetPos_;

public:
  /// <summary>
  /// コンストラクタ
  /// </summary>
  Boss();

  /// <summary>
  /// デストラクタ
  /// </summary>
  ~Boss();

  /// <summary>
  /// ボスモデルの初期化
  /// </summary>
  /// <param name="modelData">ボス用3Dモデルデータ</param>
  void Initialize(ModelData modelData);

  /// <summary>
  /// ボス状態（HP、位置、ステート）のリセット
  /// </summary>
  void Reset();

  /// <summary>
  /// ボスをデフォルト位置で出現
  /// </summary>
  void Spawn();

  /// <summary>
  /// ボスを指定座標に出現
  /// </summary>
  /// <param name="x">X座標</param>
  /// <param name="y">Y座標</param>
  /// <param name="z">Z座標</param>
  void Spawn(float x, float y, float z);

  /// <summary>
  /// ボスの毎フレーム更新処理
  /// </summary>
  /// <param name="view">ビュー行列</param>
  /// <param name="speedMultiplier">速度乗数</param>
  void Update(Matrix4x4 view, float speedMultiplier) override;

  /// <summary>
  /// ボスの毎フレーム更新処理（デフォルト速度）
  /// </summary>
  /// <param name="view">ビュー行列</param>
  void Update(Matrix4x4 view) { Update(view, kDefaultSpeedMultiplier); }

  /// <summary>
  /// ボスモデルの描画処理
  /// </summary>
  /// <param name="draw">描画マネージャ</param>
  void Draw(class Draw &draw) override;

  /// <summary>
  /// ImGuiインスペクター描画
  /// </summary>
  void ImGuiInnerComponents() override;

  bool HasMaterial() const override {
    return (model_ && model_->GetComponent<MaterialComponent>() != nullptr) ||
           GameObject::HasMaterial();
  }

  /// <summary>
  /// プレイヤー攻撃反射ヒット時のダメージ処理（現在のステートへ委譲）
  /// </summary>
  void OnDamage();

  /// <summary>
  /// HP減少とダメージフラッシュ演出を適用（ステートからの呼び出し用）
  /// </summary>
  void ApplyDamage();

  /// <summary>
  /// 現在のHPを取得
  /// </summary>
  int GetHP() const { return hp_; }

  /// <summary>
  /// 最大HPを取得・設定
  /// </summary>
  int GetMaxHP() const { return maxHP_; }
  void SetMaxHP(int maxHp) {
    maxHP_ = (maxHp > 0) ? maxHp : 1;
    if (hp_ > maxHP_) {
      hp_ = maxHP_;
    }
  }

  void SetDamageFlashDuration(float d) { damageFlashDuration_ = d; }
  float GetDamageFlashDuration() const { return damageFlashDuration_; }
  void SetDamageColor(const Vector4 &c) { damageColor_ = c; }
  const Vector4 &GetDamageColor() const { return damageColor_; }
  void SetDefaultStartPos(const Vector3 &p) { defaultStartPos_ = p; }
  const Vector3 &GetDefaultStartPos() const { return defaultStartPos_; }
  void SetDefaultTargetPos(const Vector3 &p) { defaultTargetPos_ = p; }
  const Vector3 &GetDefaultTargetPos() const { return defaultTargetPos_; }
  void SetDefaultScale(const Vector3 &s) { defaultScale_ = s; }
  const Vector3 &GetDefaultScale() const { return defaultScale_; }

  float GetAppearanceDuration() const { return appearanceDuration_; }
  void SetAppearanceDuration(float v) { appearanceDuration_ = (v > 0.1f) ? v : 0.1f; }
  float GetAppearanceMaxShake() const { return appearanceMaxShake_; }
  void SetAppearanceMaxShake(float v) { appearanceMaxShake_ = v; }
  float GetBattleAnimSpeed() const { return battleAnimSpeed_; }
  void SetBattleAnimSpeed(float v) { battleAnimSpeed_ = v; }
  float GetBattleBobbingAmplitude() const { return battleBobbingAmplitude_; }
  void SetBattleBobbingAmplitude(float v) { battleBobbingAmplitude_ = v; }
  float GetDefeatDuration() const { return defeatDuration_; }
  void SetDefeatDuration(float v) { defeatDuration_ = (v > 0.1f) ? v : 0.1f; }
  float GetDefeatSinkSpeed() const { return defeatSinkSpeed_; }
  void SetDefeatSinkSpeed(float v) { defeatSinkSpeed_ = v; }
  float GetVictoryRiseSpeed() const { return victoryRiseSpeed_; }
  void SetVictoryRiseSpeed(float v) { victoryRiseSpeed_ = v; }

  /// <summary>
  /// 現在のボスステートを取得
  /// </summary>
  BossState GetState() const;

  /// <summary>
  /// 現在のステート滞在時間を取得
  /// </summary>
  float GetStateTimer() const {
    return currentState_ ? currentState_->GetStateTimer() : 0.0f;
  }

  /// <summary>
  /// ボスステートの切り替え
  /// </summary>
  /// <param name="nextState">切り替え先ステート</param>
  void ChangeState(BossState nextState);

  /// <summary>
  /// ボスステートの切り替え（ステートインスタンス指定）
  /// </summary>
  /// <param name="nextState">ステートポインタ</param>
  void ChangeState(std::unique_ptr<IBossState> nextState);

  Vector3 GetTargetPos() const { return targetPos_; }
  void SetTargetPos(const Vector3 &targetPos) { targetPos_ = targetPos; }

  const Vector3 &GetStartPos() const { return startPos_; }
  void SetStartPos(const Vector3 &startPos) { startPos_ = startPos; }

  void SetLighting(bool enabled);
  bool GetLighting() const { return lightingEnabled_; }
};
