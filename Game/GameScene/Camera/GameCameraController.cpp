#include "GameCameraController.h"
#include "../../../Editer/EditorManager.h"
#include <Entity/Player.h>
#include <Stage/StageSettings.h>
#include <cmath>
#include <imgui.h>

// =========================================================================
// ICameraTransitionPolicy（レーン種別ごとの遷移開始条件・スポーン方針）
// =========================================================================

class ICameraTransitionPolicy {
public:
  virtual ~ICameraTransitionPolicy() = default;
  virtual bool ShouldPauseSpawningOnStart() const = 0;
  virtual bool CanStartTransition(StageSettings *stageSettings,
                                  float pendingTimer) const = 0;

protected:
  static bool HasActiveRegularObstacleInRange(StageSettings *stageSettings,
                                              float maxZ) {
    for (int i = 0; i < stageSettings->GetMaxObstacles(); i++) {
      Obstacle *obstacle = stageSettings->GetObstacle(i);
      if (obstacle && obstacle->GetIsActive() && !obstacle->GetIsHit() &&
          obstacle->IsRegularObstacle()) {
        float z = obstacle->GetTransform().translate.z;
        if (z > 0.0f && z <= maxZ) {
          return true;
        }
      }
    }
    return false;
  }
};

class OneLaneTransitionPolicy final : public ICameraTransitionPolicy {
public:
  bool ShouldPauseSpawningOnStart() const override {
    // 1レーン移行時はスポーンを止めず、奥から自然に流れてくるようにする
    return false;
  }
  bool CanStartTransition(StageSettings *stageSettings,
                          float pendingTimer) const override {
    bool isOneLaneAtPlayer =
        (stageSettings->GetLaneCountAtZ(0.0f) == 1 ||
         stageSettings->GetLaneCountAtZ(5.0f) == 1 ||
         stageSettings->GetLaneCountAtZ(12.0f) == 1 ||
         stageSettings->GetScrollSpeed() <= 0.0001f ||
         !EditorManager::IsPlaying());

    bool hasNearObstacles = HasActiveRegularObstacleInRange(stageSettings, 12.0f);
    return (!hasNearObstacles && isOneLaneAtPlayer) || pendingTimer >= 4.5f;
  }
};

class StandardTransitionPolicy final : public ICameraTransitionPolicy {
public:
  bool ShouldPauseSpawningOnStart() const override { return true; }
  bool CanStartTransition(StageSettings *stageSettings,
                          float pendingTimer) const override {
    bool hasActiveObstacles = HasActiveRegularObstacleInRange(stageSettings, 25.0f);
    return !hasActiveObstacles || pendingTimer >= 2.5f ||
           stageSettings->GetScrollSpeed() <= 0.0001f ||
           !EditorManager::IsPlaying();
  }
};

const ICameraTransitionPolicy *
GameCameraController::ResolveTransitionPolicy(int laneCount) {
  static const OneLaneTransitionPolicy kOneLane;
  static const StandardTransitionPolicy kStandard;
  return (laneCount == 1)
             ? static_cast<const ICameraTransitionPolicy *>(&kOneLane)
             : static_cast<const ICameraTransitionPolicy *>(&kStandard);
}

void GameCameraController::Initialize() {
  camera_->SetDebugName("GameScene SceneCamera (DebugCamera)");
  camera_->SetTransform(cameraTransform_);
  camera_->ResetDebugCamera(cameraTransform_);
#ifdef _USE_IMGUI
  camera_->SetDebugCamera(true);
#else
  camera_->SetDebugCamera(false);
#endif
  camera_->Update();

  gameCamera_->SetDebugName("GameScene GameCamera");
  gameCamera_->SetDebugCamera(false);
  gameCamera_->SetTransform(cameraTransform_);
  gameCamera_->Update();

  viewMatrix_ = camera_->GetViewMatrix();
}

void GameCameraController::Reset(const Transform &defaultTransform) {
  isCameraTransitionPending_ = false;
  isCameraTransitioning_ = false;
  cameraTransitionTimer_ = 0.0f;
  currentFollowOffset_ = {0.0f, 0.0f, 0.0f};
  currentBankRoll_ = 0.0f;

  cameraTransform_ = defaultTransform;
  camera_->SetTransform(cameraTransform_);
  gameCamera_->SetTransform(cameraTransform_);
  camera_->Update();
  gameCamera_->Update();
}

void GameCameraController::Update() {
  camera_->Update();
  gameCamera_->Update();
  viewMatrix_ = camera_->GetViewMatrix();
}

void GameCameraController::SetTransform(const Transform &transform) {
  cameraTransform_ = transform;
  camera_->SetTransform(cameraTransform_);
  gameCamera_->SetTransform(cameraTransform_);
}

void GameCameraController::SetDebugCamera(bool debug) {
  camera_->SetDebugCamera(debug);
}

void GameCameraController::StartTransition(const Transform &targetTransform,
                                           int laneCount,
                                           StageSettings *stageSettings) {
  transitionPolicy_ = ResolveTransitionPolicy(laneCount);
  if (stageSettings && transitionPolicy_) {
    stageSettings->SetSpawningPaused(
        transitionPolicy_->ShouldPauseSpawningOnStart());
    stageSettings->SetLaneCount(laneCount);
  }
  isCameraTransitioning_ = false;
  cameraTransitionTimer_ = 0.0f;
  isCameraTransitionPending_ = true;
  pendingCameraTargetTransform_ = targetTransform;
  pendingLaneCount_ = laneCount;
  pendingTransitionTimer_ = 0.0f;
}

void GameCameraController::UpdateTransition(
    StageSettings *stageSettings, std::function<void()> onFinished) {
  if (isCameraTransitionPending_ && stageSettings) {
    pendingTransitionTimer_ += Engine::kDefaultDeltaTime;

    if (!transitionPolicy_) {
      transitionPolicy_ = ResolveTransitionPolicy(pendingLaneCount_);
    }

    bool canStartTransition =
        transitionPolicy_ &&
        transitionPolicy_->CanStartTransition(stageSettings,
                                              pendingTransitionTimer_);

    if (canStartTransition) {
      isCameraTransitionPending_ = false;
      isCameraTransitioning_ = true;
      cameraTransitionTimer_ = 0.0f;
      startCameraTransform_ = cameraTransform_;
      startCameraTransform_.translate.x += currentFollowOffset_.x;
      startCameraTransform_.translate.y += currentFollowOffset_.y;
      startCameraTransform_.rotate.z += currentBankRoll_;
      currentFollowOffset_ = {0.0f, 0.0f, 0.0f};
      currentBankRoll_ = 0.0f;
      targetCameraTransform_ = pendingCameraTargetTransform_;
      stageSettings->SetLaneCount(pendingLaneCount_);
    }
  }

  if (!isCameraTransitioning_)
    return;

  cameraTransitionTimer_ += Engine::kDefaultDeltaTime;
  float t = cameraTransitionTimer_ / cameraTransitionDuration_;

  if (t >= 1.0f) {
    t = 1.0f;
    isCameraTransitioning_ = false;
    if (onFinished) {
      onFinished();
    }
  }

  float easeT = t * t * (3.0f - 2.0f * t);

  cameraTransform_.translate = Lerp(startCameraTransform_.translate,
                                    targetCameraTransform_.translate, easeT);
  cameraTransform_.translate.y += std::sin(easeT * kPi) * transitionArcHeight_;

  cameraTransform_.rotate =
      Lerp(startCameraTransform_.rotate, targetCameraTransform_.rotate, easeT);
  cameraTransform_.scale =
      Lerp(startCameraTransform_.scale, targetCameraTransform_.scale, easeT);

  camera_->SetTransform(cameraTransform_);
  gameCamera_->SetTransform(cameraTransform_);
}

void GameCameraController::UpdateFirstPersonCamera(Player *player) {
  if (!player) return;

  Vector3 playerPos = player->GetTransform().translate;
  Vector3 playerRot = player->GetTransform().rotate;

  Transform fpTransform;
  fpTransform.scale = {1.0f, 1.0f, 1.0f};
  fpTransform.rotate = {
      playerRot.x + firstPersonRotate_.x,
      playerRot.y + firstPersonRotate_.y,
      playerRot.z + firstPersonRotate_.z,
  };
  fpTransform.translate = {
      playerPos.x + firstPersonOffset_.x,
      playerPos.y + firstPersonOffset_.y,
      playerPos.z + firstPersonOffset_.z,
  };

  camera_->SetTransform(fpTransform);
  gameCamera_->SetTransform(fpTransform);

  player->SetVisible(drawPlayerInFirstPerson_);
}

void GameCameraController::ToggleFirstPerson(Player *player) {
  isFirstPersonView_ = !isFirstPersonView_;
  if (!isFirstPersonView_) {
    camera_->SetTransform(cameraTransform_);
    gameCamera_->SetTransform(cameraTransform_);
    if (player) {
      player->SetVisible(true);
    }
  }
}

void GameCameraController::UpdateGameplayCamera(Player *player, float dt) {
  if (!player || isFirstPersonView_ || isCameraTransitioning_ || isCameraTransitionPending_) {
    return;
  }

  if (isFollowPlayer_) {
    Vector3 playerPos = player->GetTransform().translate;
    float cosYaw = std::cos(cameraTransform_.rotate.y);
    // 後方視点・ボス視点など正面/背面カメラ時のみ左右（X軸）追従を適用し、
    // サイドビュー（1レーン横視点）での前後ズレを防ぐ
    bool allowHorizontalFollow = (std::abs(cosYaw) > 0.6f);
    float targetOffsetX = allowHorizontalFollow ? (playerPos.x * followWeightX_) : 0.0f;
    float targetOffsetY = (playerPos.y > 0.0f ? playerPos.y : 0.0f) * followWeightY_;

    float t = (dt > 0.0f)
                  ? (1.0f - std::exp(-followSmoothSpeed_ * dt))
                  : 0.0f;
    t = std::clamp(t, 0.0f, 1.0f);

    currentFollowOffset_.x = Lerp(currentFollowOffset_.x, targetOffsetX, t);
    currentFollowOffset_.y = Lerp(currentFollowOffset_.y, targetOffsetY, t);

    // レーン移動時の横ズレに応じたカメラバンク（傾き）
    float facingSign = (cosYaw >= 0.0f) ? 1.0f : -1.0f;
    float targetBankRoll =
        allowHorizontalFollow
            ? -(targetOffsetX - currentFollowOffset_.x) * bankRollMultiplier_ * facingSign
            : 0.0f;
    currentBankRoll_ = Lerp(currentBankRoll_, targetBankRoll, t);

    Transform followTransform = cameraTransform_;
    followTransform.translate.x += currentFollowOffset_.x;
    followTransform.translate.y += currentFollowOffset_.y;
    followTransform.rotate.z += currentBankRoll_;

    camera_->SetTransform(followTransform);
    gameCamera_->SetTransform(followTransform);
  } else {
    currentFollowOffset_ = {0.0f, 0.0f, 0.0f};
    currentBankRoll_ = 0.0f;
    camera_->SetTransform(cameraTransform_);
    gameCamera_->SetTransform(cameraTransform_);
  }
}

// =================================================================
// カメラ演出の同期委譲 (camera_ と gameCamera_ の両方に適用)
// =================================================================
void GameCameraController::Shake(float intensity, float duration, float frequency) {
  if (camera_) camera_->Shake(intensity, duration, frequency);
  if (gameCamera_) gameCamera_->Shake(intensity, duration, frequency);
}

void GameCameraController::ShakeDirectional(const Vector3 &direction, float intensity, float duration, float frequency) {
  if (camera_) camera_->ShakeDirectional(direction, intensity, duration, frequency);
  if (gameCamera_) gameCamera_->ShakeDirectional(direction, intensity, duration, frequency);
}

void GameCameraController::StopShake() {
  if (camera_) camera_->StopShake();
  if (gameCamera_) gameCamera_->StopShake();
}

void GameCameraController::PlayShake(ShakePreset preset) {
  struct ShakePresetParams {
    bool isDirectional;
    Vector3 direction;
    float intensity;
    float duration;
    float frequency;
  };
  static constexpr ShakePresetParams kShakePresets[] = {
      {false, {0.0f, 0.0f, 0.0f}, 0.85f, 0.40f, 25.0f}, // Impact
      {false, {0.0f, 0.0f, 0.0f}, 0.42f, 0.22f, 30.0f}, // Defeat
      {false, {0.0f, 0.0f, 0.0f}, 1.20f, 0.60f, 20.0f}, // BossDefeat
      {true,  {0.0f, 1.0f, 0.0f}, 0.22f, 0.18f, 30.0f}, // Land
      {false, {0.0f, 0.0f, 0.0f}, 0.35f, 0.15f, 32.0f}, // Reflect
  };
  size_t idx = static_cast<size_t>(preset);
  if (idx >= static_cast<size_t>(ShakePreset::Count)) {
    return;
  }
  const auto &p = kShakePresets[idx];
  if (p.isDirectional) {
    ShakeDirectional(p.direction, p.intensity, p.duration, p.frequency);
  } else {
    Shake(p.intensity, p.duration, p.frequency);
  }
}

void GameCameraController::ShakeImpact() { PlayShake(ShakePreset::Impact); }

void GameCameraController::ShakeDefeat() { PlayShake(ShakePreset::Defeat); }

void GameCameraController::ShakeBossDefeat() {
  PlayShake(ShakePreset::BossDefeat);
}

void GameCameraController::ShakeLand() { PlayShake(ShakePreset::Land); }

void GameCameraController::ShakeReflect() { PlayShake(ShakePreset::Reflect); }

void GameCameraController::AnimateFov(float targetFov, float duration) {
  if (camera_) camera_->AnimateFov(targetFov, duration);
  if (gameCamera_) gameCamera_->AnimateFov(targetFov, duration);
}

void GameCameraController::AddFovImpulse(float deltaFov, float duration) {
  if (camera_) camera_->AddFovImpulse(deltaFov, duration);
  if (gameCamera_) gameCamera_->AddFovImpulse(deltaFov, duration);
}

void GameCameraController::ResetFov(float duration) {
  if (camera_) camera_->ResetFov(duration);
  if (gameCamera_) gameCamera_->ResetFov(duration);
}

void GameCameraController::SetPositionOffset(const Vector3 &offset) {
  if (camera_) camera_->SetPositionOffset(offset);
  if (gameCamera_) gameCamera_->SetPositionOffset(offset);
}

void GameCameraController::SetRotationOffset(const Vector3 &rotOffset) {
  if (camera_) camera_->SetRotationOffset(rotOffset);
  if (gameCamera_) gameCamera_->SetRotationOffset(rotOffset);
}

void GameCameraController::ClearOffsets() {
  if (camera_) camera_->ClearOffsets();
  if (gameCamera_) gameCamera_->ClearOffsets();
}

void GameCameraController::StartDollyZoom(const Vector3 &focusPoint, float targetDistance, float duration) {
  if (camera_) camera_->StartDollyZoom(focusPoint, targetDistance, duration);
  if (gameCamera_) gameCamera_->StartDollyZoom(focusPoint, targetDistance, duration);
}

void GameCameraController::StopDollyZoom() {
  if (camera_) camera_->StopDollyZoom();
  if (gameCamera_) gameCamera_->StopDollyZoom();
}

void GameCameraController::ImGui(Player *player,
                                 std::function<void(int)> onPresetSelected) {
#ifdef _USE_IMGUI
  if (ImGui::CollapsingHeader("ゲームカメラ設定",
                              ImGuiTreeNodeFlags_DefaultOpen)) {
    bool isDebug = camera_->GetDebugCamera();
    if (ImGui::Checkbox("Scene View: Debug Camera (自由移動カメラ)", &isDebug)) {
      camera_->SetDebugCamera(isDebug);
    }
    if (isDebug) {
      ImGui::SameLine();
      if (ImGui::Button("ゲームカメラ位置にリセット##gc")) {
        camera_->ResetDebugCameraToGameCamera();
      }
    }
    ImGui::Separator();

    bool cameraChanged = false;
    if (ImGui::DragFloat3("位置 (Translate)", &cameraTransform_.translate.x, 0.1f))
      cameraChanged = true;
    if (ImGui::DragFloat3("回転 (Rotate)", &cameraTransform_.rotate.x, 0.01f))
      cameraChanged = true;
    if (ImGui::DragFloat3("スケール (Scale)", &cameraTransform_.scale.x, 0.01f))
      cameraChanged = true;

    if (cameraChanged) {
      camera_->SetTransform(cameraTransform_);
      gameCamera_->SetTransform(cameraTransform_);
    }

    ImGui::Separator();
    // プレイヤー追従設定
    ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "プレイヤー追従カメラ設定:");
    ImGui::Checkbox("プレイヤー追従を有効化", &isFollowPlayer_);
    if (isFollowPlayer_) {
      ImGui::SliderFloat("追従速度", &followSmoothSpeed_, 1.0f, 30.0f);
      ImGui::SliderFloat("レーンX追従ウェイト", &followWeightX_, 0.0f, 2.0f);
      ImGui::SliderFloat("ジャンプY追従ウェイト", &followWeightY_, 0.0f, 1.0f);
      ImGui::SliderFloat("バンク傾き量", &bankRollMultiplier_, 0.0f, 0.1f);
    }

    ImGui::Separator();
    // カメラ演出テスト (Game View & Scene View 同期)
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "カメラ演出テスト (Game View 同期):");
    static float gShakeInt = 0.7f;
    static float gShakeDur = 0.35f;
    ImGui::SliderFloat("揺れ強度##gc", &gShakeInt, 0.05f, 2.0f);
    ImGui::SliderFloat("揺れ持続時間##gc", &gShakeDur, 0.05f, 1.5f);
    if (ImGui::Button("衝撃シェイク##gc")) {
      ShakeImpact();
    }
    ImGui::SameLine();
    if (ImGui::Button("撃破シェイク##gc")) {
      ShakeDefeat();
    }
    ImGui::SameLine();
    if (ImGui::Button("着地シェイク##gc")) {
      ShakeLand();
    }
    ImGui::SameLine();
    if (ImGui::Button("シェイク停止##gc")) {
      StopShake();
    }

    if (ImGui::Button("高速時FOV (0.60)")) {
      AnimateFov(0.60f, 0.4f);
    }
    ImGui::SameLine();
    if (ImGui::Button("FOVリセット##gc")) {
      ResetFov(0.3f);
    }
    ImGui::SameLine();
    if (ImGui::Button("被弾ズーム (-0.08)")) {
      AddFovImpulse(-0.08f, 0.15f);
    }

    ImGui::Separator();
    ImGui::Text("視点プリセット:");
    if (ImGui::Button("後方視点 (Behind)") && onPresetSelected) {
      onPresetSelected(static_cast<int>(Preset::BehindView));
    }
    ImGui::SameLine();
    if (ImGui::Button("左サイド視点 (Left)")) {
      cameraTransform_ = kDefaultLeftSideViewTransform;
      camera_->SetTransform(cameraTransform_);
      gameCamera_->SetTransform(cameraTransform_);
    }
    ImGui::SameLine();
    if (ImGui::Button("右サイド視点 (Right)") && onPresetSelected) {
      onPresetSelected(static_cast<int>(Preset::RightSideView));
    }
    ImGui::SameLine();
    if (ImGui::Button("ボス視点 (Boss)") && onPresetSelected) {
      onPresetSelected(static_cast<int>(Preset::BossView));
    }
    ImGui::SameLine();
    if (ImGui::Button(isFirstPersonView_ ? "一人称解除 (F2)" : "一人称視点 (F2)")) {
      ToggleFirstPerson(player);
    }

    ImGui::Separator();
    if (ImGui::Button("デバッグカメラをゲームカメラ位置にリセット")) {
      camera_->ResetDebugCamera(cameraTransform_);
    }
  }

  if (ImGui::CollapsingHeader("一人称視点カメラ設定 (F2)",
                              ImGuiTreeNodeFlags_DefaultOpen)) {
    if (ImGui::Checkbox("一人称視点を有効化 (F2)", &isFirstPersonView_)) {
      if (!isFirstPersonView_) {
        camera_->SetTransform(cameraTransform_);
        gameCamera_->SetTransform(cameraTransform_);
        if (player) {
          player->SetVisible(true);
        }
      }
    }
    ImGui::Checkbox("一人称時にプレイヤー体を表示", &drawPlayerInFirstPerson_);
    ImGui::DragFloat3("一人称カメラ位置オフセット", &firstPersonOffset_.x, 0.02f);
    ImGui::DragFloat3("一人称カメラ回転オフセット", &firstPersonRotate_.x, 0.01f);
  }
#endif
}

