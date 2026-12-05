#include "GameScene.h"
#include "../../Editer/EditorManager.h"
#include "AssetManager.h"
#include "GameSceneManager.h"
#include "Graphics/Render/Draw.h"
#include "Network/Firebase/FirebaseRankingManager.h"
#include "State/GameSceneStates.h"
#include "State/PlayingStates.h"
#include "System/SoundManager.h"
#include <Engine.h>
#include <GameObjects/Object/3d/Model.h>
#include <Math/Calculation.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <imgui.h>
#include <memory>
#include <nlohmann/json.hpp>

namespace {
struct ItemCooldownSettingEntry {
  Obstacle::Type type;
  const char *jsonKey;
  float defaultDuration;
};

constexpr std::array<ItemCooldownSettingEntry, 5> kItemCooldownEntries = {{
    {Obstacle::Type::Bonus,       "bonus",   5.0f},
    {Obstacle::Type::BarrierItem, "barrier", 15.0f},
    {Obstacle::Type::ClearItem,   "clear",   20.0f},
    {Obstacle::Type::CameraItem,  "camera",  30.0f},
    {Obstacle::Type::BossItem,    "boss",    45.0f},
}};
} // namespace

void GameScene::ChangeGameState(GameState newState) {
  ChangeGameState(CreateGameSceneState(newState));
}

void GameScene::ChangeGameState(std::unique_ptr<IGameSceneState> newState) {
  if (!newState) {
    return;
  }
  const GameState nextType = newState->GetType();
  if (currentGameState_) {
    currentGameState_->Exit(*this, nextType);
  }
  currentGameState_ = std::move(newState);
  currentGameState_->Enter(*this);
}

void GameScene::ResetPlayingStateToThreeLane() {
  currentPlayingState_ = std::make_unique<ThreeLanePlayingState>(false);
}

GameScene::~GameScene() {
  // --- エディターコールバック・オーバーレイの登録解除 ---
  EditorManager::SetGameViewDrawCallback(nullptr, nullptr);
  EditorManager::SetSaveCallback(nullptr);
  EditorManager::SetLoadCallback(nullptr);
  EditorManager::SetFileDropCallback(nullptr);
  EditorManager::ClearSceneOverlayCallback();
}

void GameScene::Initialize() {
  // --- 基本シーン設定・各種演出マネージャーの初期化 ---
  sceneID_ = SceneID::Game;
  FreezeTransition::GetInstance()->Initialize();
  resultTransition_ = ResultTransition::None;

  titleDirector_->Initialize(texture_.get());
  crashEffect_->Initialize(texture_.get());
  rankingCutinEffect_->Initialize(texture_.get());
  gameHUD_->Initialize(texture_.get());
  scoreManager_->Initialize();

  // --- 動作状態判定（エディター / 通常プレイ） ---
  ResetPlayingStateToThreeLane();
  if (!EditorManager::IsPlaying()) {
    ChangeGameState(GameState::Editor);
  } else {
    ChangeGameState(GameState::Title);
  }
  sceneChangeRequest_ = false;

  effectManager_->Initialize();
  effectManager_->SetBarrierParent(player_.get());
  cameraController_->Initialize();

  // --- エディター用GameView描画コールバックの登録 ---
  EditorManager::SetGameViewDrawCallback(
      [this](class Draw &draw) {
        Matrix4x4 gameViewMat = cameraController_->GetGameViewMatrix();

        Transform originalSkyBoxT = skyBox_->GetTransform();
        Transform gameSkyBoxT = originalSkyBoxT;
        gameSkyBoxT.translate =
            cameraController_->GetGameCamera()->GetTransform().translate;
        skyBox_->SetTransform(gameSkyBoxT);

        ObjectBase::SetWvpIndex(1);
        EffectDefinition::SetWvpIndex(1);

        gameObjectManager_->UpdateAll(gameViewMat, 0.0f);
        stageSettings_->EditorUpdate(gameViewMat);
        effectManager_->EditorUpdate(gameViewMat);

        draw.SetCamera(cameraController_->GetGameCamera());
        draw.SetEnvironmentTexture(skyBoxTexture_);
        gameObjectManager_->DrawAll(draw);
        stageSettings_->Draw(draw);
        effectManager_->Draw(draw);

        skyBox_->SetTransform(originalSkyBoxT);

        ObjectBase::SetWvpIndex(0);
        EffectDefinition::SetWvpIndex(0);

        // 描画カメラをSceneウィンドウ用のデバッグカメラに復元
        draw.SetCamera(cameraController_->GetCamera());
      },
      [this](class Draw &draw) { DrawUI(draw); });

  // --- スカイボックス（背景）の初期化 ---
  skyBoxTexture_ = texture_->CreateTexture("Resources/DDS/SnowWorld.dds");
  skyBox_->Initialize(skyBoxTexture_);
  skyBox_->SetShader("SkyBoxShader");
  skyBox_->SetCullMode(kCullModeFront);
  skyBox_->SetFrustumCullingEnabled(false);
  skyBox_->SetLighting(false);
  skyBox_->SetTransform(skyBoxTransform_);
  skyBox_->SetName("SkyBox");

  // --- プレイヤー・ボスモデルの読み込みと初期化 ---
  ModelData playerModelData =
      AssimpLoadObjFile("Resources/gltf/Penguin", "RunPenguin.gltf");
  player_->Initialize(playerModelData);
  player_->SetOnCameraHitCallback([this]() {
    if (cameraController_) {
      cameraController_->Shake(1.5f, 0.45f, 35.0f);
    }
    SoundManager::GetInstance()->PlaySE(SoundManager::SE::Crash);
    GamePadInput::Rumble(0.4f, kHitRumbleMotorSpeed, kHitRumbleMotorSpeed);
  });
  player_->SetOnLandCallback([this]() {
    if (effectManager_) {
      effectManager_->EmitLand(player_->GetTransform().translate);
    }
  });

  ModelData bossModelData = AssetManager::LoadModel(
      "Resources/Model/StylizedIceKing", "StylizedIceKing.obj");
  boss_->Initialize(bossModelData);
  boss_->SetName("Boss");

  // --- オブジェクトマネージャーへの登録 ---
  gameObjectManager_->Clear();
  auto skyboxRenderObj = std::make_shared<RenderObject>(skyBox_);
  skyboxRenderObj->SetName("SkyBox");
  skyboxRenderObj->SetFrustumCullingEnabled(false);
  gameObjectManager_->AddObject(skyboxRenderObj);
  player_->SetName("Player");
  gameObjectManager_->AddObject(player_);
  gameObjectManager_->AddObject(boss_);

  // --- シーンライトの初期配置と登録 ---
  SetupDefaultLights();
  gameObjectManager_->AddObject(mainDirLight_);
  gameObjectManager_->AddObject(subDirLight_);
  gameObjectManager_->AddObject(coursePointLight_);
  gameObjectManager_->AddObject(bossPointLight_);

  // --- エディター用コールバック（シーン保存・読込・モデルD&D）の登録 ---
  EditorManager::SetSaveCallback([this](const std::string &filePath) {
    gameObjectManager_->SaveScene(filePath);
  });
  EditorManager::SetLoadCallback([this](const std::string &filePath) {
    gameObjectManager_->LoadScene(filePath);
  });
  EditorManager::SetFileDropCallback([this](const std::string &dropPath) {
    size_t lastSlash = dropPath.find_last_of("/\\");
    if (lastSlash != std::string::npos) {
      std::string dirPath = dropPath.substr(0, lastSlash);
      std::string fileName = dropPath.substr(lastSlash + 1);

      size_t extPos = fileName.find_last_of(".");
      if (extPos != std::string::npos) {
        std::string ext = fileName.substr(extPos);
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        if (ext == ".obj" || ext == ".gltf") {
          try {
            ModelData modelData = AssetManager::LoadModel(dirPath, fileName);
            auto model = std::make_shared<Model>();
            model->Initialize(modelData);
            model->SetName(fileName);

            auto renderObj = std::make_shared<RenderObject>(model);
            renderObj->SetName(fileName);
            gameObjectManager_->AddObject(renderObj);
          } catch (const std::exception &) {
          }
        }
      }
    }
  });

  // --- 障害物・アイテムの外部JSONパラメータ読み込み ---
  Obstacle::LoadParamsFromJson(Obstacle::kDefaultParamsFilePath);

  // --- ステージモデルの読み込みとステージ設定の初期化 ---
  ModelData roadModelData =
      AssetManager::LoadModel("Resources/Model/Ground", "Ground.obj");
  ModelData fallenTreeModel =
      AssetManager::LoadModel("Resources/Model/FallenTree", "FallenTree.obj");
  ModelData iceArchwayModel =
      AssetManager::LoadModel("Resources/Model/IceArchway", "IceArchway.obj");
  ModelData iceWallModel =
      AssetManager::LoadModel("Resources/Model/IceWall", "IceWall.obj");
  ModelData iceBomModel =
      AssetManager::LoadModel("Resources/Model/IceBom", "IceBom.obj");
  ModelData reflectingAttackModel = AssetManager::LoadModel(
      "Resources/Model/ReflectingAttack", "ReflectingAttack.obj");
  ModelData bonusEnemyModel = AssetManager::LoadModel(
      "Resources/Model/StylizedSnowman", "StylizedSnowman.obj");
  stageSettings_->Initialize(roadModelData, fallenTreeModel, iceArchwayModel,
                             iceWallModel, bonusEnemyModel, iceBomModel,
                             reflectingAttackModel, gameObjectManager_.get());

  // --- ボス設定・攻撃パターンスクリプト（外部JSON）の読み込み ---
  bossBattleController_->LoadConfigFromJson(
      BossBattleController::kDefaultBossConfigPath, boss_.get());

  // --- 初期ゲーム状態のセットアップ ---
  if (GetGameState() == GameState::Title) {
    ReturnToTitle();
  } else {
    ResetGame();
  }

  // --- サウンドシステムの初期化と初期BGM再生 ---
  SoundManager::GetInstance()->Initialize();
  if (GetGameState() == GameState::Title) {
    SoundManager::GetInstance()->PlayBGM(SoundManager::BGM::Title);
  }

  // --- 保存された設定ファイル（JSON）の自動読み込み ---
  std::filesystem::path defaultSettingsPath =
      "Resources/Json/GameScene/GameSceneSettings.json";
  if (std::filesystem::exists(defaultSettingsPath)) {
    LoadSettingsFromJson("GameSceneSettings");
  }

  // --- タイトルカメラの初期位置同期 ---
  if (GetGameState() == GameState::Title) {
    if (player_) {
      titleDirector_->UpdateCamera(player_.get(), cameraController_.get(),
                                   0.0f);
      cameraController_->Update();
    }
  }

  // --- 実績システムの初期化 ---
  achievementManager_->Initialize();
}

void GameScene::ResetGame() {
  // --- 各種ゲームオブジェクト・マネージャーの状態リセット ---
  stageSettings_->Reset();
  player_->Reset();
  boss_->Reset();
  bossBattleController_->Reset();
  effectManager_->ClearBarrier();
  effectManager_->ClearOneLaneWind();
  scoreManager_->Reset();
  achievementManager_->Reset();
  crashEffect_->Reset();
  rankingCutinEffect_->Reset();

  // --- 実績トラッキング用カウンター・タイマーのリセット ---
  playTime_ = 0.0f;
  jumpCount_ = 0;
  rollCount_ = 0;
  laneChangeCount_ = 0;
  unMovedTime_ = 0.0f;
  barrierBlockCount_ = 0;
  clearBombCount_ = 0;
  itemGetCount_ = 0;
  oneLaneClearCount_ = 0;
  bossBattleController_->ResetTotalReflectCount();
  wasJumping_ = false;
  wasRolling_ = false;
  if (player_) {
    lastPlayerLane_ = player_->GetLaneIndex();
  }

  // --- カメラとプレイ状態（3レーン/ギミック）の初期化 ---
  cameraController_->Reset(GameCameraController::kDefaultCameraTransform);

  ResetPlayingStateToThreeLane();
  stageSettings_->SetLaneCountImmediate(kThreeLaneCount);
  stageSettings_->SetSpawningPaused(false);
  player_->SetInvertedControls(false);
  GameSceneManager::GetInstance()->SetInBossBattle(false);
}

void GameScene::StartGame() {
  if (titleDirector_->IsExiting())
    return;

  // --- ゲーム開始前のカメラ・スポーン状態の準備 ---
  // タイトルの障害物を一瞬で消さず、新規スポーンのみ停止して手前の障害物がGOまでに自然に捌けるようにする
  stageSettings_->SetSpawningPaused(true);

  // --- コース上の不要な遠方障害物のクリア ---
  for (int i = 0; i < stageSettings_->GetMaxObstacles(); i++) {
    Obstacle *obs = stageSettings_->GetObstacle(i);
    if (obs && obs->GetIsActive()) {
      if (obs->GetTransform().translate.z > 28.0f) {
        obs->Deactivate();
      }
    }
  }

  // --- タイトル終了演出（ペンギン疾走・カメラ移動）の開始 ---
  titleDirector_->StartExit(cameraController_->GetTransform());
}

void GameScene::StartPlaying() {
  // --- ゲームプレイ状態への切り替え ---
  ChangeGameState(GameState::Playing);

  // --- カメラのリセットとプレイヤーの操作解禁準備 ---
  cameraController_->Reset(GameCameraController::kDefaultCameraTransform);
  ResetPlayingStateToThreeLane();
  stageSettings_->SetLaneCountImmediate(kThreeLaneCount);
  GameSceneManager::GetInstance()->SetInBossBattle(false);

  player_->SetAutoPilot(false);
  player_->SetInvertedControls(false);

  // --- ステージスクロール速度・障害物・アイテム出現率の設定 ---
  stageSettings_->ClearObstacles(startObstacleClearDistance_);
  stageSettings_->SetSpawningPaused(false);
  stageSettings_->SetItemSpawnChance(startItemSpawnChance_);
  stageSettings_->SetBaseScrollSpeed(playBaseScrollSpeed_);
  stageSettings_->SetScrollAcceleration(playScrollAcceleration_);

  // --- スコア・ボス・エフェクトのリセットとプレイBGM再生 ---
  scoreManager_->Reset();
  bossBattleController_->Reset();
  bossBattleController_->ResetTotalReflectCount();
  boss_->Reset();

  effectManager_->ClearBarrier();
  effectManager_->ClearOneLaneWind();
  SoundManager::GetInstance()->PlayBGM(SoundManager::BGM::Play);
}

void GameScene::ReturnToTitle() {
  // --- ゲーム状態のリセットとタイトル用パラメータ設定 ---
  ResetGame();
  player_->SetAutoPilot(true);
  stageSettings_->SetItemSpawnChance(0.0f);
  stageSettings_->SetBaseScrollSpeed(titleBaseScrollSpeed_);
  stageSettings_->SetScrollAcceleration(0.0f);
  stageSettings_->SetSpawningPaused(false);
  ChangeGameState(GameState::Title);

  // --- タイトルメニューおよびプレイヤー名入力状態のリセット ---
  titleSubView_ = TitleSubView::None;
  titleMenuIndex_ = TitleMenuItem::GameStart;
  titleAchievementPage_ = 0;
  isEditingTitlePlayerName_ = false;
  if (scoreManager_) {
    titlePlayerName_ = scoreManager_->GetPlayerName();
  }

  // --- タイトル演出ディレクターの初期化とタイトルBGM再生 ---
  titleDirector_->Reset();
  if (player_) {
    titleDirector_->UpdateCamera(player_.get(), cameraController_.get(), 0.0f);
    cameraController_->Update();
  }
  SoundManager::GetInstance()->PlayBGM(SoundManager::BGM::Title);
}

void GameScene::StartResultTransition(ResultTransition target) {
  // --- 二重遷移防止チェック ---
  if (FreezeTransition::GetInstance()->IsActive() ||
      resultTransition_ != ResultTransition::None) {
    return;
  }
  resultTransition_ = target;

  // --- 画面凍結・破砕トランジションの開始と完了時コールバック ---
  FreezeTransition::GetInstance()->Start(
      resultFreezeDuration_, resultShatterDuration_, [this, target]() {
        if (target == ResultTransition::Restart) {
          // リスタート時の初期化とカウントダウン演出開始
          ResetGame();
          ChangeGameState(GameState::Playing);
          cameraController_->Reset(
              GameCameraController::kDefaultCameraTransform);
          player_->SetAutoPilot(false);
          player_->SetInvertedControls(false);
          player_->SetInputEnabled(false);
          stageSettings_->ClearObstacles(startObstacleClearDistance_);
          stageSettings_->SetSpawningPaused(true);
          stageSettings_->SetBaseScrollSpeed(playBaseScrollSpeed_);
          stageSettings_->SetScrollAcceleration(0.0f);
          stageSettings_->SetItemSpawnChance(startItemSpawnChance_);
          titleDirector_->StartRestartCountdown();
        } else if (target == ResultTransition::Title) {
          // タイトル画面への復帰
          ReturnToTitle();
        }
        resultTransition_ = ResultTransition::None;
      });
}

void GameScene::Update() {
  // --- 共通タイマー・サウンドマネージャーの更新 ---
  ObjectBase::SetWvpIndex(0);
  EffectDefinition::SetWvpIndex(0);
  uiTimer_ += Engine::kDefaultDeltaTime;
  SoundManager::GetInstance()->Update();

  // タイトル開始演出タイマー更新
  titleDirector_->UpdateExit(Engine::kDefaultDeltaTime);

  // 設定保存・読み込み通知メッセージのタイマー更新
  if (settingsStatusTimer_ > 0.0f) {
    settingsStatusTimer_ -= Engine::kDefaultDeltaTime;
  }

  // --- デバッグ入力処理（レーン数切り替え・デバッグ描画・ライティング切替） ---
#ifdef _DEBUG
  if (Input::PushKey(DIK_Q)) {
    ChangePlayingState(PlayingState::ThreeLane);
  }
  if (Input::PushKey(DIK_E)) {
    ChangePlayingState(PlayingState::OneLane);
  }
  if (Input::PushKey(DIK_F1)) {
    ColliderComponent::ToggleDrawDebug();
  }
  if (Input::PushKey(DIK_F4)) {
    ToggleAllLighting();
  }
#endif

  // --- 一人称カメラ切り替え・画面効果テスト ---
  if (Input::PushKey(DIK_F2) || GamePadInput::PushButton(XINPUT_GAMEPAD_BACK) ||
      GamePadInput::PushButton(XINPUT_GAMEPAD_RIGHT_THUMB)) {
    cameraController_->ToggleFirstPerson(player_.get());
  }

  if (Input::PushKey(DIK_F3)) {
    if (!FreezeTransition::GetInstance()->IsActive()) {
      FreezeTransition::GetInstance()->Start();
    }
  }

  // --- エンジンの再生/停止（エディター/プレイ）状態同期 ---
  bool isEnginePlaying = EditorManager::IsPlaying();
  if (isEnginePlaying && GetGameState() == GameState::Editor) {
    ReturnToTitle();
  } else if (!isEnginePlaying && GetGameState() != GameState::Editor) {
    ChangeGameState(GameState::Editor);
  }

  // --- カメラトランジション（視点・レーン切り替え演出）の更新 ---
  cameraController_->UpdateTransition(stageSettings_.get(), [this]() {
    if (currentPlayingState_) {
      currentPlayingState_->OnCameraTransitionComplete(*this);
    }
  });

  // --- 通常カメラの追従更新とSkyBoxの同期 ---
  float timeScale = EditorManager::GetPlaySpeed();
  float sunDt = currentGameState_
                    ? currentGameState_->GetSunLightDeltaTime(timeScale)
                    : (Engine::kDefaultDeltaTime * timeScale);
  UpdateSunLight(sunDt);

  if (!cameraController_->IsFirstPerson()) {
    if (currentGameState_) {
      currentGameState_->UpdateCamera(*this,
                                      Engine::kDefaultDeltaTime * timeScale);
    }

    cameraController_->Update();

    // SkyBoxをカメラの位置に追従
    Transform skyboxTransform = skyBox_->GetTransform();
    skyboxTransform.translate =
        cameraController_->GetCamera()->GetTransform().translate;
    skyBox_->SetTransform(skyboxTransform);
  }

  // --- ゲームステート別の更新処理（Stateパターンへ委譲） ---
  if (currentGameState_) {
    if (auto nextState = currentGameState_->Update(*this)) {
      ChangeGameState(std::move(nextState));
    }
  }

  // --- 一人称視点（FPV）時のカメラ最終同期 ---
  if (cameraController_->IsFirstPerson()) {
    cameraController_->UpdateFirstPersonCamera(player_.get());
    cameraController_->Update();
    Transform skyboxTransform = skyBox_->GetTransform();
    skyboxTransform.translate =
        cameraController_->GetCamera()->GetTransform().translate;
    skyBox_->SetTransform(skyboxTransform);
  }

  // --- スピード・加速に応じた風ポストエフェクトの更新 ---
  UpdateWindPostEffect(Engine::kDefaultDeltaTime * timeScale);
}

void GameScene::UpdateWorldEntities(float timeScale, float speedMultiplier) {
  const Matrix4x4 &view = cameraController_->GetViewMatrix();

  // --- ワールド内ゲームオブジェクト・ステージの更新 ---
  gameObjectManager_->UpdateAll(view, speedMultiplier * timeScale);

  float activeWaterTime =
      cameraController_->GetGameCamera()
          ? cameraController_->GetGameCamera()->GetTotalTime()
          : cameraController_->GetCamera()->GetTotalTime();
  if (scoreManager_) {
    stageSettings_->SetCurrentRunDistance(scoreManager_->GetCurrentDistance());
  }
  stageSettings_->Update(view, timeScale, activeWaterTime);

  // --- エフェクト・パーティクルの更新と接地土煙・雪しぶきの発生判定 ---
  // スピードライン（通常3レーン時の高速疾走粒子）
  // ※ 1レーン時は画面集中線・前方スピードラインの代わりに、プレイヤーから後ろ(-Z)への風演出を出す
  float curScrollSpeed = stageSettings_->GetScrollSpeed();
  bool isOneLane = IsOneLaneMode();
  float trailSpeedScale = 1.0f;
  if (curScrollSpeed >= windStartSpeed_) {
    float speedRange = (std::max)(0.001f, windMaxSpeed_ - windStartSpeed_);
    float speedProgress =
        std::clamp((curScrollSpeed - windStartSpeed_) / speedRange, 0.0f, 1.5f);
    trailSpeedScale = 1.0f + speedProgress * 1.5f;
  }
  effectManager_->SetSpeedTrailActive(!isOneLane && curScrollSpeed >= windStartSpeed_,
                                      trailSpeedScale);
  float baseSpeed = (std::max)(0.05f, stageSettings_->GetBaseScrollSpeed());
  float oneLaneWindSpeedScale = std::clamp(curScrollSpeed / baseSpeed, 0.6f, 2.5f);
  effectManager_->SetOneLaneWindActive(isOneLane, oneLaneWindSpeedScale);

  effectManager_->PlayingUpdate(view, player_->GetTransform().translate);

  if (player_->GetIsRolling()) {
    // お腹滑り（ロール）中は激しい雪しぶきを連続発生
    effectManager_->EmitSlide(player_->GetTransform().translate);
  } else if (player_->GetTransform().translate.y <= kDustGroundThresholdY) {
    // 通常走行中の接地雪煙
    effectManager_->EmitDust(player_->GetTransform().translate);
  }
}

void GameScene::UpdatePlayingState(float timeScale, float scoreScrollSpeed) {
  if (!currentPlayingState_) {
    return;
  }
  if (auto nextState =
          currentPlayingState_->Update(*this, timeScale, scoreScrollSpeed)) {
    ChangePlayingState(std::move(nextState), false);
  }
}

void GameScene::UpdateAchievementTracking(float timeScale) {
  bool isCountdownActive =
      titleDirector_->IsCountdownActive() && !titleDirector_->IsInputAllowed();
  if (isCountdownActive) {
    // カウントダウン中（操作解禁前）は未操作タイマーをリセット維持
    unMovedTime_ = 0.0f;
    return;
  }

  float dt = (1.0f / 60.0f) * timeScale;
  playTime_ += dt;

  if (player_) {
    bool isJumping = player_->GetIsJumping();
    if (isJumping && !wasJumping_) {
      jumpCount_++;
      if (effectManager_) {
        effectManager_->EmitJump(player_->GetTransform().translate);
      }
    }
    wasJumping_ = isJumping;

    bool isRolling = player_->GetIsRolling();
    if (isRolling && !wasRolling_) {
      rollCount_++;
    }
    wasRolling_ = isRolling;

    int currentLane = player_->GetLaneIndex();
    if (currentLane != lastPlayerLane_) {
      laneChangeCount_++;
      lastPlayerLane_ = currentLane;
    }

    // ジャンプ中・ロール中・レーン移動中は「動いている」ため、未操作タイマーをリセット
    if (isJumping || isRolling || player_->IsChangingLane()) {
      unMovedTime_ = 0.0f;
    } else {
      unMovedTime_ += dt;
    }
  }

  // --- 実績用の数値渡しと実績判定・更新 ---
  AchievementContext achCtx;
  achCtx.distance = scoreManager_->GetCurrentDistance();
  achCtx.score = scoreManager_->GetCurrentScore();
  achCtx.bonusEnemyHitCount = scoreManager_->GetBonusEnemyHitCount();
  achCtx.playTime = playTime_;
  achCtx.isBossBattle = (GetPlayingState() == PlayingState::Boss);
  achCtx.isBossDefeated = (boss_ && boss_->GetState() == BossState::Defeat);
  achCtx.isOneLaneMode = IsOneLaneMode();
  achCtx.jumpCount = jumpCount_;
  achCtx.rollCount = rollCount_;
  achCtx.laneChangeCount = laneChangeCount_;
  achCtx.unMovedTime = unMovedTime_;
  achCtx.barrierBlockCount = barrierBlockCount_;
  achCtx.clearBombCount = clearBombCount_;
  achCtx.itemGetCount = itemGetCount_;
  achCtx.oneLaneClearCount = oneLaneClearCount_;
  achCtx.bossReflectCount = bossBattleController_->GetTotalReflectCount();
  achCtx.isFirstPerson = cameraController_->IsFirstPerson();
  achCtx.isDistanceFirstPlace = scoreManager_->IsDistanceFirstPlace();

  achievementManager_->Update(dt, achCtx, scoreManager_.get());
}

void GameScene::UpdateTitleTextInput() {
  bool isShift = Input::PressKey(DIK_LSHIFT) || Input::PressKey(DIK_RSHIFT);

  // --- 入力キー対応テーブル（アルファベット・数字） ---
  static const struct {
    uint32_t key;
    char lower;
    char upper;
  } kAlphabetKeys[] = {{DIK_A, 'a', 'A'}, {DIK_B, 'b', 'B'}, {DIK_C, 'c', 'C'},
                       {DIK_D, 'd', 'D'}, {DIK_E, 'e', 'E'}, {DIK_F, 'f', 'F'},
                       {DIK_G, 'g', 'G'}, {DIK_H, 'h', 'H'}, {DIK_I, 'i', 'I'},
                       {DIK_J, 'j', 'J'}, {DIK_K, 'k', 'K'}, {DIK_L, 'l', 'L'},
                       {DIK_M, 'm', 'M'}, {DIK_N, 'n', 'N'}, {DIK_O, 'o', 'O'},
                       {DIK_P, 'p', 'P'}, {DIK_Q, 'q', 'Q'}, {DIK_R, 'r', 'R'},
                       {DIK_S, 's', 'S'}, {DIK_T, 't', 'T'}, {DIK_U, 'u', 'U'},
                       {DIK_V, 'v', 'V'}, {DIK_W, 'w', 'W'}, {DIK_X, 'x', 'X'},
                       {DIK_Y, 'y', 'Y'}, {DIK_Z, 'z', 'Z'}};

  static const struct {
    uint32_t key;
    char num;
  } kNumberKeys[] = {{DIK_0, '0'},       {DIK_1, '1'},       {DIK_2, '2'},
                     {DIK_3, '3'},       {DIK_4, '4'},       {DIK_5, '5'},
                     {DIK_6, '6'},       {DIK_7, '7'},       {DIK_8, '8'},
                     {DIK_9, '9'},       {DIK_NUMPAD0, '0'}, {DIK_NUMPAD1, '1'},
                     {DIK_NUMPAD2, '2'}, {DIK_NUMPAD3, '3'}, {DIK_NUMPAD4, '4'},
                     {DIK_NUMPAD5, '5'}, {DIK_NUMPAD6, '6'}, {DIK_NUMPAD7, '7'},
                     {DIK_NUMPAD8, '8'}, {DIK_NUMPAD9, '9'}};

  constexpr size_t kMaxNameLength = 14;

  // --- 文字・記号キー入力の検知と文字列への追加 ---
  bool textChanged = false;
  if (titlePlayerName_.size() < kMaxNameLength) {
    for (const auto &entry : kAlphabetKeys) {
      if (Input::PushKey(entry.key)) {
        titlePlayerName_.push_back(isShift ? entry.upper : entry.lower);
        textChanged = true;
      }
    }
    for (const auto &entry : kNumberKeys) {
      if (Input::PushKey(entry.key)) {
        titlePlayerName_.push_back(entry.num);
        textChanged = true;
      }
    }
    if (Input::PushKey(DIK_MINUS)) {
      titlePlayerName_.push_back(isShift ? '_' : '-');
      textChanged = true;
    }
    if (Input::PushKey(DIK_SPACE)) {
      titlePlayerName_.push_back(' ');
      textChanged = true;
    }
  }

  // --- バックスペースキーによる1文字削除 ---
  if (Input::PushKey(DIK_BACKSPACE) && !titlePlayerName_.empty()) {
    titlePlayerName_.pop_back();
    textChanged = true;
  }

  // --- 入力されたプレイヤー名の反映 ---
  if (textChanged && scoreManager_) {
    scoreManager_->SetPlayerName(titlePlayerName_);
  }
}

void GameScene::CheckCollisions() {
  // --- カウントダウン中の衝突判定ガード ---
  if (titleDirector_->IsCountdownActive() &&
      !titleDirector_->IsInputAllowed()) {
    return; // カウントダウン中（GO前）は衝突判定を行わない安全ガード
  }

  // --- プレイヤーとステージ内全アクティブ障害物の当たり判定（Double Dispatch） ---
  auto playerCollider = player_->GetComponent<ColliderComponent>();

  for (int i = 0; i < stageSettings_->GetMaxObstacles(); i++) {
    Obstacle *obstacle = stageSettings_->GetObstacle(i);
    if (!obstacle->GetIsActive() || obstacle->GetIsHit())
      continue;

    auto obstacleCollider = obstacle->GetComponent<ColliderComponent>();
    bool hit = false;
    if (playerCollider && obstacleCollider) {
      // ColliderComponent の Double Dispatch による形状非依存の衝突判定
      hit = playerCollider->IntersectsWith(obstacleCollider.get());
    } else {
      hit = Collision::CheckAABB(player_->GetColliderAABB(),
                                 obstacle->GetColliderAABB());
    }

    if (hit) {
      if (obstacle->OnPlayerCollision(this, player_.get())) {
        break;
      }
      continue;
    }
  }
}

void GameScene::TriggerPlayerHit(bool isTrip, bool isLargeObstacle) {
  // ---
  // 被弾時の演出・フィードバック発生（クラッシュ、画面揺れ、SE、コントローラー振動、氷片パーティクル）
  // ---
  ChangeGameState(GameState::PlayerHit);
  crashEffect_->Reset();
  cameraController_->ShakeImpact();
  SoundManager::GetInstance()->PlaySE(SoundManager::SE::Crash);
  GamePadInput::Rumble(hitRumbleDuration_,
                       static_cast<WORD>(hitRumbleMotorSpeed_),
                       static_cast<WORD>(hitRumbleMotorSpeed_));
  if (effectManager_) {
    effectManager_->EmitPlayerHit(player_->GetTransform().translate);
  }

  // --- ボス戦中のボス状態遷移 ---
  if (GetPlayingState() == PlayingState::Boss && boss_->GetIsActive()) {
    boss_->ChangeState(BossState::Victory);
  }

  // --- ステージ・プレイヤーのゲームオーバー状態設定 ---
  stageSettings_->SetGameOver(true);

  // カメラの位置を取得（画面中央の手前距離の位置）
  Vector3 cameraHitTarget = {0.0f, 3.0f, -12.5f};
  if (cameraController_ && cameraController_->GetGameCamera()) {
    Vector2 screenSize = Camera::GetScreenSize();
    if (screenSize.x <= 0.0f || screenSize.y <= 0.0f) {
      screenSize = {Camera::kDefaultScreenWidth, Camera::kDefaultScreenHeight};
    }
    // カメラの画面中央・手前約2.2mのワールド座標を取得
    cameraHitTarget =
        cameraController_->GetGameCamera()->GetScreenWorldPosition(
            {screenSize.x * 0.5f, screenSize.y * 0.5f}, 2.2f);
  }

  player_->OnHit(isTrip, isLargeObstacle, cameraHitTarget);

  // --- スコア記録とオンラインランキングへのスコア送信・順位取得 ---
  scoreManager_->RecordCurrentScores();
  scoreManager_->SendOnlineScoreAndFetchRanking();
}

void GameScene::CheckKeepRolling() {
  // --- 障害物下通過中のスライディング強制継続判定 ---
  bool keepRolling = false;
  if (player_->GetIsRolling()) {
    const Transform &playerTransform = player_->GetTransform();
    AABB standingAABB = player_->GetStandingColliderAABB();

    for (int i = 0; i < stageSettings_->GetMaxObstacles(); i++) {
      Obstacle *obstacle = stageSettings_->GetObstacle(i);
      if (!obstacle->GetIsActive() || obstacle->GetIsHit())
        continue;

      if (obstacle->CanRollUnder()) {
        AABB obstacleAABB = obstacle->GetColliderAABB();

        if (Collision::CheckAABB(standingAABB, obstacleAABB)) {
          if (playerTransform.translate.z >
              obstacle->GetTransform().translate.z) {
            keepRolling = true;
            break;
          }
        }
      }
    }
  }
  player_->SetKeepRolling(keepRolling);
}

void GameScene::ChangePlayingState(PlayingState newState, bool force) {
  PlayingState prevState = GetPlayingState();
  if (!force && currentPlayingState_ && prevState == newState) {
    return;
  }
  ChangePlayingState(CreatePlayingState(newState, prevState), force);
}

void GameScene::ChangePlayingState(std::unique_ptr<IPlayingState> newState,
                                   bool force) {
  if (!newState) {
    return;
  }
  PlayingState prevState = GetPlayingState();
  PlayingState nextType = newState->GetType();
  if (!force && currentPlayingState_ && prevState == nextType) {
    return;
  }

  // --- 前の状態からの離脱処理（Stateパターンへ委譲） ---
  if (currentPlayingState_) {
    currentPlayingState_->Exit(*this, nextType);
  }

  currentPlayingState_ = std::move(newState);

  // --- 遷移先状態に応じたカメラ目標値・レーン数・初期化設定 ---
  Transform target = GameCameraController::kDefaultCameraTransform;
  int laneCount = kThreeLaneCount;
  if (currentPlayingState_) {
    currentPlayingState_->Enter(*this, prevState, target, laneCount);
  }

  // --- カメラトランジション（視点・レーン切り替えアニメーション）の開始 ---
  cameraController_->StartTransition(target, laneCount, stageSettings_.get());
}

Camera *GameScene::GetCamera() {
  return cameraController_ ? cameraController_->GetCamera() : nullptr;
}

void GameScene::DrawActionGuideLines(class Draw &draw) {
  if (!showActionGuideLines_) {
    return;
  }

  LineRenderer *lineRenderer = draw.GetLineRenderer();
  if (!lineRenderer || !stageSettings_ || !player_) {
    return;
  }

  Vector3 playerPos = player_->GetTransform().translate;
  float yGround = guideLineHeight_; // 雪面に埋もれない高さ

  // --- 1. プレイヤー足元のタイミング判定線（横線のみ） ---
  if (showPlayerTargetLine_) {
    int minLane = stageSettings_->GetMinLaneIndexAtZ(playerPos.z);
    int maxLane = stageSettings_->GetMaxLaneIndexAtZ(playerPos.z);
    float laneWidth = stageSettings_->GetEffectiveLaneWidthAtZ(playerPos.z);

    float xLeft = (static_cast<float>(minLane) - 0.5f) * laneWidth;
    float xRight = (static_cast<float>(maxLane) + 0.5f) * laneWidth;

    lineRenderer->AddLine({xLeft, yGround, playerPos.z},
                          {xRight, yGround, playerPos.z},
                          playerTargetLineColor_);
  }

  // --- 2. 各障害物に対するジャンプ / しゃがみガイド線（横線のみ） ---
  int maxObstacles = stageSettings_->GetMaxObstacles();
  for (int i = 0; i < maxObstacles; i++) {
    Obstacle *obstacle = stageSettings_->GetObstacle(i);
    if (!obstacle || !obstacle->GetIsActive() || obstacle->GetIsHit()) {
      continue;
    }

    Obstacle::Type type = obstacle->GetType();
    bool isJump = (type == Obstacle::Type::Low || type == Obstacle::Type::BossAttackLow);
    bool isRoll = (type == Obstacle::Type::High || type == Obstacle::Type::BossAttackHigh);

    if (!isJump && !isRoll) {
      continue;
    }

    Vector3 obsPos = obstacle->GetTransform().translate;
    bool isBossAttack = obstacle->IsBossAttackType();

    // 障害物の進行方向に応じた手前側（プレイヤー側）オフセット＆視界カリング設定
    struct GuideDirectionSpec {
      float forwardDir;
      float minOffsetZ;
      float maxOffsetZ;
    };
    static constexpr GuideDirectionSpec kGuideDirSpecs[2] = {
        {-1.0f, -2.5f, 85.0f},  // 通常障害物
        {1.0f,  -60.0f, 2.5f},  // ボス攻撃
    };
    const auto &dirSpec = kGuideDirSpecs[isBossAttack ? 1 : 0];

    struct GuideActionSpec {
      float timingDist;
      Vector4 color;
    };
    const GuideActionSpec actionSpecs[2] = {
        {rollGuideTimingDistance_, rollGuideColor_}, // Roll
        {jumpGuideTimingDistance_, jumpGuideColor_}, // Jump
    };
    const auto &actionSpec = actionSpecs[isJump ? 1 : 0];

    float guideZ = obsPos.z + dirSpec.forwardDir * actionSpec.timingDist;
    float pZ = playerPos.z;
    if (guideZ < pZ + dirSpec.minOffsetZ || guideZ > pZ + dirSpec.maxOffsetZ) {
      continue;
    }

    Vector4 color = actionSpec.color;

    // 障害物のレーン幅に応じた横幅
    float laneWidth = stageSettings_->GetEffectiveLaneWidthAtZ(guideZ);
    float halfWidth = (std::max)(obstacle->GetCollisionWidth() * 0.5f, laneWidth * 0.48f);
    float xLeft = obsPos.x - halfWidth;
    float xRight = obsPos.x + halfWidth;

    // 純粋な横線だけを描画（くっきり見えるよう前後に微小オフセットをつけて太さを表現）
    constexpr float kOffsets[] = {-0.04f, -0.02f, 0.0f, 0.02f, 0.04f};
    for (float offZ : kOffsets) {
      lineRenderer->AddLine({xLeft, yGround, guideZ + offZ},
                            {xRight, yGround, guideZ + offZ},
                            color);
    }
  }
}

void GameScene::Draw(class Draw &draw) {
  // --- カメラ・環境テクスチャの設定 ---
  draw_ = &draw;
  draw.SetCamera(cameraController_->GetCamera());
  draw.SetEnvironmentTexture(skyBoxTexture_);

  // --- 3Dワールドオブジェクト・ステージ・3Dエフェクトの描画 ---
  gameObjectManager_->DrawAll(draw);
  stageSettings_->Draw(draw);
  effectManager_->Draw(draw);

  // --- アクションタイミング（ジャンプ・しゃがみ）ガイド線の描画 ---
  DrawActionGuideLines(draw);
}

void GameScene::DrawUI(class Draw &draw) {
  draw_ = &draw;

  // ---
  // HUD描画コンテキスト（GameHUDContext）への各種ゲーム数値・状態の収集と受け渡し
  // ---
  GameHUDContext ctx;
  ctx.gameState = static_cast<int>(GetGameState());
  ctx.playingState = static_cast<int>(GetPlayingState());
  ctx.currentDistance = scoreManager_->GetCurrentDistance();
  ctx.currentScore = scoreManager_->GetCurrentScore();
  ctx.bonusEnemyHitCount = scoreManager_->GetBonusEnemyHitCount();
  ctx.scrollSpeed = stageSettings_->GetScrollSpeed();
  ctx.baseScrollSpeed = stageSettings_->GetBaseScrollSpeed();
  ctx.maxScrollSpeed = stageSettings_->GetMaxScrollSpeed();
  ctx.topRankings = scoreManager_->GetTopRankings();
  ctx.topScoreRankings = scoreManager_->GetTopScoreRankings();
  ctx.isOneLaneMode = IsOneLaneMode();
  ctx.oneLaneClearedWaves = stageSettings_->GetOneLaneClearedWaves();
  ctx.oneLaneTotalWaves = stageSettings_->GetOneLaneTotalWaves();
  ctx.boss = boss_.get();
  ctx.stageSettings = stageSettings_.get();
  ctx.reflectLane = bossBattleController_->GetReflectLane();
  ctx.uiTimer = uiTimer_;
  ctx.resultTimer =
      currentGameState_ ? currentGameState_->GetResultTimer() : 0.0f;
  ctx.isTitleExiting = titleDirector_->IsExiting();
  ctx.titleExitTimer = titleDirector_->GetExitTimer();
  ctx.titleExitDuration = titleDirector_->GetExitDuration();
  ctx.isFirstPersonView = cameraController_->IsFirstPerson();
  ctx.crashSprite = crashEffect_->GetSprite();

  auto rankingMgr = FirebaseRankingManager::GetInstance();
  ctx.onlineScoreRankings = &rankingMgr->GetCachedScoreRankings();
  ctx.onlineDistanceRankings = &rankingMgr->GetCachedDistanceRankings();
  ctx.lastSubmittedDocId = &rankingMgr->GetLastSubmittedDocId();
  ctx.playerName = &scoreManager_->GetPlayerName();
  ctx.localDistanceRank = scoreManager_->GetLastDistanceRank();
  ctx.localScoreRank = scoreManager_->GetLastScoreRank();
  ctx.isOnlineRankingSending = rankingMgr->IsSending();
  ctx.isOnlineRankingFetching = rankingMgr->IsFetching();
  ctx.isOnlineRankingConfigured = rankingMgr->IsConfigured();

  // タイトル画面メニュー＆名前登録
  ctx.titleMenuIndex = static_cast<int>(titleMenuIndex_);
  ctx.titleSubView = static_cast<int>(titleSubView_);
  ctx.titleAchievementPage = titleAchievementPage_;
  ctx.titlePlayerName = &titlePlayerName_;
  ctx.isEditingTitlePlayerName = isEditingTitlePlayerName_;
  ctx.achievementManager = achievementManager_.get();
  ctx.resultAchievementScroll =
      currentGameState_ ? currentGameState_->GetResultAchievementScrollOffset()
                        : 0;

  // 設定画面（音量調整）
  auto *gsm = GameSceneManager::GetInstance();
  bool isPauseSettingsOpen =
      currentGameState_ && currentGameState_->IsPauseSettingsOpen();
  ctx.isSettingsOpen =
      (titleSubView_ == TitleSubView::Settings) || isPauseSettingsOpen;
  ctx.settingsMenuIndex = settingsMenuIndex_;
  ctx.masterVolume = gsm->GetMasterVolume();
  ctx.bgmVolume = gsm->GetBGMVolume();
  ctx.seVolume = gsm->GetSEVolume();
  ctx.showActionGuideLines = showActionGuideLines_;

  // --- メインゲームHUD（2D UI）の描画 ---
  gameHUD_->DrawHUD(draw, ctx);

  // --- ペンギン1位カットイン演出の描画 ---
  if (currentGameState_ &&
      currentGameState_->ShouldRenderRankingCutIn(*this)) {
    rankingCutinEffect_->Render(draw);
  }

  // --- タイトル演出ペンギン疾走の描画 ---
  titleDirector_->DrawPenguins(draw);

  // --- 実績解除通知ポップアップの描画 ---
  if (achievementManager_) {
    if ((!currentGameState_ ||
         currentGameState_->ShouldDrawAchievementPopup()) &&
        !titleDirector_->IsCountdownActive()) {
      achievementManager_->DrawUI(draw);
    }
  }

  // --- 最前面の画面凍結・破片トランジション演出の描画 ---
  FreezeTransition::GetInstance()->Draw(draw);
}

void GameScene::ImGui() {
  // --- エディター・デバッグ調整用GUI（ImGui）の描画 ---
#ifdef _USE_IMGUI
  if (ImGui::Begin("ゲームシーン###GameScene")) {

    // 設定プリセット (JSON 保存 / 読み込み)
    if (ImGui::CollapsingHeader("設定プリセット (JSON 保存 / 読み込み)",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::InputText("設定ファイル名", settingsFileName_,
                       sizeof(settingsFileName_));

      std::filesystem::path dir = "Resources/Json/GameScene";
      std::vector<std::string> jsonFiles;
      if (std::filesystem::exists(dir)) {
        for (const auto &entry : std::filesystem::directory_iterator(dir)) {
          if (entry.path().extension() == ".json") {
            jsonFiles.push_back(entry.path().filename().string());
          }
        }
      }

      if (ImGui::BeginCombo("保存済み設定一覧", settingsFileName_)) {
        for (const auto &file : jsonFiles) {
          std::string nameWithoutExt = file;
          size_t extPos = nameWithoutExt.find(".json");
          if (extPos != std::string::npos) {
            nameWithoutExt = nameWithoutExt.substr(0, extPos);
          }

          bool is_selected = (std::string(settingsFileName_) == nameWithoutExt);
          if (ImGui::Selectable(file.c_str(), is_selected)) {
            strncpy_s(settingsFileName_, sizeof(settingsFileName_),
                      nameWithoutExt.c_str(), _TRUNCATE);
          }
          if (is_selected) {
            ImGui::SetItemDefaultFocus();
          }
        }
        ImGui::EndCombo();
      }

      if (ImGui::Button("JSONに保存 (Save)", ImVec2(140, 0))) {
        SaveSettingsToJson(settingsFileName_);
      }
      ImGui::SameLine();
      if (ImGui::Button("JSONから読み込み (Load)", ImVec2(160, 0))) {
        LoadSettingsFromJson(settingsFileName_);
      }
      ImGui::SameLine();
      if (ImGui::Button("初期設定を復元", ImVec2(120, 0))) {
        ResetSettingsToDefault();
      }
      if (ImGui::Button("全外部JSONを一括再読込 (背景/出現/ボス/障害物/実績/音)",
                        ImVec2(-1, 0))) {
        ReloadAllExternalData();
      }

      if (settingsStatusTimer_ > 0.0f) {
        ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.4f, 1.0f), "%s",
                           settingsStatusMessage_.c_str());
      }
      ImGui::Separator();
    }

    // アクションタイミングガイド設定（ジャンプ・しゃがみ）
    if (ImGui::CollapsingHeader("アクションタイミングガイド線 (Jump / Duck Guide)",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::Checkbox("ガイド線を表示 (Show Guide Lines)", &showActionGuideLines_);
      if (showActionGuideLines_) {
        ImGui::SliderFloat("線の地面高さ (Height) [m]", &guideLineHeight_, 2.0f,
                           2.5f, "%.2f m");
        ImGui::Checkbox("プレイヤー足元の判定線を表示 (Player Target Line)",
                        &showPlayerTargetLine_);
        ImGui::ColorEdit4("判定線色##TargetLineCol", &playerTargetLineColor_.x);

        ImGui::Separator();
        ImGui::Text("ジャンプガイド (Jump Guide):");
        ImGui::SliderFloat("手前距離 (Jump Distance) [m]",
                           &jumpGuideTimingDistance_, 1.0f, 8.0f, "%.2f m");
        ImGui::ColorEdit4("ジャンプガイド色##JumpGuideCol", &jumpGuideColor_.x);

        ImGui::Separator();
        ImGui::Text("しゃがみ/ロールガイド (Roll/Slide Guide):");
        ImGui::SliderFloat("手前距離 (Roll Distance) [m]",
                           &rollGuideTimingDistance_, 1.0f, 6.0f, "%.2f m");
        ImGui::ColorEdit4("しゃがみガイド色##RollGuideCol", &rollGuideColor_.x);

        if (ImGui::Button("ガイド設定を初期値に戻す")) {
          guideLineHeight_ = 2.18f;
          jumpGuideTimingDistance_ = 3.0f;
          rollGuideTimingDistance_ = 3.0f;
          jumpGuideColor_ = {0.15f, 0.95f, 0.35f, 1.0f};
          rollGuideColor_ = {1.0f, 0.65f, 0.05f, 1.0f};
          playerTargetLineColor_ = {0.35f, 0.85f, 1.0f, 0.7f};
          showPlayerTargetLine_ = true;
        }
      }
      ImGui::Separator();
    }

    // デバッグ用ライティング＆太陽移動クイックパネル
    if (ImGui::CollapsingHeader("ライティング・太陽軌道 デバッグ切替 (Shortcut: F4)",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
      bool masterLight = isMasterLightingEnabled_;
      if (ImGui::Checkbox(
              "シーン全体のライティングを一括有効化 (Master Lighting ON/OFF)",
              &masterLight)) {
        SetAllLighting(masterLight);
      }
      ImGui::SameLine();
      if (ImGui::SmallButton("一括ON")) {
        SetAllLighting(true);
      }
      ImGui::SameLine();
      if (ImGui::SmallButton("一括OFF")) {
        SetAllLighting(false);
      }

      bool obsLightQuick = stageSettings_->GetObstacleLighting();
      if (ImGui::Checkbox("障害物##QuickLight", &obsLightQuick)) {
        stageSettings_->SetObstacleLighting(obsLightQuick);
      }
      ImGui::SameLine();
      bool obsReflectQuick = stageSettings_->GetObstacleEnvironmentReflection();
      if (ImGui::Checkbox("障害物鏡面反射##QuickReflect", &obsReflectQuick)) {
        stageSettings_->SetObstacleEnvironmentReflection(obsReflectQuick);
      }
      ImGui::SameLine();
      bool driftLightQuick = stageSettings_->GetDriftIceLighting();
      if (ImGui::Checkbox("流氷・アザラシ##QuickLight", &driftLightQuick)) {
        stageSettings_->SetDriftIceLighting(driftLightQuick);
      }
      ImGui::SameLine();
      bool roadLightQuick = stageSettings_->GetRoadLighting();
      if (ImGui::Checkbox("地面##QuickLight", &roadLightQuick)) {
        stageSettings_->SetRoadLighting(roadLightQuick);
      }
      ImGui::SameLine();
      bool waterLightQuick = stageSettings_->GetWaterLighting();
      if (ImGui::Checkbox("海面##QuickLight", &waterLightQuick)) {
        stageSettings_->SetWaterLighting(waterLightQuick);
      }
      ImGui::SameLine();
      bool playerLightQuick = player_ ? player_->GetLighting() : true;
      if (ImGui::Checkbox("プレイヤー##QuickLight", &playerLightQuick)) {
        if (player_) player_->SetLighting(playerLightQuick);
      }
      ImGui::SameLine();
      bool bossLightQuick = boss_ ? boss_->GetLighting() : true;
      if (ImGui::Checkbox("ボス##QuickLight", &bossLightQuick)) {
        if (boss_) boss_->SetLighting(bossLightQuick);
      }

      ImGui::Separator();
      ImGui::Checkbox("太陽のようにライトを自動で動かす (Sun Orbit)",
                      &isSunOrbitEnabled_);
      ImGui::SameLine();
      if (ImGui::Checkbox("時間帯で太陽の色を変える (朝・昼・夕・夜)",
                          &isSunColorTransitionEnabled_)) {
        UpdateSunLight(0.0f);
      }
      ImGui::SliderFloat("太陽の1周時間 (秒)", &sunCycleDuration_, 4.0f, 120.0f,
                         "%.1f 秒/周");
      float deg = sunAngle_ * (180.0f / 3.14159265f);
      if (ImGui::SliderFloat("現在の太陽角度 (0°=昼, 90°=夕, 180°=夜, 270°=朝)",
                             &deg, 0.0f, 360.0f, "%.1f°")) {
        sunAngle_ = deg * (3.14159265f / 180.0f);
        UpdateSunLight(0.0f);
      }
      ImGui::Text("時間帯プリセット:");
      struct TimeOfDayPreset {
        const char *label;
        float angle;
      };
      static constexpr TimeOfDayPreset kTimePresets[] = {
          {"昼 (白・明るく)", 0.0f},
          {"夕 (赤色・薄暗く)", 1.570796f},
          {"夜 (くらくして)", 3.141593f},
          {"朝 (赤色・薄暗く)", 4.712389f},
      };
      for (const auto &preset : kTimePresets) {
        ImGui::SameLine();
        if (ImGui::SmallButton(preset.label)) {
          sunAngle_ = preset.angle;
          UpdateSunLight(0.0f);
        }
      }
      if (ImGui::SliderFloat("夜の明るさ倍率", &nightIntensityScale_, 0.0f,
                             2.0f, "%.2f")) {
        UpdateSunLight(0.0f);
      }
      if (ImGui::SliderFloat("夜の空の明るさ", &nightSkyBrightness_, 0.0f,
                             1.0f, "%.2f")) {
        UpdateSunLight(0.0f);
      }
      ImGui::Separator();
    }

    // リザルト時の表示
    if (GetGameState() == GameState::GameOver) {
      ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.85f, 0.65f, 0.2f, 1.0f));
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.9f, 0.4f, 1.0f));
      bool open = ImGui::CollapsingHeader("=== リザルト ===",
                                          ImGuiTreeNodeFlags_DefaultOpen);
      ImGui::PopStyleColor(2);

      if (open) {
        ImGui::Text("走行距離: %.2f m", scoreManager_->GetCurrentDistance());
        ImGui::Text("スコア: %.0f", scoreManager_->GetCurrentScore());
        ImGui::Separator();

        scoreManager_->ImGui();
        ImGui::Separator();

        if (ImGui::Button("リスタート (1)", ImVec2(160, 35))) {
          StartResultTransition(ResultTransition::Restart);
        }
        ImGui::SameLine();
        if (ImGui::Button("タイトルへ戻る (2)", ImVec2(160, 35))) {
          StartResultTransition(ResultTransition::Title);
        }
        ImGui::Separator();
      }
    }

    // ペンギン1位カットイン演出
    if (ImGui::CollapsingHeader("ペンギン1位カットイン演出",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
      struct CutinTestButton {
        const char *buttonLabel;
        float width;
        const char *radioLabel;
        RankingCutinEffect::CutinType type;
      };
      static constexpr CutinTestButton kCutinTests[3] = {
          {"スコア1位カットインをテスト再生", 220.0f, "スコア1位演出",
           RankingCutinEffect::CutinType::Score},
          {"走行距離1位カットインをテスト再生", 220.0f, "走行距離1位演出",
           RankingCutinEffect::CutinType::Distance},
          {"ダブル1位カットインをテスト再生", 200.0f, "ダブル1位演出",
           RankingCutinEffect::CutinType::Double},
      };
      for (int i = 0; i < 3; ++i) {
        if (i > 0) {
          ImGui::SameLine();
        }
        if (ImGui::Button(kCutinTests[i].buttonLabel,
                          ImVec2(kCutinTests[i].width, 32))) {
          ChangeGameState(
              std::make_unique<FirstPlaceCutInSceneState>(kCutinTests[i].type));
        }
      }

      ImGui::Checkbox("ゲームオーバー時に常時カットインを再生 (テスト用)",
                      &forceFirstPlaceCutInTest_);
      if (forceFirstPlaceCutInTest_) {
        for (int i = 0; i < 3; ++i) {
          if (i > 0) {
            ImGui::SameLine();
          }
          ImGui::RadioButton(kCutinTests[i].radioLabel, &testCutinType_, i);
        }
      }

      rankingCutinEffect_->ImGui();
      ImGui::Separator();
    }

    // カメラ設定
    cameraController_->ImGui(player_.get(), [this](int presetIndex) {
      static constexpr PlayingState kPresetStates[3] = {
          PlayingState::ThreeLane,
          PlayingState::OneLane,
          PlayingState::Boss,
      };
      if (presetIndex >= 0 && presetIndex < 3) {
        ChangePlayingState(kPresetStates[presetIndex], true);
      }
    });

    // タイトル設定
    titleDirector_->ImGui();

    // タイトルメニュー・プレイヤー名デバッグ設定
    if (GetGameState() == GameState::Title &&
        ImGui::CollapsingHeader("タイトルメニュー・プレイヤー名設定",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
      char nameBuf[32];
      snprintf(nameBuf, sizeof(nameBuf), "%s", titlePlayerName_.c_str());
      if (ImGui::InputText("登録プレイヤー名", nameBuf, sizeof(nameBuf))) {
        titlePlayerName_ = nameBuf;
        if (scoreManager_) {
          scoreManager_->SetPlayerName(titlePlayerName_);
        }
      }
      ImGui::Checkbox("名前入力中 (Space入力/Enter決定)",
                      &isEditingTitlePlayerName_);

      const char *menuNames[] = {"0: 名前登録バー",   "1: ゲームスタート",
                                 "2: ランキング確認", "3: 実績一覧",
                                 "4: 操作説明",       "5: ゲーム終了"};
      int curMenuIdx = static_cast<int>(titleMenuIndex_);
      if (ImGui::Combo("選択中メニュー項目", &curMenuIdx, menuNames,
                       IM_ARRAYSIZE(menuNames))) {
        titleMenuIndex_ = static_cast<TitleMenuItem>(curMenuIdx);
      }

      const char *subViewNames[] = {"なし", "オンラインランキング", "操作説明",
                                    "実績一覧"};
      int curSubView = static_cast<int>(titleSubView_);
      if (ImGui::Combo("モーダルサブビュー", &curSubView, subViewNames,
                       IM_ARRAYSIZE(subViewNames))) {
        titleSubView_ = static_cast<TitleSubView>(curSubView);
      }
    }

    // サウンド設定
    if (ImGui::CollapsingHeader("サウンド設定",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
      auto *gsm = GameSceneManager::GetInstance();
      float masterVol = gsm->GetMasterVolume();
      float bgmVol = gsm->GetBGMVolume();
      float seVol = gsm->GetSEVolume();

      if (ImGui::SliderFloat("マスター音量", &masterVol, 0.0f, 1.0f, "%.2f")) {
        gsm->SetMasterVolume(masterVol);
      }
      if (ImGui::SliderFloat("BGM音量", &bgmVol, 0.0f, 1.0f, "%.2f")) {
        gsm->SetBGMVolume(bgmVol);
      }
      if (ImGui::SliderFloat("SE音量", &seVol, 0.0f, 1.0f, "%.2f")) {
        gsm->SetSEVolume(seVol);
      }

      ImGui::Separator();
      ImGui::Text("BGMテスト再生:");
      struct BgmTestButton {
        const char *label;
        SoundManager::BGM bgm;
      };
      static constexpr BgmTestButton kBgmButtons[] = {
          {"タイトルBGM", SoundManager::BGM::Title},
          {"プレイBGM (BlackDiamond)", SoundManager::BGM::Play},
          {"ボスBGM", SoundManager::BGM::Boss},
      };
      for (const auto &btn : kBgmButtons) {
        if (ImGui::Button(btn.label)) {
          SoundManager::GetInstance()->PlayBGM(btn.bgm);
        }
        ImGui::SameLine();
      }
      if (ImGui::Button("BGM停止")) {
        SoundManager::GetInstance()->StopBGM();
      }

      ImGui::Text("SEテスト再生:");
      struct SeTestButton {
        const char *label;
        SoundManager::SE se;
        bool newRow;
      };
      static constexpr SeTestButton kSeButtons[] = {
          {"ジャンプ##SE", SoundManager::SE::Jump, true},
          {"着地##SE", SoundManager::SE::Land, false},
          {"スライディング##SE", SoundManager::SE::Slide, false},
          {"バリア##SE", SoundManager::SE::Barrier, false},
          {"バリア破壊##SE", SoundManager::SE::BarrierBreak, false},
          {"ボーナス獲得##SE", SoundManager::SE::BonusHit, true},
          {"ボス弾反射##SE", SoundManager::SE::BossReflect, false},
          {"ボス撃破##SE", SoundManager::SE::BossDefeat, false},
          {"クラッシュ##SE", SoundManager::SE::Crash, false},
      };
      for (const auto &btn : kSeButtons) {
        if (!btn.newRow) {
          ImGui::SameLine();
        }
        if (ImGui::Button(btn.label)) {
          SoundManager::GetInstance()->PlaySE(btn.se);
        }
      }
    }

    // ゲームステート
    if (ImGui::CollapsingHeader("ゲームステート",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
      const char *stateNames[] = {"タイトル", "プレイ中",       "一時停止",
                                  "被弾",     "1位カットイン", "ゲームオーバー",
                                  "エディター"};
      ImGui::Text("現在のゲーム状態: %s",
                  stateNames[static_cast<int>(GetGameState())]);

      const char *playingStateNames[] = {"3レーン", "1レーン", "ボス戦"};
      int currentStateIdx = static_cast<int>(GetPlayingState());
      if (ImGui::Combo("プレイモード", &currentStateIdx, playingStateNames,
                       3)) {
        PlayingState newState = static_cast<PlayingState>(currentStateIdx);
        ChangePlayingState(newState);
      }

      ImGui::Separator();

      // プレイヤー情報
      if (ImGui::TreeNode("プレイヤー情報")) {
        const Transform &playerTransform = player_->GetTransform();
        ImGui::Text("位置: (%.2f, %.2f, %.2f)", playerTransform.translate.x,
                    playerTransform.translate.y, playerTransform.translate.z);
        ImGui::Text("ローリング状態: %s",
                    player_->GetIsRolling() ? "YES" : "NO");
        ImGui::Text("ジャンプ状態: %s", player_->GetIsJumping() ? "YES" : "NO");

        float jumpPower = player_->GetJumpPower();
        if (ImGui::SliderFloat("ジャンプ力", &jumpPower, 0.10f, 0.40f,
                               "%.3f")) {
          player_->SetJumpPower(jumpPower);
        }
        float gravity = player_->GetGravity();
        if (ImGui::SliderFloat("重力加速度", &gravity, 0.005f, 0.040f,
                               "%.4f")) {
          player_->SetGravity(gravity);
        }
        float laneSpeed = player_->GetLaneChangeSpeed();
        if (ImGui::SliderFloat("レーン移動速度", &laneSpeed, 0.05f, 0.50f,
                               "%.2f")) {
          player_->SetLaneChangeSpeed(laneSpeed);
        }
        float rollDuration = player_->GetRollDuration();
        if (ImGui::SliderFloat("ローリング時間", &rollDuration, 10.0f, 90.0f,
                               "%.0f f")) {
          player_->SetRollDuration(rollDuration);
        }

        float estAirFrames =
            gravity > 0.0f ? ((2.0f * jumpPower / gravity) + 1.0f) : 0.0f;
        float estMaxHeight = gravity > 0.0f
                                 ? ((jumpPower * jumpPower) / (2.0f * gravity))
                                 : 0.0f;
        ImGui::Text("ジャンプ滞空時間: %.0f フレーム (%.2f 秒)", estAirFrames,
                    estAirFrames / 60.0f);
        ImGui::Text("最大ジャンプ高度: +%.2f m", estMaxHeight);
        ImGui::Text("レーン移動所要時間: %.0f フレーム",
                    laneSpeed > 0.0f ? (1.0f / laneSpeed) : 0.0f);
        ImGui::Text("ローリング持続時間: %.0f フレーム (%.2f 秒)", rollDuration,
                    rollDuration / 60.0f);

        ImGui::TreePop();
      }

      // ボス情報
      if (GetPlayingState() == PlayingState::Boss && boss_->GetIsActive()) {
        bossBattleController_->ImGui(boss_.get(), cameraController_.get(),
                                     GetPlayingState() == PlayingState::Boss,
                                     cameraController_->IsTransitioning());
      }

      // ステージ情報
      if (ImGui::TreeNode("ステージ情報")) {
        ImGui::Text("スクロール速度: %.3f", stageSettings_->GetScrollSpeed());
        ImGui::Text("基本スクロール速度: %.3f",
                    stageSettings_->GetBaseScrollSpeed());
        ImGui::Text("最高スクロール速度: %.3f",
                    stageSettings_->GetMaxScrollSpeed());
        ImGui::Text("レーン番号範囲: 最小=%d, 最大=%d",
                    stageSettings_->GetMinLaneIndex(),
                    stageSettings_->GetMaxLaneIndex());
        ImGui::Text("レーン幅: %.2f (実効幅: %.2f)",
                    stageSettings_->GetLaneWidth(),
                    stageSettings_->GetEffectiveLaneWidth());
        ImGui::Text("チャンク数: %d (後方: %d, 前方: %d)",
                    stageSettings_->GetChunkCount(),
                    stageSettings_->GetBackwardChunks(),
                    stageSettings_->GetForwardChunks());

        ImGui::Separator();
        float spawnZ = stageSettings_->GetSpawnObstacleZ();
        if (ImGui::SliderFloat("障害物スポーンZ距離", &spawnZ, 20.0f, 160.0f,
                               "%.1f m")) {
          stageSettings_->SetSpawnObstacleZ(spawnZ);
        }
        float curSpd = stageSettings_->GetScrollSpeed();
        float etaSec = curSpd > 0.0f ? (spawnZ / curSpd / 60.0f) : 0.0f;
        ImGui::Text("到達予測時間: 約 %.1f 秒 (@ 速度 %.3f)", etaSec, curSpd);
        float remSpawnDist =
            (std::max)(0.0f, stageSettings_->GetObstacleInterval() -
                                 stageSettings_->GetDistanceSinceLastSpawn());
        ImGui::Text("次回スポーンまで: %.1f m (%s)", remSpawnDist,
                    stageSettings_->GetIsSpawningPaused() ? "一時停止中"
                                                          : "進行中");

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.4f, 0.85f, 1.0f, 1.0f), "[風ポストエフェクト (高速疾走演出)]");
        ImGui::Checkbox("風ポストエフェクト有効", &windPostEffectEnabled_);
        ImGui::ProgressBar(windPostEffectRatio_, ImVec2(0.0f, 0.0f), "風の強度 (Ratio)");
        ImGui::SliderFloat("風の発生開始速度", &windStartSpeed_, 0.15f, 0.90f, "%.3f");
        ImGui::SliderFloat("風の最大到達速度", &windMaxSpeed_, 0.30f, 1.20f, "%.3f");
        ImGui::SliderFloat("集中線アニメ速度(最小)", &windAnimSpeedMin_, 0.5f, 3.0f, "%.2fx");
        ImGui::SliderFloat("集中線アニメ速度(最大)", &windAnimSpeedMax_, 1.0f, 5.0f, "%.2fx");
        ImGui::SliderFloat("風ラインの密度", &windLineDensity_, 0.2f, 3.0f, "%.2f");
        ImGui::SliderFloat("ブラー・歪み強度", &windBlurDistortion_, 0.0f, 3.0f, "%.2f");

        ImGui::TreePop();
      }

      ImGui::Separator();

      // スコア表示
      scoreManager_->ImGui();

      // 動かない実績 (不動) デバッグ
      if (ImGui::TreeNode("動かない実績 (不動) デバッグ")) {
        bool isMoving = false;
        if (player_) {
          isMoving = player_->GetIsJumping() || player_->GetIsRolling() ||
                     player_->IsChangingLane();
        }
        if (isMoving) {
          ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f),
                             "状態: 移動・アクション中 (時間リセット)");
        } else {
          ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.4f, 1.0f),
                             "状態: 留まり中 (静止時間カウント中)");
        }

        ImGui::Text("動かない時間 (未操作): %.2f 秒", unMovedTime_);
        float progress3s = (std::min)(unMovedTime_ / 3.0f, 1.0f);
        char overlay3s[64];
        snprintf(overlay3s, sizeof(overlay3s),
                 "目標3秒: %.2f / 3.00 秒 (%.0f%%)", unMovedTime_,
                 progress3s * 100.0f);
        ImGui::ProgressBar(progress3s, ImVec2(280.0f, 0.0f), overlay3s);

        float progress5s = (std::min)(unMovedTime_ / 5.0f, 1.0f);
        char overlay5s[64];
        snprintf(overlay5s, sizeof(overlay5s),
                 "目標5秒: %.2f / 5.00 秒 (%.0f%%)", unMovedTime_,
                 progress5s * 100.0f);
        ImGui::ProgressBar(progress5s, ImVec2(280.0f, 0.0f), overlay5s);

        ImGui::SliderFloat("動かない時間を調整", &unMovedTime_, 0.0f, 10.0f,
                           "%.2f 秒");
        struct UnMovedPreset {
          const char *label;
          float seconds;
        };
        static constexpr UnMovedPreset kUnMovedPresets[] = {
            {"3秒にする (即時達成テスト)", 3.0f},
            {"5秒にする", 5.0f},
            {"リセット (0秒)", 0.0f},
        };
        for (size_t i = 0; i < std::size(kUnMovedPresets); ++i) {
          if (i > 0) {
            ImGui::SameLine();
          }
          if (ImGui::Button(kUnMovedPresets[i].label)) {
            unMovedTime_ = kUnMovedPresets[i].seconds;
          }
        }
        ImGui::TreePop();
      }

      // 実績システム表示
      if (achievementManager_) {
        AchievementContext debugAchCtx;
        debugAchCtx.distance = scoreManager_->GetCurrentDistance();
        debugAchCtx.score = scoreManager_->GetCurrentScore();
        debugAchCtx.bonusEnemyHitCount = scoreManager_->GetBonusEnemyHitCount();
        debugAchCtx.playTime = playTime_;
        debugAchCtx.isBossBattle = (GetPlayingState() == PlayingState::Boss);
        debugAchCtx.isBossDefeated =
            (boss_ && boss_->GetState() == BossState::Defeat);
        debugAchCtx.isOneLaneMode = IsOneLaneMode();
        debugAchCtx.jumpCount = jumpCount_;
        debugAchCtx.rollCount = rollCount_;
        debugAchCtx.laneChangeCount = laneChangeCount_;
        debugAchCtx.unMovedTime = unMovedTime_;
        debugAchCtx.barrierBlockCount = barrierBlockCount_;
        debugAchCtx.clearBombCount = clearBombCount_;
        debugAchCtx.itemGetCount = itemGetCount_;
        debugAchCtx.oneLaneClearCount = oneLaneClearCount_;
        debugAchCtx.bossReflectCount =
            bossBattleController_->GetTotalReflectCount();
        debugAchCtx.isFirstPerson = cameraController_->IsFirstPerson();
        debugAchCtx.isDistanceFirstPlace =
            scoreManager_->IsDistanceFirstPlace();

        achievementManager_->ImGui(debugAchCtx, scoreManager_.get());
      }

      ImGui::Separator();

      if (ImGui::Button("ゲームリセット", ImVec2(120, 0))) {
        ResetGame();
        ChangeGameState(GameState::Playing);
      }
      ImGui::SameLine();
      if (ImGui::Button("タイトルへ戻る", ImVec2(120, 0))) {
        ReturnToTitle();
      }
    }

    // フォント設定
    if (draw_ && ImGui::CollapsingHeader("フォント / テキスト設定")) {
      float boldness = draw_->GetTextBaseBoldness();
      if (ImGui::SliderFloat("フォントの太さ", &boldness, -0.05f, 0.20f,
                             "%.3f")) {
        draw_->SetTextBaseBoldness(boldness);
      }
      ImGui::TextDisabled("デフォルト値: 0.070 (太字)");
    }

    // ステージ・アイテム設定
    stageSettings_->ImGui();

    // ライティング・ライト設定
    if (ImGui::CollapsingHeader("ライティング / ライト設定 (Lighting & Lights)",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::TextColored(ImVec4(0.4f, 0.85f, 1.0f, 1.0f),
                         "[ オブジェクト別ライティング ON / OFF ]");
      bool obsLight = stageSettings_->GetObstacleLighting();
      if (ImGui::Checkbox("障害物・アイテム (Obstacles)", &obsLight)) {
        stageSettings_->SetObstacleLighting(obsLight);
      }
      ImGui::SameLine();
      bool obsReflect = stageSettings_->GetObstacleEnvironmentReflection();
      if (ImGui::Checkbox("障害物鏡面反射 (Obstacle Reflection)", &obsReflect)) {
        stageSettings_->SetObstacleEnvironmentReflection(obsReflect);
      }
      if (obsReflect) {
        float coeff = stageSettings_->GetObstacleEnvironmentCoefficient();
        if (ImGui::SliderFloat("障害物鏡面反射率##ObsReflectCoeff", &coeff, 0.0f, 1.0f, "%.2f")) {
          stageSettings_->SetObstacleEnvironmentCoefficient(coeff);
        }
      }
      ImGui::SameLine();
      bool driftLight = stageSettings_->GetDriftIceLighting();
      if (ImGui::Checkbox("流氷・アザラシ (Drift Ice)", &driftLight)) {
        stageSettings_->SetDriftIceLighting(driftLight);
      }
      ImGui::SameLine();
      bool roadLight = stageSettings_->GetRoadLighting();
      if (ImGui::Checkbox("地面・道路 (Road)", &roadLight)) {
        stageSettings_->SetRoadLighting(roadLight);
      }
      ImGui::SameLine();
      bool waterLight = stageSettings_->GetWaterLighting();
      if (ImGui::Checkbox("海面 (Water)", &waterLight)) {
        stageSettings_->SetWaterLighting(waterLight);
      }

      bool playerLight = player_ ? player_->GetLighting() : true;
      if (ImGui::Checkbox("プレイヤー・雪玉 (Player)", &playerLight)) {
        if (player_)
          player_->SetLighting(playerLight);
      }
      ImGui::SameLine();
      bool bossLight = boss_ ? boss_->GetLighting() : true;
      if (ImGui::Checkbox("ボス (Boss)", &bossLight)) {
        if (boss_)
          boss_->SetLighting(bossLight);
      }
      ImGui::SameLine();
      if (ImGui::SmallButton("すべてON (F4)")) {
        SetAllLighting(true);
      }
      ImGui::SameLine();
      if (ImGui::SmallButton("すべてOFF (F4)")) {
        SetAllLighting(false);
      }

      ImGui::Separator();
      ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f),
                         "[ 太陽の軌道・日周運動設定 (Sun Cycle) ]");
      ImGui::Checkbox("太陽のようにライトを動かす##DetailSun",
                      &isSunOrbitEnabled_);
      ImGui::SameLine();
      if (ImGui::Checkbox("朝・昼・夕・夜の色変化を有効化##DetailSun",
                          &isSunColorTransitionEnabled_)) {
        UpdateSunLight(0.0f);
      }
      ImGui::SliderFloat("1周の周期 (秒)##DetailSun", &sunCycleDuration_, 4.0f,
                         180.0f, "%.1f 秒");
      if (ImGui::SliderFloat("軌道半径##DetailSun", &sunOrbitRadius_, 10.0f,
                             80.0f, "%.1f m")) {
        UpdateSunLight(0.0f);
      }
      if (ImGui::SliderFloat("南中最大高度Y##DetailSun", &sunMaxElevation_,
                             10.0f, 60.0f, "%.1f m")) {
        UpdateSunLight(0.0f);
      }
      if (ImGui::SliderFloat("最低高度Y##DetailSun", &sunMinElevation_, 2.0f,
                             25.0f, "%.1f m")) {
        UpdateSunLight(0.0f);
      }
      if (ImGui::TreeNodeEx("【昼】白で明るく", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::SliderFloat("メイン光強度##Day", &dayMainIntensity_, 0.0f, 2.0f, "%.2f")) UpdateSunLight(0.0f);
        if (ImGui::SliderFloat("補助光強度##Day", &daySubIntensity_, 0.0f, 1.0f, "%.2f")) UpdateSunLight(0.0f);
        if (ImGui::ColorEdit4("太陽光色##Day", &dayMainColor_.x)) UpdateSunLight(0.0f);
        if (ImGui::ColorEdit4("空色##Day", &daySkyColor_.x)) UpdateSunLight(0.0f);
        if (ImGui::ColorEdit4("補助光色##Day", &daySubColor_.x)) UpdateSunLight(0.0f);
        ImGui::TreePop();
      }
      if (ImGui::TreeNodeEx("【夕】赤色で薄暗く", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::SliderFloat("メイン光強度##Sunset", &sunsetMainIntensity_, 0.0f, 2.0f, "%.2f")) UpdateSunLight(0.0f);
        if (ImGui::SliderFloat("補助光強度##Sunset", &sunsetSubIntensity_, 0.0f, 1.0f, "%.2f")) UpdateSunLight(0.0f);
        if (ImGui::ColorEdit4("太陽光色##Sunset", &sunsetMainColor_.x)) UpdateSunLight(0.0f);
        if (ImGui::ColorEdit4("空色##Sunset", &sunsetSkyColor_.x)) UpdateSunLight(0.0f);
        if (ImGui::ColorEdit4("補助光色##Sunset", &sunsetSubColor_.x)) UpdateSunLight(0.0f);
        ImGui::TreePop();
      }
      if (ImGui::TreeNodeEx("【夜】くらくして", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::SliderFloat("夜の明るさ倍率##Night", &nightIntensityScale_, 0.0f, 2.0f, "%.2f")) UpdateSunLight(0.0f);
        if (ImGui::SliderFloat("月光強度##Night", &nightMainIntensity_, 0.0f, 1.0f, "%.2f")) UpdateSunLight(0.0f);
        if (ImGui::SliderFloat("補助光強度##Night", &nightSubIntensity_, 0.0f, 1.0f, "%.2f")) UpdateSunLight(0.0f);
        if (ImGui::SliderFloat("空の明るさ##Night", &nightSkyBrightness_, 0.0f, 1.0f, "%.2f")) UpdateSunLight(0.0f);
        if (ImGui::ColorEdit4("月光色##Night", &nightMainColor_.x)) UpdateSunLight(0.0f);
        if (ImGui::ColorEdit4("補助光色##Night", &nightSubColor_.x)) UpdateSunLight(0.0f);
        ImGui::TreePop();
      }
      if (ImGui::TreeNodeEx("【朝】赤色で薄暗く", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::SliderFloat("メイン光強度##Sunrise", &sunriseMainIntensity_, 0.0f, 2.0f, "%.2f")) UpdateSunLight(0.0f);
        if (ImGui::SliderFloat("補助光強度##Sunrise", &sunriseSubIntensity_, 0.0f, 1.0f, "%.2f")) UpdateSunLight(0.0f);
        if (ImGui::ColorEdit4("太陽光色##Sunrise", &sunriseMainColor_.x)) UpdateSunLight(0.0f);
        if (ImGui::ColorEdit4("空色##Sunrise", &sunriseSkyColor_.x)) UpdateSunLight(0.0f);
        if (ImGui::ColorEdit4("補助光色##Sunrise", &sunriseSubColor_.x)) UpdateSunLight(0.0f);
        ImGui::TreePop();
      }

      ImGui::Separator();
      ImGui::TextColored(ImVec4(1.0f, 0.9f, 0.4f, 1.0f),
                         "[ シーンライト配置・調整 ]");
      if (ImGui::Button("ライトを初期の最適な配置にリセット")) {
        SetupDefaultLights();
      }

      auto drawDirLightGui =
          [](const char *label,
             const std::shared_ptr<DirectionalLight> &light) {
            if (!light)
              return;
            ImGui::PushID(label);
            if (ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_DefaultOpen)) {
              bool active = light->GetIsActive();
              if (ImGui::Checkbox("有効 (Active)", &active)) {
                light->SetIsActive(active);
              }
              Vector4 col = light->GetColor();
              if (ImGui::ColorEdit4("ライト色 (Color)", &col.x)) {
                light->SetColor(col);
              }
              float intensity = light->GetIntensity();
              if (ImGui::SliderFloat("強度 (Intensity)", &intensity, 0.0f, 3.0f,
                                     "%.2f")) {
                light->SetIntensity(intensity);
              }
              Transform t = light->GetTransform();
              if (ImGui::DragFloat3("角度 (Rotate)", &t.rotate.x, 0.02f, -3.14f,
                                    3.14f)) {
                light->SetTransform(t);
              }
              if (ImGui::DragFloat3("ギズモ位置 (Translate)", &t.translate.x,
                                    0.5f, -100.0f, 100.0f)) {
                light->SetTransform(t);
              }
              ImGui::TreePop();
            }
            ImGui::PopID();
          };

      auto drawPointLightGui = [](const char *label,
                                  const std::shared_ptr<PointLight> &light) {
        if (!light)
          return;
        ImGui::PushID(label);
        if (ImGui::TreeNode(label)) {
          bool active = light->GetIsActive();
          if (ImGui::Checkbox("有効 (Active)", &active)) {
            light->SetIsActive(active);
          }
          Vector4 col = light->GetColor();
          if (ImGui::ColorEdit4("ライト色 (Color)", &col.x)) {
            light->SetColor(col);
          }
          float intensity = light->GetIntensity();
          if (ImGui::SliderFloat("強度 (Intensity)", &intensity, 0.0f, 3.0f,
                                 "%.2f")) {
            light->SetIntensity(intensity);
          }
          Transform t = light->GetTransform();
          if (ImGui::DragFloat3("位置 (Position)", &t.translate.x, 0.5f,
                                -100.0f, 150.0f)) {
            light->SetTransform(t);
          }
          float radius = light->GetRadius();
          if (ImGui::SliderFloat("半径 (Radius)", &radius, 1.0f, 120.0f,
                                 "%.1f m")) {
            light->SetRadius(radius);
          }
          float decay = light->GetDecay();
          if (ImGui::SliderFloat("減衰 (Decay)", &decay, 0.1f, 5.0f, "%.2f")) {
            light->SetDecay(decay);
          }
          ImGui::TreePop();
        }
        ImGui::PopID();
      };

      drawDirLightGui("メイン太陽光 (Main Directional Light)", mainDirLight_);
      drawDirLightGui("スカイ補助光・氷河反射光 (Sub Sky Fill Light)",
                      subDirLight_);
      drawPointLightGui("コース前方アクセントライト (Course Point Light)",
                        coursePointLight_);
      drawPointLightGui("プレイヤー＆ボス照明ライト (Boss/Player Point Light)",
                        bossPointLight_);
    }

    // アイテム効果のデバッグ
    if (ImGui::CollapsingHeader("アイテムデバッグ / エフェクト",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
      bool hasBarrier = player_->GetHasBarrier();
      ImGui::Text("プレイヤーバリア状態: %s",
                  hasBarrier ? "有効 (ON)" : "無効 (OFF)");

      if (ImGui::Button("バリア付与")) {
        player_->SetHasBarrier(true);
        effectManager_->EmitBarrier(player_->GetTransform().translate);
      }
      ImGui::SameLine();
      if (ImGui::Button("バリア破壊/解除")) {
        player_->SetHasBarrier(false);
        effectManager_->BreakBarrier(player_->GetTransform().translate);
      }

      ImGui::Separator();
      if (ImGui::Button("全障害物吹き飛ばし")) {
        if (cameraController_) {
          cameraController_->ShakeImpact();
        }
        for (int j = 0; j < stageSettings_->GetMaxObstacles(); j++) {
          Obstacle *obs = stageSettings_->GetObstacle(j);
          if (obs && obs->GetIsActive() && obs->IsRegularObstacle()) {
            obs->OnBlowAway();
          }
        }
      }

      if (ImGui::Button("視点切り替えアイテム発動 (1レーン)")) {
        ChangePlayingState(PlayingState::OneLane, true);
      }
      ImGui::SameLine();
      if (ImGui::Button("ボス戦アイテム発動 (ボス戦へ)")) {
        for (int j = 0; j < stageSettings_->GetMaxObstacles(); j++) {
          Obstacle *obs = stageSettings_->GetObstacle(j);
          if (obs && obs->GetIsActive() && obs->IsRegularObstacle()) {
            obs->OnBlowAway();
          }
        }
        ChangePlayingState(PlayingState::Boss, true);
      }

      ImGui::Separator();
      ImGui::Text("前方にアイテムをテスト生成:");
      auto spawnItemAhead = [this](Obstacle::Type itemType) {
        for (int j = 0; j < stageSettings_->GetMaxObstacles(); j++) {
          Obstacle *obs = stageSettings_->GetObstacle(j);
          if (obs && !obs->GetIsActive()) {
            obs->SetType(itemType);
            obs->Spawn(player_->GetTransform().translate.x, 2.5f,
                       player_->GetTransform().translate.z + 20.0f);
            break;
          }
        }
      };
      struct ItemSpawnButton {
        const char *label;
        Obstacle::Type type;
      };
      static constexpr ItemSpawnButton kItemSpawnButtons[] = {
          {"バリア生成", Obstacle::Type::BarrierItem},
          {"王冠(ボス)生成", Obstacle::Type::BossItem},
          {"ボム生成", Obstacle::Type::ClearItem},
          {"1レーン生成", Obstacle::Type::CameraItem},
      };
      for (size_t i = 0; i < std::size(kItemSpawnButtons); ++i) {
        if (i > 0) {
          ImGui::SameLine();
        }
        if (ImGui::Button(kItemSpawnButtons[i].label)) {
          spawnItemAhead(kItemSpawnButtons[i].type);
        }
      }

      ImGui::Separator();
      ImGui::Text("エフェクトトリガー:");
      if (ImGui::Button("土煙エフェクト発生")) {
        effectManager_->EmitDust(player_->GetTransform().translate);
      }
      ImGui::SameLine();
      if (ImGui::Button("クラッシュ演出発動")) {
        ChangeGameState(GameState::PlayerHit);
        crashEffect_->Trigger();
        SoundManager::GetInstance()->PlaySE(SoundManager::SE::Crash);
        player_->OnHit(false);
      }

      crashEffect_->ImGui();
    }

    effectManager_->ImGui();

    ImGui::Separator();
    if (ImGui::Button("画面遷移演出テスト (氷結トランジション)",
                      ImVec2(-1, 32))) {
      FreezeTransition::GetInstance()->Start();
    }
  }
  ImGui::End();

  Matrix4x4 projection = MakePerspectiveFovMatrix(
      Camera::kDefaultFovY, Camera::kDefaultAspectRatio,
      Camera::kDefaultNearClip, Camera::kDefaultFarClip);
  editorUI_->Draw(gameObjectManager_.get(), cameraController_->GetViewMatrix(),
                  projection);

#ifdef _USE_IMGUI
  EditorManager::SetSceneOverlayCallback([this]() {
    Matrix4x4 proj = MakePerspectiveFovMatrix(
        Camera::kDefaultFovY, Camera::kDefaultAspectRatio,
        Camera::kDefaultNearClip, Camera::kDefaultFarClip);
    editorUI_->DrawGizmoInScene(cameraController_->GetViewMatrix(), proj);
  });
#endif

#endif
}

bool GameScene::SaveSettingsToJson(const std::string &fileName) {
  // --- JSONファイルへのシーン設定の書き出し ---
  try {
    std::filesystem::path dir = "Resources/Json/GameScene";
    if (!std::filesystem::exists(dir)) {
      std::filesystem::create_directories(dir);
    }

    std::string actualFileName = fileName;
    if (actualFileName.empty()) {
      actualFileName = "GameSceneSettings";
    }
    if (actualFileName.find(".json") == std::string::npos) {
      actualFileName += ".json";
    }
    std::string filePath = (dir / actualFileName).string();

    nlohmann::json root;

    // 1. サウンド設定
    auto *gsm = GameSceneManager::GetInstance();
    root["sound"]["masterVolume"] = gsm->GetMasterVolume();
    root["sound"]["bgmVolume"] = gsm->GetBGMVolume();
    root["sound"]["seVolume"] = gsm->GetSEVolume();

    // 2. カメラ設定
    const Transform &camT = cameraController_->GetTransform();
    root["camera"]["transform"]["translate"] = {
        camT.translate.x, camT.translate.y, camT.translate.z};
    root["camera"]["transform"]["rotate"] = {camT.rotate.x, camT.rotate.y,
                                             camT.rotate.z};
    root["camera"]["transform"]["scale"] = {camT.scale.x, camT.scale.y,
                                            camT.scale.z};
    root["camera"]["isFollowPlayer"] = cameraController_->IsFollowPlayer();
    root["camera"]["followSmoothSpeed"] =
        cameraController_->GetFollowSmoothSpeed();
    root["camera"]["followWeightX"] = cameraController_->GetFollowWeightX();
    root["camera"]["followWeightY"] = cameraController_->GetFollowWeightY();
    root["camera"]["bankRollMultiplier"] =
        cameraController_->GetBankRollMultiplier();
    root["camera"]["transitionDuration"] =
        cameraController_->GetTransitionDuration();
    root["camera"]["transitionArcHeight"] =
        cameraController_->GetTransitionArcHeight();
    const Vector3 &fpOff = cameraController_->GetFirstPersonOffset();
    root["camera"]["firstPersonOffset"] = {fpOff.x, fpOff.y, fpOff.z};

    // 3. タイトル設定
    root["title"]["isTitleOrbitCamera"] = titleDirector_->GetTitleOrbitCamera();
    root["title"]["titleCameraSpeed"] = titleDirector_->GetTitleCameraSpeed();
    root["title"]["titleCameraRadius"] = titleDirector_->GetTitleCameraRadius();
    root["title"]["titleCameraHeight"] = titleDirector_->GetTitleCameraHeight();
    root["title"]["titleTargetOffsetY"] =
        titleDirector_->GetTitleTargetOffsetY();
    root["title"]["titlePrepDuration"] = titleDirector_->GetTitlePrepDuration();
    root["title"]["restartPrepDuration"] =
        titleDirector_->GetRestartPrepDuration();
    root["title"]["countdownStepDuration"] =
        titleDirector_->GetCountdownStepDuration();
    root["title"]["goDuration"] = titleDirector_->GetGoDuration();

    // 4. プレイヤー設定
    root["player"]["jumpPower"] = player_->GetJumpPower();
    root["player"]["gravity"] = player_->GetGravity();
    root["player"]["laneChangeSpeed"] = player_->GetLaneChangeSpeed();
    root["player"]["rollDuration"] = player_->GetRollDuration();
    root["player"]["baseHeight"] = player_->GetBaseHeight();
    root["player"]["rollTransitionDuration"] =
        player_->GetRollTransitionDuration();
    root["player"]["walkTransitionDuration"] =
        player_->GetWalkTransitionDuration();
    root["player"]["laneChangeRecovery"] = player_->GetLaneChangeRecovery();
    root["player"]["jumpRecovery"] = player_->GetJumpRecovery();
    root["player"]["rollRecovery"] = player_->GetRollRecovery();
    root["player"]["inputBufferFrames"] = player_->GetInputBufferFrames();
    root["player"]["lighting"] = player_->GetLighting();

    // 5. ステージ設定
    root["stage"]["laneCount"] = stageSettings_->GetTargetLaneCount();
    root["stage"]["laneWidth"] = stageSettings_->GetLaneWidth();
    root["stage"]["oneLaneWidthMultiplier"] =
        stageSettings_->GetOneLaneWidthMultiplier();
    root["stage"]["baseScrollSpeed"] = stageSettings_->GetBaseScrollSpeed();
    root["stage"]["maxScrollSpeed"] = stageSettings_->GetMaxScrollSpeed();
    root["stage"]["scrollAcceleration"] =
        stageSettings_->GetScrollAcceleration();
    root["stage"]["minObstacleDistance"] =
        stageSettings_->GetMinObstacleDistance();
    root["stage"]["maxObstacleDistance"] =
        stageSettings_->GetMaxObstacleDistance();
    root["stage"]["oneLaneObstacleIntervalMultiplier"] =
        stageSettings_->GetOneLaneObstacleIntervalMultiplier();
    root["stage"]["oneLaneTotalWaves"] =
        stageSettings_->GetOneLaneTotalWaves();
    root["stage"]["baseActionFrames"] = stageSettings_->GetBaseActionFrames();
    root["stage"]["minGraceFrames"] = stageSettings_->GetMinGraceFrames();
    root["stage"]["maxGraceFrames"] = stageSettings_->GetMaxGraceFrames();
    root["stage"]["noSpawnChance"] = stageSettings_->GetNoSpawnChance();
    root["stage"]["spawnObstacleZ"] = stageSettings_->GetSpawnObstacleZ();

    Vector4 roadCol = stageSettings_->GetRoadColor();
    root["stage"]["roadColor"] = {roadCol.x, roadCol.y, roadCol.z, roadCol.w};
    root["stage"]["roadLighting"] = stageSettings_->GetRoadLighting();
    root["stage"]["obstacleLighting"] = stageSettings_->GetObstacleLighting();
    root["stage"]["obstacleEnvironmentReflection"] =
        stageSettings_->GetObstacleEnvironmentReflection();
    root["stage"]["obstacleEnvironmentCoefficient"] =
        stageSettings_->GetObstacleEnvironmentCoefficient();
    root["stage"]["showActionGuideLines"] = showActionGuideLines_;

    root["stage"]["driftIce"]["enabled"] = stageSettings_->GetDriftIceEnabled();
    Vector4 iceCol = stageSettings_->GetDriftIceColor();
    root["stage"]["driftIce"]["color"] = {iceCol.x, iceCol.y, iceCol.z,
                                          iceCol.w};
    root["stage"]["driftIce"]["bobbingScale"] =
        stageSettings_->GetDriftIceBobbingScale();
    root["stage"]["driftIce"]["bobbingSpeedScale"] =
        stageSettings_->GetDriftIceBobbingSpeedScale();
    root["stage"]["driftIce"]["sizeScale"] =
        stageSettings_->GetDriftIceSizeScale();
    root["stage"]["driftIce"]["thicknessScale"] =
        stageSettings_->GetDriftIceThicknessScale();
    root["stage"]["driftIce"]["heightOffset"] =
        stageSettings_->GetDriftIceHeightOffset();
    root["stage"]["driftIce"]["distanceOffset"] =
        stageSettings_->GetDriftIceDistanceOffset();
    root["stage"]["driftIce"]["lighting"] =
        stageSettings_->GetDriftIceLighting();
    root["stage"]["driftIce"]["babySealSpinSpeed"] =
        stageSettings_->GetBabySealSpinSpeed();

    root["stage"]["water"]["forwardExtension"] =
        stageSettings_->GetWaterForwardExtension();
    root["stage"]["water"]["backwardExtension"] =
        stageSettings_->GetWaterBackwardExtension();
    root["stage"]["water"]["widthScale"] = stageSettings_->GetWaterWidthScale();

    root["stage"]["items"]["spawnChance"] =
        stageSettings_->GetItemSpawnChance();
    for (const auto &entry : kItemCooldownEntries) {
      root["stage"]["items"]["cooldowns"][entry.jsonKey] =
          stageSettings_->GetItemCoolDownDuration(entry.type);
    }

    // 6. ボス設定
    root["boss"]["attackSpawnZ"] = bossBattleController_->GetAttackSpawnZ();
    root["boss"]["attackDropHeight"] =
        bossBattleController_->GetAttackDropHeight();
    root["boss"]["attackFallDuration"] =
        bossBattleController_->GetAttackFallDuration();
    root["boss"]["attackReflectMinZ"] =
        bossBattleController_->GetAttackReflectMinZ();
    root["boss"]["reflectArcHeight"] =
        bossBattleController_->GetReflectArcHeight();
    root["boss"]["reflectDuration"] =
        bossBattleController_->GetReflectDuration();
    const Vector3 &bossCamTr = bossBattleController_->GetBossCameraTranslate();
    root["boss"]["cameraTranslate"] = {bossCamTr.x, bossCamTr.y, bossCamTr.z};
    const Vector3 &bossCamRot = bossBattleController_->GetBossCameraRotate();
    root["boss"]["cameraRotate"] = {bossCamRot.x, bossCamRot.y, bossCamRot.z};
    root["boss"]["lighting"] = boss_->GetLighting();

    // 6.5 ライト設定
    root["lights"]["sunOrbit"]["enabled"] = isSunOrbitEnabled_;
    root["lights"]["sunOrbit"]["colorTransition"] =
        isSunColorTransitionEnabled_;
    root["lights"]["sunOrbit"]["cycleDuration"] = sunCycleDuration_;
    root["lights"]["sunOrbit"]["angle"] = sunAngle_;
    root["lights"]["sunOrbit"]["radius"] = sunOrbitRadius_;
    root["lights"]["sunOrbit"]["maxElevation"] = sunMaxElevation_;
    root["lights"]["sunOrbit"]["minElevation"] = sunMinElevation_;
    root["lights"]["sunOrbit"]["offsetZ"] = sunOrbitOffsetZ_;

    // 時間帯別ライティングキーフレーム
    root["lights"]["timeOfDay"]["day"]["mainColor"] = {
        dayMainColor_.x, dayMainColor_.y, dayMainColor_.z, dayMainColor_.w};
    root["lights"]["timeOfDay"]["day"]["subColor"] = {
        daySubColor_.x, daySubColor_.y, daySubColor_.z, daySubColor_.w};
    root["lights"]["timeOfDay"]["day"]["skyColor"] = {
        daySkyColor_.x, daySkyColor_.y, daySkyColor_.z, daySkyColor_.w};
    root["lights"]["timeOfDay"]["day"]["mainIntensity"] = dayMainIntensity_;
    root["lights"]["timeOfDay"]["day"]["subIntensity"] = daySubIntensity_;

    root["lights"]["timeOfDay"]["sunset"]["mainColor"] = {
        sunsetMainColor_.x, sunsetMainColor_.y, sunsetMainColor_.z,
        sunsetMainColor_.w};
    root["lights"]["timeOfDay"]["sunset"]["subColor"] = {
        sunsetSubColor_.x, sunsetSubColor_.y, sunsetSubColor_.z,
        sunsetSubColor_.w};
    root["lights"]["timeOfDay"]["sunset"]["skyColor"] = {
        sunsetSkyColor_.x, sunsetSkyColor_.y, sunsetSkyColor_.z,
        sunsetSkyColor_.w};
    root["lights"]["timeOfDay"]["sunset"]["mainIntensity"] =
        sunsetMainIntensity_;
    root["lights"]["timeOfDay"]["sunset"]["subIntensity"] = sunsetSubIntensity_;

    root["lights"]["timeOfDay"]["night"]["mainColor"] = {
        nightMainColor_.x, nightMainColor_.y, nightMainColor_.z,
        nightMainColor_.w};
    root["lights"]["timeOfDay"]["night"]["subColor"] = {
        nightSubColor_.x, nightSubColor_.y, nightSubColor_.z, nightSubColor_.w};
    root["lights"]["timeOfDay"]["night"]["mainIntensity"] = nightMainIntensity_;
    root["lights"]["timeOfDay"]["night"]["subIntensity"] = nightSubIntensity_;
    root["lights"]["timeOfDay"]["night"]["skyBrightness"] = nightSkyBrightness_;
    root["lights"]["timeOfDay"]["night"]["intensityScale"] =
        nightIntensityScale_;

    root["lights"]["timeOfDay"]["sunrise"]["mainColor"] = {
        sunriseMainColor_.x, sunriseMainColor_.y, sunriseMainColor_.z,
        sunriseMainColor_.w};
    root["lights"]["timeOfDay"]["sunrise"]["subColor"] = {
        sunriseSubColor_.x, sunriseSubColor_.y, sunriseSubColor_.z,
        sunriseSubColor_.w};
    root["lights"]["timeOfDay"]["sunrise"]["skyColor"] = {
        sunriseSkyColor_.x, sunriseSkyColor_.y, sunriseSkyColor_.z,
        sunriseSkyColor_.w};
    root["lights"]["timeOfDay"]["sunrise"]["mainIntensity"] =
        sunriseMainIntensity_;
    root["lights"]["timeOfDay"]["sunrise"]["subIntensity"] =
        sunriseSubIntensity_;
    if (mainDirLight_) {
      const Transform &lt = mainDirLight_->GetTransform();
      const Vector4 &lc = mainDirLight_->GetColor();
      root["lights"]["mainDir"]["active"] = mainDirLight_->GetIsActive();
      root["lights"]["mainDir"]["color"] = {lc.x, lc.y, lc.z, lc.w};
      root["lights"]["mainDir"]["intensity"] = mainDirLight_->GetIntensity();
      root["lights"]["mainDir"]["translate"] = {lt.translate.x, lt.translate.y,
                                                lt.translate.z};
      root["lights"]["mainDir"]["rotate"] = {lt.rotate.x, lt.rotate.y,
                                             lt.rotate.z};
    }
    if (subDirLight_) {
      const Transform &lt = subDirLight_->GetTransform();
      const Vector4 &lc = subDirLight_->GetColor();
      root["lights"]["subDir"]["active"] = subDirLight_->GetIsActive();
      root["lights"]["subDir"]["color"] = {lc.x, lc.y, lc.z, lc.w};
      root["lights"]["subDir"]["intensity"] = subDirLight_->GetIntensity();
      root["lights"]["subDir"]["translate"] = {lt.translate.x, lt.translate.y,
                                               lt.translate.z};
      root["lights"]["subDir"]["rotate"] = {lt.rotate.x, lt.rotate.y,
                                            lt.rotate.z};
    }
    if (coursePointLight_) {
      const Transform &lt = coursePointLight_->GetTransform();
      const Vector4 &lc = coursePointLight_->GetColor();
      root["lights"]["coursePoint"]["active"] =
          coursePointLight_->GetIsActive();
      root["lights"]["coursePoint"]["color"] = {lc.x, lc.y, lc.z, lc.w};
      root["lights"]["coursePoint"]["intensity"] =
          coursePointLight_->GetIntensity();
      root["lights"]["coursePoint"]["translate"] = {
          lt.translate.x, lt.translate.y, lt.translate.z};
      root["lights"]["coursePoint"]["radius"] = coursePointLight_->GetRadius();
      root["lights"]["coursePoint"]["decay"] = coursePointLight_->GetDecay();
    }
    if (bossPointLight_) {
      const Transform &lt = bossPointLight_->GetTransform();
      const Vector4 &lc = bossPointLight_->GetColor();
      root["lights"]["bossPoint"]["active"] = bossPointLight_->GetIsActive();
      root["lights"]["bossPoint"]["color"] = {lc.x, lc.y, lc.z, lc.w};
      root["lights"]["bossPoint"]["intensity"] =
          bossPointLight_->GetIntensity();
      root["lights"]["bossPoint"]["translate"] = {
          lt.translate.x, lt.translate.y, lt.translate.z};
      root["lights"]["bossPoint"]["radius"] = bossPointLight_->GetRadius();
      root["lights"]["bossPoint"]["decay"] = bossPointLight_->GetDecay();
    }

    // 7. クラッシュ演出設定
    const Vector2 &crashPos = crashEffect_->GetCrashPosition();
    root["crashEffect"]["position"] = {crashPos.x, crashPos.y};
    root["crashEffect"]["scaleDuration"] =
        crashEffect_->GetCrashScaleDuration();
    const Vector2 &crashBaseSize = crashEffect_->GetCrashBaseSize();
    root["crashEffect"]["baseSize"] = {crashBaseSize.x, crashBaseSize.y};

    // 8. バリア演出設定
    const Vector3 &barrOff = effectManager_->GetBarrierOffset();
    root["barrierEffect"]["offset"] = {barrOff.x, barrOff.y, barrOff.z};
    const Vector3 &barrScale = effectManager_->GetBarrierBaseScale();
    root["barrierEffect"]["baseScale"] = {barrScale.x, barrScale.y,
                                          barrScale.z};
    const Vector4 &barrCol = effectManager_->GetBarrierBaseColor();
    root["barrierEffect"]["baseColor"] = {barrCol.x, barrCol.y, barrCol.z,
                                          barrCol.w};
    const Vector4 &flashCol = effectManager_->GetBarrierFlashColor();
    root["barrierEffect"]["flashColor"] = {flashCol.x, flashCol.y, flashCol.z,
                                           flashCol.w};
    root["barrierEffect"]["radius"] = effectManager_->GetBarrierRadius();
    root["barrierEffect"]["pointyTopped"] =
        effectManager_->GetBarrierPointyTopped();
    root["barrierEffect"]["shape"] = effectManager_->GetBarrierShape();

    // 9. フォント設定
    if (draw_) {
      root["font"]["boldness"] = draw_->GetTextBaseBoldness();
    }

    // 9.5 風ポストエフェクト設定
    root["windEffect"]["enabled"] = windPostEffectEnabled_;
    root["windEffect"]["startSpeed"] = windStartSpeed_;
    root["windEffect"]["maxSpeed"] = windMaxSpeed_;
    root["windEffect"]["animSpeedMin"] = windAnimSpeedMin_;
    root["windEffect"]["animSpeedMax"] = windAnimSpeedMax_;
    root["windEffect"]["density"] = windLineDensity_;
    root["windEffect"]["blurDistortion"] = windBlurDistortion_;

    // 10. ゲームプレイ進行・スコア・タイミングガイド線設定
    root["gameplay"]["playBaseScrollSpeed"] = playBaseScrollSpeed_;
    root["gameplay"]["playScrollAcceleration"] = playScrollAcceleration_;
    root["gameplay"]["titleBaseScrollSpeed"] = titleBaseScrollSpeed_;
    root["gameplay"]["startItemSpawnChance"] = startItemSpawnChance_;
    root["gameplay"]["startObstacleClearDistance"] = startObstacleClearDistance_;
    root["gameplay"]["resultFreezeDuration"] = resultFreezeDuration_;
    root["gameplay"]["resultShatterDuration"] = resultShatterDuration_;
    root["gameplay"]["hitRumbleDuration"] = hitRumbleDuration_;
    root["gameplay"]["hitRumbleMotorSpeed"] = hitRumbleMotorSpeed_;
    if (scoreManager_) {
      root["gameplay"]["bonusScoreMultiplier"] =
          scoreManager_->GetBonusScoreMultiplier();
    }

    root["actionGuideLines"]["enabled"] = showActionGuideLines_;
    root["actionGuideLines"]["height"] = guideLineHeight_;
    root["actionGuideLines"]["jumpTimingDistance"] = jumpGuideTimingDistance_;
    root["actionGuideLines"]["rollTimingDistance"] = rollGuideTimingDistance_;
    root["actionGuideLines"]["jumpColor"] = {
        jumpGuideColor_.x, jumpGuideColor_.y, jumpGuideColor_.z,
        jumpGuideColor_.w};
    root["actionGuideLines"]["rollColor"] = {
        rollGuideColor_.x, rollGuideColor_.y, rollGuideColor_.z,
        rollGuideColor_.w};
    root["actionGuideLines"]["showPlayerTargetLine"] = showPlayerTargetLine_;
    root["actionGuideLines"]["playerTargetLineColor"] = {
        playerTargetLineColor_.x, playerTargetLineColor_.y,
        playerTargetLineColor_.z, playerTargetLineColor_.w};

    std::ofstream ofs(filePath);
    if (!ofs.is_open()) {
      settingsStatusMessage_ =
          "保存失敗: ファイルを開けませんでした (" + filePath + ")";
      settingsStatusTimer_ = 3.0f;
      return false;
    }

    ofs << root.dump(4);
    ofs.close();

    settingsStatusMessage_ = "JSON設定を保存しました: " + actualFileName;
    settingsStatusTimer_ = 3.0f;
    return true;
  } catch (const std::exception &e) {
    settingsStatusMessage_ = std::string("保存例外エラー: ") + e.what();
    settingsStatusTimer_ = 3.0f;
    return false;
  }
}

bool GameScene::LoadSettingsFromJson(const std::string &fileName) {
  // --- JSONファイルからのシーン設定の読み込みと各マネージャーへの反映 ---
  try {
    std::filesystem::path dir = "Resources/Json/GameScene";
    std::string actualFileName = fileName;
    if (actualFileName.empty()) {
      actualFileName = "GameSceneSettings";
    }
    if (actualFileName.find(".json") == std::string::npos) {
      actualFileName += ".json";
    }
    std::string filePath = (dir / actualFileName).string();

    std::ifstream ifs(filePath);
    if (!ifs.is_open()) {
      settingsStatusMessage_ =
          "読み込み失敗: ファイルが見つかりません (" + filePath + ")";
      settingsStatusTimer_ = 3.0f;
      return false;
    }

    nlohmann::json root;
    ifs >> root;
    ifs.close();

    // 1. サウンド設定
    if (root.contains("sound")) {
      const auto &s = root["sound"];
      auto *gsm = GameSceneManager::GetInstance();
      if (s.contains("masterVolume"))
        gsm->SetMasterVolume(s["masterVolume"].get<float>());
      if (s.contains("bgmVolume"))
        gsm->SetBGMVolume(s["bgmVolume"].get<float>());
      if (s.contains("seVolume"))
        gsm->SetSEVolume(s["seVolume"].get<float>());
    }

    // 2. カメラ設定
    if (root.contains("camera")) {
      const auto &c = root["camera"];
      if (c.contains("transform")) {
        Transform camT = cameraController_->GetTransform();
        if (c["transform"].contains("translate") &&
            c["transform"]["translate"].is_array() &&
            c["transform"]["translate"].size() >= 3) {
          camT.translate = {c["transform"]["translate"][0].get<float>(),
                            c["transform"]["translate"][1].get<float>(),
                            c["transform"]["translate"][2].get<float>()};
        }
        if (c["transform"].contains("rotate") &&
            c["transform"]["rotate"].is_array() &&
            c["transform"]["rotate"].size() >= 3) {
          camT.rotate = {c["transform"]["rotate"][0].get<float>(),
                         c["transform"]["rotate"][1].get<float>(),
                         c["transform"]["rotate"][2].get<float>()};
        }
        if (c["transform"].contains("scale") &&
            c["transform"]["scale"].is_array() &&
            c["transform"]["scale"].size() >= 3) {
          camT.scale = {c["transform"]["scale"][0].get<float>(),
                        c["transform"]["scale"][1].get<float>(),
                        c["transform"]["scale"][2].get<float>()};
        }
        cameraController_->SetTransform(camT);
        if (cameraController_->GetCamera())
          cameraController_->GetCamera()->SetTransform(camT);
        if (cameraController_->GetGameCamera())
          cameraController_->GetGameCamera()->SetTransform(camT);
      }
      if (c.contains("isFollowPlayer"))
        cameraController_->SetFollowPlayer(c["isFollowPlayer"].get<bool>());
      if (c.contains("followSmoothSpeed"))
        cameraController_->SetFollowSmoothSpeed(
            c["followSmoothSpeed"].get<float>());
      if (c.contains("followWeightX"))
        cameraController_->SetFollowWeightX(c["followWeightX"].get<float>());
      if (c.contains("followWeightY"))
        cameraController_->SetFollowWeightY(c["followWeightY"].get<float>());
      if (c.contains("bankRollMultiplier"))
        cameraController_->SetBankRollMultiplier(
            c["bankRollMultiplier"].get<float>());
      if (c.contains("transitionDuration"))
        cameraController_->SetTransitionDuration(
            c["transitionDuration"].get<float>());
      if (c.contains("transitionArcHeight"))
        cameraController_->SetTransitionArcHeight(
            c["transitionArcHeight"].get<float>());
      if (c.contains("firstPersonOffset") && c["firstPersonOffset"].is_array() &&
          c["firstPersonOffset"].size() >= 3) {
        cameraController_->SetFirstPersonOffset(
            {c["firstPersonOffset"][0].get<float>(),
             c["firstPersonOffset"][1].get<float>(),
             c["firstPersonOffset"][2].get<float>()});
      }
    }

    // 3. タイトル設定
    if (root.contains("title")) {
      const auto &t = root["title"];
      if (t.contains("isTitleOrbitCamera"))
        titleDirector_->SetTitleOrbitCamera(
            t["isTitleOrbitCamera"].get<bool>());
      if (t.contains("titleCameraSpeed"))
        titleDirector_->SetTitleCameraSpeed(t["titleCameraSpeed"].get<float>());
      if (t.contains("titleCameraRadius"))
        titleDirector_->SetTitleCameraRadius(
            t["titleCameraRadius"].get<float>());
      if (t.contains("titleCameraHeight"))
        titleDirector_->SetTitleCameraHeight(
            t["titleCameraHeight"].get<float>());
      if (t.contains("titleTargetOffsetY"))
        titleDirector_->SetTitleTargetOffsetY(
            t["titleTargetOffsetY"].get<float>());
      if (t.contains("titlePrepDuration"))
        titleDirector_->SetTitlePrepDuration(
            t["titlePrepDuration"].get<float>());
      if (t.contains("restartPrepDuration"))
        titleDirector_->SetRestartPrepDuration(
            t["restartPrepDuration"].get<float>());
      if (t.contains("countdownStepDuration"))
        titleDirector_->SetCountdownStepDuration(
            t["countdownStepDuration"].get<float>());
      if (t.contains("goDuration"))
        titleDirector_->SetGoDuration(t["goDuration"].get<float>());
    }

    // 4. プレイヤー設定
    if (root.contains("player")) {
      const auto &p = root["player"];
      if (p.contains("jumpPower"))
        player_->SetJumpPower(p["jumpPower"].get<float>());
      if (p.contains("gravity"))
        player_->SetGravity(p["gravity"].get<float>());
      if (p.contains("laneChangeSpeed"))
        player_->SetLaneChangeSpeed(p["laneChangeSpeed"].get<float>());
      if (p.contains("rollDuration"))
        player_->SetRollDuration(p["rollDuration"].get<float>());
      if (p.contains("baseHeight"))
        player_->SetBaseHeight(p["baseHeight"].get<float>());
      if (p.contains("rollTransitionDuration"))
        player_->SetRollTransitionDuration(
            p["rollTransitionDuration"].get<float>());
      if (p.contains("walkTransitionDuration"))
        player_->SetWalkTransitionDuration(
            p["walkTransitionDuration"].get<float>());
      if (p.contains("laneChangeRecovery"))
        player_->SetLaneChangeRecovery(p["laneChangeRecovery"].get<float>());
      if (p.contains("jumpRecovery"))
        player_->SetJumpRecovery(p["jumpRecovery"].get<float>());
      if (p.contains("rollRecovery"))
        player_->SetRollRecovery(p["rollRecovery"].get<float>());
      if (p.contains("inputBufferFrames"))
        player_->SetInputBufferFrames(p["inputBufferFrames"].get<float>());
      if (p.contains("lighting"))
        player_->SetLighting(p["lighting"].get<bool>());
    }

    // 5. ステージ設定
    if (root.contains("stage")) {
      const auto &st = root["stage"];
      if (st.contains("laneCount"))
        stageSettings_->SetLaneCount(st["laneCount"].get<int>());
      if (st.contains("laneWidth"))
        stageSettings_->SetLaneWidth(st["laneWidth"].get<float>());
      if (st.contains("oneLaneWidthMultiplier"))
        stageSettings_->SetOneLaneWidthMultiplier(
            st["oneLaneWidthMultiplier"].get<float>());
      if (st.contains("baseScrollSpeed"))
        stageSettings_->SetBaseScrollSpeed(st["baseScrollSpeed"].get<float>());
      if (st.contains("maxScrollSpeed"))
        stageSettings_->SetMaxScrollSpeed(st["maxScrollSpeed"].get<float>());
      if (st.contains("scrollAcceleration"))
        stageSettings_->SetScrollAcceleration(
            st["scrollAcceleration"].get<float>());
      if (st.contains("minObstacleDistance"))
        stageSettings_->SetMinObstacleDistance(
            st["minObstacleDistance"].get<float>());
      if (st.contains("maxObstacleDistance"))
        stageSettings_->SetMaxObstacleDistance(
            st["maxObstacleDistance"].get<float>());
      if (st.contains("oneLaneObstacleIntervalMultiplier"))
        stageSettings_->SetOneLaneObstacleIntervalMultiplier(
            st["oneLaneObstacleIntervalMultiplier"].get<float>());
      if (st.contains("oneLaneTotalWaves"))
        stageSettings_->SetOneLaneTotalWaves(
            st["oneLaneTotalWaves"].get<int>());
      if (st.contains("baseActionFrames"))
        stageSettings_->SetBaseActionFrames(
            st["baseActionFrames"].get<float>());
      if (st.contains("minGraceFrames"))
        stageSettings_->SetMinGraceFrames(st["minGraceFrames"].get<float>());
      if (st.contains("maxGraceFrames"))
        stageSettings_->SetMaxGraceFrames(st["maxGraceFrames"].get<float>());
      if (st.contains("noSpawnChance"))
        stageSettings_->SetNoSpawnChance(st["noSpawnChance"].get<float>());
      if (st.contains("spawnObstacleZ"))
        stageSettings_->SetSpawnObstacleZ(st["spawnObstacleZ"].get<float>());
      if (st.contains("roadColor") && st["roadColor"].is_array() &&
          st["roadColor"].size() >= 4) {
        stageSettings_->SetRoadColor(
            {st["roadColor"][0].get<float>(), st["roadColor"][1].get<float>(),
             st["roadColor"][2].get<float>(), st["roadColor"][3].get<float>()});
      }
      if (st.contains("roadLighting"))
        stageSettings_->SetRoadLighting(st["roadLighting"].get<bool>());
      if (st.contains("obstacleLighting"))
        stageSettings_->SetObstacleLighting(st["obstacleLighting"].get<bool>());
      if (st.contains("obstacleEnvironmentReflection"))
        stageSettings_->SetObstacleEnvironmentReflection(
            st["obstacleEnvironmentReflection"].get<bool>());
      if (st.contains("obstacleEnvironmentCoefficient"))
        stageSettings_->SetObstacleEnvironmentCoefficient(
            st["obstacleEnvironmentCoefficient"].get<float>());
      if (st.contains("showActionGuideLines"))
        showActionGuideLines_ = st["showActionGuideLines"].get<bool>();

      if (st.contains("driftIce")) {
        const auto &di = st["driftIce"];
        if (di.contains("enabled"))
          stageSettings_->SetDriftIceEnabled(di["enabled"].get<bool>());
        if (di.contains("color") && di["color"].is_array() &&
            di["color"].size() >= 4) {
          stageSettings_->SetDriftIceColor(
              {di["color"][0].get<float>(), di["color"][1].get<float>(),
               di["color"][2].get<float>(), di["color"][3].get<float>()});
        }
        if (di.contains("bobbingScale"))
          stageSettings_->SetDriftIceBobbingScale(
              di["bobbingScale"].get<float>());
        if (di.contains("bobbingSpeedScale"))
          stageSettings_->SetDriftIceBobbingSpeedScale(
              di["bobbingSpeedScale"].get<float>());
        if (di.contains("sizeScale"))
          stageSettings_->SetDriftIceSizeScale(di["sizeScale"].get<float>());
        if (di.contains("thicknessScale"))
          stageSettings_->SetDriftIceThicknessScale(
              di["thicknessScale"].get<float>());
        if (di.contains("heightOffset"))
          stageSettings_->SetDriftIceHeightOffset(
              di["heightOffset"].get<float>());
        if (di.contains("distanceOffset"))
          stageSettings_->SetDriftIceDistanceOffset(
              di["distanceOffset"].get<float>());
        if (di.contains("lighting"))
          stageSettings_->SetDriftIceLighting(di["lighting"].get<bool>());
        if (di.contains("babySealSpinSpeed"))
          stageSettings_->SetBabySealSpinSpeed(
              di["babySealSpinSpeed"].get<float>());
      }

      if (st.contains("water")) {
        const auto &w = st["water"];
        if (w.contains("forwardExtension"))
          stageSettings_->SetWaterForwardExtension(
              w["forwardExtension"].get<float>());
        if (w.contains("backwardExtension"))
          stageSettings_->SetWaterBackwardExtension(
              w["backwardExtension"].get<float>());
        if (w.contains("widthScale"))
          stageSettings_->SetWaterWidthScale(w["widthScale"].get<float>());
      }

      if (st.contains("items")) {
        const auto &it = st["items"];
        if (it.contains("spawnChance"))
          stageSettings_->SetItemSpawnChance(it["spawnChance"].get<float>());
        if (it.contains("cooldowns")) {
          const auto &cd = it["cooldowns"];
          for (const auto &entry : kItemCooldownEntries) {
            if (cd.contains(entry.jsonKey)) {
              stageSettings_->SetItemCoolDownDuration(
                  entry.type, cd[entry.jsonKey].get<float>());
            }
          }
        }
      }
    }

    // 6. ボス設定
    if (root.contains("boss")) {
      const auto &b = root["boss"];
      if (b.contains("attackSpawnZ"))
        bossBattleController_->SetAttackSpawnZ(b["attackSpawnZ"].get<float>());
      if (b.contains("attackDropHeight"))
        bossBattleController_->SetAttackDropHeight(
            b["attackDropHeight"].get<float>());
      if (b.contains("attackFallDuration"))
        bossBattleController_->SetAttackFallDuration(
            b["attackFallDuration"].get<float>());
      if (b.contains("attackReflectMinZ"))
        bossBattleController_->SetAttackReflectMinZ(
            b["attackReflectMinZ"].get<float>());
      if (b.contains("reflectArcHeight"))
        bossBattleController_->SetReflectArcHeight(
            b["reflectArcHeight"].get<float>());
      if (b.contains("reflectDuration"))
        bossBattleController_->SetReflectDuration(
            b["reflectDuration"].get<float>());
      if (b.contains("cameraTranslate") && b["cameraTranslate"].is_array() &&
          b["cameraTranslate"].size() >= 3) {
        bossBattleController_->SetBossCameraTranslate(
            {b["cameraTranslate"][0].get<float>(),
             b["cameraTranslate"][1].get<float>(),
             b["cameraTranslate"][2].get<float>()});
      }
      if (b.contains("cameraRotate") && b["cameraRotate"].is_array() &&
          b["cameraRotate"].size() >= 3) {
        bossBattleController_->SetBossCameraRotate(
            {b["cameraRotate"][0].get<float>(),
             b["cameraRotate"][1].get<float>(),
             b["cameraRotate"][2].get<float>()});
      }
      if (b.contains("lighting"))
        boss_->SetLighting(b["lighting"].get<bool>());
    }

    // 6.5 ライト設定
    if (root.contains("lights")) {
      const auto &l = root["lights"];
      auto loadDirLight = [](const nlohmann::json &jl,
                             const std::shared_ptr<DirectionalLight> &light) {
        if (!light)
          return;
        if (jl.contains("active"))
          light->SetIsActive(jl["active"].get<bool>());
        if (jl.contains("color") && jl["color"].is_array() &&
            jl["color"].size() >= 4) {
          light->SetColor(
              {jl["color"][0].get<float>(), jl["color"][1].get<float>(),
               jl["color"][2].get<float>(), jl["color"][3].get<float>()});
        }
        if (jl.contains("intensity"))
          light->SetIntensity(jl["intensity"].get<float>());
        Transform t = light->GetTransform();
        if (jl.contains("translate") && jl["translate"].is_array() &&
            jl["translate"].size() >= 3) {
          t.translate = {jl["translate"][0].get<float>(),
                         jl["translate"][1].get<float>(),
                         jl["translate"][2].get<float>()};
        }
        if (jl.contains("rotate") && jl["rotate"].is_array() &&
            jl["rotate"].size() >= 3) {
          t.rotate = {jl["rotate"][0].get<float>(),
                      jl["rotate"][1].get<float>(),
                      jl["rotate"][2].get<float>()};
        }
        light->SetTransform(t);
      };
      auto loadPointLight = [](const nlohmann::json &jl,
                               const std::shared_ptr<PointLight> &light) {
        if (!light)
          return;
        if (jl.contains("active"))
          light->SetIsActive(jl["active"].get<bool>());
        if (jl.contains("color") && jl["color"].is_array() &&
            jl["color"].size() >= 4) {
          light->SetColor(
              {jl["color"][0].get<float>(), jl["color"][1].get<float>(),
               jl["color"][2].get<float>(), jl["color"][3].get<float>()});
        }
        if (jl.contains("intensity"))
          light->SetIntensity(jl["intensity"].get<float>());
        Transform t = light->GetTransform();
        if (jl.contains("translate") && jl["translate"].is_array() &&
            jl["translate"].size() >= 3) {
          t.translate = {jl["translate"][0].get<float>(),
                         jl["translate"][1].get<float>(),
                         jl["translate"][2].get<float>()};
        }
        light->SetTransform(t);
        if (jl.contains("radius"))
          light->SetRadius(jl["radius"].get<float>());
        if (jl.contains("decay"))
          light->SetDecay(jl["decay"].get<float>());
      };
      if (l.contains("mainDir"))
        loadDirLight(l["mainDir"], mainDirLight_);
      if (l.contains("subDir"))
        loadDirLight(l["subDir"], subDirLight_);
      if (l.contains("coursePoint"))
        loadPointLight(l["coursePoint"], coursePointLight_);
      if (l.contains("bossPoint"))
        loadPointLight(l["bossPoint"], bossPointLight_);
      if (l.contains("sunOrbit")) {
        const auto &so = l["sunOrbit"];
        if (so.contains("enabled"))
          isSunOrbitEnabled_ = so["enabled"].get<bool>();
        if (so.contains("colorTransition"))
          isSunColorTransitionEnabled_ = so["colorTransition"].get<bool>();
        if (so.contains("cycleDuration"))
          sunCycleDuration_ = so["cycleDuration"].get<float>();
        if (so.contains("angle"))
          sunAngle_ = so["angle"].get<float>();
        if (so.contains("radius"))
          sunOrbitRadius_ = so["radius"].get<float>();
        if (so.contains("maxElevation"))
          sunMaxElevation_ = so["maxElevation"].get<float>();
        if (so.contains("minElevation"))
          sunMinElevation_ = so["minElevation"].get<float>();
        if (so.contains("offsetZ"))
          sunOrbitOffsetZ_ = so["offsetZ"].get<float>();
      }
      if (l.contains("timeOfDay") && l["timeOfDay"].is_object()) {
        const auto &tod = l["timeOfDay"];
        auto readCol = [](const nlohmann::json &arr, Vector4 &dst) {
          if (arr.is_array() && arr.size() >= 4) {
            dst = {arr[0].get<float>(), arr[1].get<float>(),
                   arr[2].get<float>(), arr[3].get<float>()};
          }
        };
        if (tod.contains("day") && tod["day"].is_object()) {
          const auto &d = tod["day"];
          if (d.contains("mainColor")) readCol(d["mainColor"], dayMainColor_);
          if (d.contains("subColor")) readCol(d["subColor"], daySubColor_);
          if (d.contains("skyColor")) readCol(d["skyColor"], daySkyColor_);
          if (d.contains("mainIntensity")) dayMainIntensity_ = d["mainIntensity"].get<float>();
          if (d.contains("subIntensity")) daySubIntensity_ = d["subIntensity"].get<float>();
        }
        if (tod.contains("sunset") && tod["sunset"].is_object()) {
          const auto &s = tod["sunset"];
          if (s.contains("mainColor")) readCol(s["mainColor"], sunsetMainColor_);
          if (s.contains("subColor")) readCol(s["subColor"], sunsetSubColor_);
          if (s.contains("skyColor")) readCol(s["skyColor"], sunsetSkyColor_);
          if (s.contains("mainIntensity")) sunsetMainIntensity_ = s["mainIntensity"].get<float>();
          if (s.contains("subIntensity")) sunsetSubIntensity_ = s["subIntensity"].get<float>();
        }
        if (tod.contains("night") && tod["night"].is_object()) {
          const auto &n = tod["night"];
          if (n.contains("mainColor")) readCol(n["mainColor"], nightMainColor_);
          if (n.contains("subColor")) readCol(n["subColor"], nightSubColor_);
          if (n.contains("mainIntensity")) nightMainIntensity_ = n["mainIntensity"].get<float>();
          if (n.contains("subIntensity")) nightSubIntensity_ = n["subIntensity"].get<float>();
          if (n.contains("skyBrightness")) nightSkyBrightness_ = n["skyBrightness"].get<float>();
          if (n.contains("intensityScale")) nightIntensityScale_ = n["intensityScale"].get<float>();
        }
        if (tod.contains("sunrise") && tod["sunrise"].is_object()) {
          const auto &sr = tod["sunrise"];
          if (sr.contains("mainColor")) readCol(sr["mainColor"], sunriseMainColor_);
          if (sr.contains("subColor")) readCol(sr["subColor"], sunriseSubColor_);
          if (sr.contains("skyColor")) readCol(sr["skyColor"], sunriseSkyColor_);
          if (sr.contains("mainIntensity")) sunriseMainIntensity_ = sr["mainIntensity"].get<float>();
          if (sr.contains("subIntensity")) sunriseSubIntensity_ = sr["subIntensity"].get<float>();
        }
        UpdateSunLight(0.0f);
      }
    }

    // 7. クラッシュ演出設定
    if (root.contains("crashEffect")) {
      const auto &ce = root["crashEffect"];
      if (ce.contains("position") && ce["position"].is_array() &&
          ce["position"].size() >= 2) {
        crashEffect_->SetCrashPosition(
            {ce["position"][0].get<float>(), ce["position"][1].get<float>()});
      }
      if (ce.contains("scaleDuration"))
        crashEffect_->SetCrashScaleDuration(ce["scaleDuration"].get<float>());
      if (ce.contains("baseSize") && ce["baseSize"].is_array() &&
          ce["baseSize"].size() >= 2) {
        crashEffect_->SetCrashBaseSize(
            {ce["baseSize"][0].get<float>(), ce["baseSize"][1].get<float>()});
      }
    }

    // 8. バリア演出設定
    if (root.contains("barrierEffect")) {
      const auto &be = root["barrierEffect"];
      if (be.contains("offset") && be["offset"].is_array() &&
          be["offset"].size() >= 3) {
        effectManager_->SetBarrierOffset({be["offset"][0].get<float>(),
                                          be["offset"][1].get<float>(),
                                          be["offset"][2].get<float>()});
      }
      if (be.contains("baseScale") && be["baseScale"].is_array() &&
          be["baseScale"].size() >= 3) {
        effectManager_->SetBarrierBaseScale({be["baseScale"][0].get<float>(),
                                             be["baseScale"][1].get<float>(),
                                             be["baseScale"][2].get<float>()});
      }
      if (be.contains("baseColor") && be["baseColor"].is_array() &&
          be["baseColor"].size() >= 4) {
        effectManager_->SetBarrierBaseColor(
            {be["baseColor"][0].get<float>(), be["baseColor"][1].get<float>(),
             be["baseColor"][2].get<float>(), be["baseColor"][3].get<float>()});
      }
      if (be.contains("flashColor") && be["flashColor"].is_array() &&
          be["flashColor"].size() >= 4) {
        effectManager_->SetBarrierFlashColor(
            {be["flashColor"][0].get<float>(), be["flashColor"][1].get<float>(),
             be["flashColor"][2].get<float>(),
             be["flashColor"][3].get<float>()});
      }
      if (be.contains("radius"))
        effectManager_->SetBarrierRadius(be["radius"].get<float>());
      if (be.contains("pointyTopped"))
        effectManager_->SetBarrierPointyTopped(be["pointyTopped"].get<bool>());
      if (be.contains("shape"))
        effectManager_->SetBarrierShape(be["shape"].get<int>());
    }

    // 9. フォント設定
    if (root.contains("font") && draw_) {
      const auto &f = root["font"];
      if (f.contains("boldness"))
        draw_->SetTextBaseBoldness(f["boldness"].get<float>());
    }

    // 9.5 風ポストエフェクト設定
    if (root.contains("windEffect")) {
      const auto &we = root["windEffect"];
      if (we.contains("enabled"))
        windPostEffectEnabled_ = we["enabled"].get<bool>();
      if (we.contains("startSpeed"))
        windStartSpeed_ = we["startSpeed"].get<float>();
      if (we.contains("maxSpeed"))
        windMaxSpeed_ = we["maxSpeed"].get<float>();
      if (we.contains("animSpeedMin"))
        windAnimSpeedMin_ = we["animSpeedMin"].get<float>();
      if (we.contains("animSpeedMax"))
        windAnimSpeedMax_ = we["animSpeedMax"].get<float>();
      if (we.contains("density"))
        windLineDensity_ = we["density"].get<float>();
      if (we.contains("blurDistortion"))
        windBlurDistortion_ = we["blurDistortion"].get<float>();
    }

    // 10. ゲームプレイ進行・スコア・タイミングガイド線設定
    if (root.contains("gameplay") && root["gameplay"].is_object()) {
      const auto &gp = root["gameplay"];
      if (gp.contains("playBaseScrollSpeed"))
        playBaseScrollSpeed_ = gp["playBaseScrollSpeed"].get<float>();
      if (gp.contains("playScrollAcceleration"))
        playScrollAcceleration_ = gp["playScrollAcceleration"].get<float>();
      if (gp.contains("titleBaseScrollSpeed"))
        titleBaseScrollSpeed_ = gp["titleBaseScrollSpeed"].get<float>();
      if (gp.contains("startItemSpawnChance"))
        startItemSpawnChance_ = gp["startItemSpawnChance"].get<float>();
      if (gp.contains("startObstacleClearDistance"))
        startObstacleClearDistance_ =
            gp["startObstacleClearDistance"].get<float>();
      if (gp.contains("resultFreezeDuration"))
        resultFreezeDuration_ = gp["resultFreezeDuration"].get<float>();
      if (gp.contains("resultShatterDuration"))
        resultShatterDuration_ = gp["resultShatterDuration"].get<float>();
      if (gp.contains("hitRumbleDuration"))
        hitRumbleDuration_ = gp["hitRumbleDuration"].get<float>();
      if (gp.contains("hitRumbleMotorSpeed"))
        hitRumbleMotorSpeed_ = gp["hitRumbleMotorSpeed"].get<int>();
      if (scoreManager_ && gp.contains("bonusScoreMultiplier")) {
        scoreManager_->SetBonusScoreMultiplier(
            gp["bonusScoreMultiplier"].get<float>());
      }
    }

    if (root.contains("actionGuideLines") &&
        root["actionGuideLines"].is_object()) {
      const auto &ag = root["actionGuideLines"];
      if (ag.contains("enabled"))
        showActionGuideLines_ = ag["enabled"].get<bool>();
      if (ag.contains("height"))
        guideLineHeight_ = ag["height"].get<float>();
      if (ag.contains("jumpTimingDistance"))
        jumpGuideTimingDistance_ = ag["jumpTimingDistance"].get<float>();
      if (ag.contains("rollTimingDistance"))
        rollGuideTimingDistance_ = ag["rollTimingDistance"].get<float>();
      if (ag.contains("jumpColor") && ag["jumpColor"].is_array() &&
          ag["jumpColor"].size() >= 4) {
        jumpGuideColor_ = {ag["jumpColor"][0].get<float>(),
                           ag["jumpColor"][1].get<float>(),
                           ag["jumpColor"][2].get<float>(),
                           ag["jumpColor"][3].get<float>()};
      }
      if (ag.contains("rollColor") && ag["rollColor"].is_array() &&
          ag["rollColor"].size() >= 4) {
        rollGuideColor_ = {ag["rollColor"][0].get<float>(),
                           ag["rollColor"][1].get<float>(),
                           ag["rollColor"][2].get<float>(),
                           ag["rollColor"][3].get<float>()};
      }
      if (ag.contains("showPlayerTargetLine"))
        showPlayerTargetLine_ = ag["showPlayerTargetLine"].get<bool>();
      if (ag.contains("playerTargetLineColor") &&
          ag["playerTargetLineColor"].is_array() &&
          ag["playerTargetLineColor"].size() >= 4) {
        playerTargetLineColor_ = {
            ag["playerTargetLineColor"][0].get<float>(),
            ag["playerTargetLineColor"][1].get<float>(),
            ag["playerTargetLineColor"][2].get<float>(),
            ag["playerTargetLineColor"][3].get<float>()};
      }
    }

    stageSettings_->UpdateSidePlanesTransform();

    settingsStatusMessage_ = "JSON設定を読み込みました: " + actualFileName;
    settingsStatusTimer_ = 3.0f;
    return true;
  } catch (const std::exception &e) {
    settingsStatusMessage_ = std::string("読み込み例外エラー: ") + e.what();
    settingsStatusTimer_ = 3.0f;
    return false;
  }
}

void GameScene::ReloadAllExternalData() {
  int okCount = 0;
  constexpr int kTotalFiles = 7;

  if (Obstacle::LoadParamsFromJson(Obstacle::kDefaultParamsFilePath))
    okCount++;
  if (stageSettings_ && stageSettings_->LoadBackgroundLayoutFromJson())
    okCount++;
  if (stageSettings_ && stageSettings_->LoadSpawnScriptFromJson())
    okCount++;
  if (bossBattleController_ &&
      bossBattleController_->LoadConfigFromJson(
          BossBattleController::kDefaultBossConfigPath, boss_.get()))
    okCount++;
  if (achievementManager_ && achievementManager_->LoadFromJson())
    okCount++;
  if (SoundManager::GetInstance()->LoadSoundTableFromJson())
    okCount++;
  if (LoadSettingsFromJson(settingsFileName_))
    okCount++;

  settingsStatusMessage_ = "全外部JSON一括再読込完了 (" +
                           std::to_string(okCount) + "/" +
                           std::to_string(kTotalFiles) + " ファイル成功)";
  settingsStatusTimer_ = 3.5f;
}

void GameScene::ResetSettingsToDefault() {
  // --- ゲームシーン全設定のデフォルト値への復元 ---
  // 1. サウンド設定
  auto *gsm = GameSceneManager::GetInstance();
  gsm->SetMasterVolume(0.5f);
  gsm->SetBGMVolume(0.35f);
  gsm->SetSEVolume(1.0f);

  // 2. カメラ設定
  cameraController_->Reset();
  cameraController_->SetFollowPlayer(true);
  cameraController_->SetFollowSmoothSpeed(
      GameCameraController::kDefaultFollowSmoothSpeed);
  cameraController_->SetFollowWeightX(
      GameCameraController::kDefaultFollowWeightX);
  cameraController_->SetFollowWeightY(
      GameCameraController::kDefaultFollowWeightY);
  cameraController_->SetBankRollMultiplier(
      GameCameraController::kDefaultBankRollMultiplier);

  // 3. タイトル設定
  titleDirector_->SetTitleOrbitCamera(true);
  titleDirector_->SetTitleCameraSpeed(0.35f);
  titleDirector_->SetTitleCameraRadius(14.0f);
  titleDirector_->SetTitleCameraHeight(4.0f);
  titleDirector_->SetTitleTargetOffsetY(1.2f);

  // 4. プレイヤー設定
  player_->SetJumpPower(0.21f);
  player_->SetGravity(0.014f);
  player_->SetLaneChangeSpeed(0.2f);
  player_->SetRollDuration(50.0f);
  player_->SetLighting(true);

  // 5. ステージ設定
  stageSettings_->SetLaneCount(3);
  stageSettings_->SetLaneWidth(2.0f);
  stageSettings_->SetOneLaneWidthMultiplier(1.0f);
  stageSettings_->SetBaseScrollSpeed(0.2f);
  stageSettings_->SetMaxScrollSpeed(1.0f);
  stageSettings_->SetScrollAcceleration(0.0001f);
  stageSettings_->SetMinObstacleDistance(6.0f);
  stageSettings_->SetMaxObstacleDistance(45.0f);
  stageSettings_->SetOneLaneObstacleIntervalMultiplier(1.5f);
  stageSettings_->SetOneLaneTotalWaves(10);
  stageSettings_->SetBaseActionFrames(30.0f);
  stageSettings_->SetMinGraceFrames(5.0f);
  stageSettings_->SetMaxGraceFrames(15.0f);
  stageSettings_->SetNoSpawnChance(0.05f);
  stageSettings_->SetSpawnObstacleZ(105.0f);
  stageSettings_->SetRoadColor({1.0f, 1.0f, 1.0f, 1.0f});
  stageSettings_->SetRoadLighting(true);
  stageSettings_->SetObstacleLighting(true);
  stageSettings_->SetObstacleEnvironmentReflection(true);
  stageSettings_->SetObstacleEnvironmentCoefficient(1.0f);

  stageSettings_->SetDriftIceEnabled(true);
  stageSettings_->SetDriftIceColor({1.0f, 1.0f, 1.0f, 1.0f});
  stageSettings_->SetDriftIceBobbingScale(1.0f);
  stageSettings_->SetDriftIceBobbingSpeedScale(1.0f);
  stageSettings_->SetDriftIceSizeScale(1.0f);
  stageSettings_->SetDriftIceThicknessScale(1.0f);
  stageSettings_->SetDriftIceHeightOffset(0.0f);
  stageSettings_->SetDriftIceDistanceOffset(0.0f);
  stageSettings_->SetDriftIceLighting(true);
  stageSettings_->SetBabySealSpinSpeed(3.5f);

  stageSettings_->SetWaterForwardExtension(500.0f);
  stageSettings_->SetWaterBackwardExtension(200.0f);
  stageSettings_->SetWaterWidthScale(120.0f);

  stageSettings_->SetItemSpawnChance(0.15f);
  for (const auto &entry : kItemCooldownEntries) {
    stageSettings_->SetItemCoolDownDuration(entry.type, entry.defaultDuration);
  }

  // 6. ボス設定
  bossBattleController_->SetAttackSpawnZ(-35.0f);
  bossBattleController_->SetAttackDropHeight(18.0f);
  bossBattleController_->SetAttackFallDuration(28.0f);
  bossBattleController_->SetAttackReflectMinZ(-15.0f);
  bossBattleController_->SetReflectArcHeight(7.0f);
  bossBattleController_->SetReflectDuration(36.0f);
  bossBattleController_->SetBossCameraTranslate({0.0f, 7.0f, 14.0f});
  bossBattleController_->SetBossCameraRotate({0.24f, 3.25f, 0.0f});
  boss_->SetLighting(true);

  // 6.5 ライト設定
  SetupDefaultLights();

  // 7. クラッシュ演出設定
  crashEffect_->SetCrashPosition({640.0f, 320.0f});
  crashEffect_->SetCrashScaleDuration(0.35f);
  crashEffect_->SetCrashBaseSize({580.0f, 580.0f * (569.0f / 1024.0f)});

  // 8. バリア演出設定
  effectManager_->SetBarrierOffset({0.0f, 0.0f, 1.2f});
  effectManager_->SetBarrierBaseScale({0.6f, 0.6f, 0.6f});
  effectManager_->SetBarrierBaseColor({0.25f, 0.8f, 1.0f, 0.85f});
  effectManager_->SetBarrierFlashColor({1.0f, 1.0f, 1.0f, 0.95f});
  effectManager_->SetBarrierRadius(0.5f);
  effectManager_->SetBarrierPointyTopped(false);
  effectManager_->SetBarrierShape(1);

  // 9. フォント設定
  if (draw_) {
    draw_->SetTextBaseBoldness(0.070f);
  }

  // 9.5 風ポストエフェクト設定
  windPostEffectEnabled_ = true;
  windStartSpeed_ = 0.45f;
  windMaxSpeed_ = 0.85f;
  windAnimSpeedMin_ = 1.0f;
  windAnimSpeedMax_ = 3.2f;
  windLineDensity_ = 1.0f;
  windBlurDistortion_ = 1.0f;

  // 10. ゲームプレイ進行・タイミングガイド線設定
  playBaseScrollSpeed_ = kPlayBaseScrollSpeed;
  playScrollAcceleration_ = kPlayScrollAcceleration;
  titleBaseScrollSpeed_ = kTitleBaseScrollSpeed;
  startItemSpawnChance_ = kStartItemSpawnChance;
  startObstacleClearDistance_ = kStartObstacleClearDistance;
  resultFreezeDuration_ = kResultFreezeDuration;
  resultShatterDuration_ = kResultShatterDuration;
  hitRumbleDuration_ = kHitRumbleDuration;
  hitRumbleMotorSpeed_ = kHitRumbleMotorSpeed;
  if (scoreManager_) {
    scoreManager_->SetBonusScoreMultiplier(200.0f);
  }
  showActionGuideLines_ = true;
  guideLineHeight_ = 2.18f;
  jumpGuideTimingDistance_ = 3.0f;
  rollGuideTimingDistance_ = 3.0f;
  jumpGuideColor_ = {0.15f, 0.95f, 0.35f, 1.0f};
  rollGuideColor_ = {1.0f, 0.65f, 0.05f, 1.0f};
  showPlayerTargetLine_ = true;
  playerTargetLineColor_ = {0.35f, 0.85f, 1.0f, 0.7f};

  stageSettings_->UpdateSidePlanesTransform();

  settingsStatusMessage_ = "初期設定に戻しました";
  settingsStatusTimer_ = 3.0f;
}

void GameScene::SetAllLighting(bool enabled) {
  isMasterLightingEnabled_ = enabled;
  if (stageSettings_) {
    stageSettings_->SetObstacleLighting(enabled);
    stageSettings_->SetDriftIceLighting(enabled);
    stageSettings_->SetRoadLighting(enabled);
    stageSettings_->SetWaterLighting(enabled);
  }
  if (player_) {
    player_->SetLighting(enabled);
  }
  if (boss_) {
    boss_->SetLighting(enabled);
  }
  settingsStatusMessage_ =
      enabled ? "デバッグ: ライティングをすべて ON にしました"
              : "デバッグ: ライティングをすべて OFF にしました";
  settingsStatusTimer_ = 2.5f;
}

void GameScene::ToggleAllLighting() {
  SetAllLighting(!isMasterLightingEnabled_);
}

void GameScene::SetupDefaultLights() {
  isSunOrbitEnabled_ = true;
  isSunColorTransitionEnabled_ = true;
  sunCycleDuration_ = 24.0f;
  sunAngle_ = 0.0f; // 昼からスタート
  sunOrbitRadius_ = 35.0f;
  sunMaxElevation_ = 28.0f;
  sunMinElevation_ = 7.0f;
  sunOrbitOffsetZ_ = -15.0f;

  dayMainColor_ = {1.00f, 0.99f, 0.96f, 1.0f};
  daySubColor_ = {0.70f, 0.85f, 1.00f, 1.0f};
  daySkyColor_ = {1.00f, 1.00f, 1.00f, 1.0f};
  dayMainIntensity_ = 1.15f;
  daySubIntensity_ = 0.45f;

  sunsetMainColor_ = {1.00f, 0.15f, 0.08f, 1.0f};
  sunsetSubColor_ = {0.65f, 0.12f, 0.25f, 1.0f};
  sunsetSkyColor_ = {0.75f, 0.18f, 0.16f, 1.0f};
  sunsetMainIntensity_ = 0.58f;
  sunsetSubIntensity_ = 0.20f;

  nightMainColor_ = {0.30f, 0.45f, 0.80f, 1.0f};
  nightSubColor_ = {0.10f, 0.16f, 0.35f, 1.0f};
  nightMainIntensity_ = 0.16f;
  nightSubIntensity_ = 0.05f;
  nightSkyBrightness_ = 0.12f;
  nightIntensityScale_ = 1.0f;

  sunriseMainColor_ = {1.00f, 0.18f, 0.10f, 1.0f};
  sunriseSubColor_ = {0.60f, 0.15f, 0.30f, 1.0f};
  sunriseSkyColor_ = {0.75f, 0.20f, 0.18f, 1.0f};
  sunriseMainIntensity_ = 0.58f;
  sunriseSubIntensity_ = 0.20f;

  // 1. メイン太陽光 (Key Light: 右斜め上・カメラ手前側からコース奥へ照射)
  if (mainDirLight_) {
    mainDirLight_->SetName("MainDirectionalLight");
    mainDirLight_->SetIsActive(true);
    mainDirLight_->SetColor({1.0f, 0.98f, 0.92f, 1.0f});
    mainDirLight_->SetIntensity(1.05f);
    Transform t;
    t.scale = {1.0f, 1.0f, 1.0f};
    t.rotate = {0.72f, 2.35f, 0.0f};
    t.translate = {12.0f, 25.0f, -15.0f};
    mainDirLight_->SetTransform(t);
  }

  // 2. スカイ補助光・氷河反射光 (Fill / Rim Light:
  // 左斜め上・奥側から手前へ照射)
  if (subDirLight_) {
    subDirLight_->SetName("SubDirectionalLight");
    subDirLight_->SetIsActive(true);
    subDirLight_->SetColor({0.60f, 0.82f, 1.0f, 1.0f});
    subDirLight_->SetIntensity(0.48f);
    Transform t;
    t.scale = {1.0f, 1.0f, 1.0f};
    t.rotate = {1.21f, -0.78f, 0.0f};
    t.translate = {-12.0f, 20.0f, 22.0f};
    subDirLight_->SetTransform(t);
  }

  // 3. コース前方アクセントライト (Point Light:
  // プレイヤー前方の障害物アプローチゾーン上空)
  if (coursePointLight_) {
    coursePointLight_->SetName("CoursePointLight");
    coursePointLight_->SetIsActive(true);
    coursePointLight_->SetColor({0.75f, 0.92f, 1.0f, 1.0f});
    coursePointLight_->SetIntensity(0.55f);
    coursePointLight_->SetRadius(45.0f);
    coursePointLight_->SetDecay(1.6f);
    Transform t;
    t.scale = {1.0f, 1.0f, 1.0f};
    t.rotate = {0.0f, 0.0f, 0.0f};
    t.translate = {0.0f, 9.0f, 12.0f};
    coursePointLight_->SetTransform(t);
  }

  // 4. プレイヤー＆ボス周辺ライト (Point Light:
  // プレイヤー後方上空〜ボス出現エリア)
  if (bossPointLight_) {
    bossPointLight_->SetName("BossPointLight");
    bossPointLight_->SetIsActive(true);
    bossPointLight_->SetColor({0.88f, 0.95f, 1.0f, 1.0f});
    bossPointLight_->SetIntensity(0.50f);
    bossPointLight_->SetRadius(45.0f);
    bossPointLight_->SetDecay(1.6f);
    Transform t;
    t.scale = {1.0f, 1.0f, 1.0f};
    t.rotate = {0.0f, 0.0f, 0.0f};
    t.translate = {0.0f, 10.0f, -14.0f};
    bossPointLight_->SetTransform(t);
  }

  UpdateSunLight(0.0f);
}

void GameScene::UpdateSunLight(float dt) {
  constexpr float kTwoPi = 6.2831853f;
  constexpr float kHalfPi = 1.5707963f;

  if (isSunOrbitEnabled_ && dt > 0.0f) {
    float duration = (std::max)(1.0f, sunCycleDuration_);
    sunAngle_ += (kTwoPi / duration) * dt;
    while (sunAngle_ >= kTwoPi) {
      sunAngle_ -= kTwoPi;
    }
    while (sunAngle_ < 0.0f) {
      sunAngle_ += kTwoPi;
    }
  }

  if (!isSunOrbitEnabled_ && dt > 0.0f) {
    return;
  }

  float sinA = std::sin(sunAngle_);
  float cosA = std::cos(sunAngle_);
  // heightFactor: 1.0 = 南中(昼), 0.5 = 朝・夕, 0.0 = 夜(極夜・月光)
  float heightFactor = 0.5f + 0.5f * cosA;

  // 太陽の3D座標（東 +X → 南中 上空 → 西 -X の弧を描く軌道）
  Vector3 sunPos;
  sunPos.x = sinA * sunOrbitRadius_;
  sunPos.y =
      sunMinElevation_ + (sunMaxElevation_ - sunMinElevation_) * heightFactor;
  sunPos.z = sunOrbitOffsetZ_ - cosA * 6.0f;

  // ステージ中心 (0, 2, 0) へ向かう照射方向ベクトルから DirectionalLight の回転角を算出
  auto calcLightEuler = [](const Vector3 &fromPos,
                           const Vector3 &targetPos) -> Vector3 {
    Vector3 dir = Normalize(Vector3{targetPos.x - fromPos.x,
                                    targetPos.y - fromPos.y,
                                    targetPos.z - fromPos.z});
    float clampedNegY = std::clamp(-dir.y, -1.0f, 1.0f);
    float rx = std::acos(clampedNegY);
    float ry = (std::abs(dir.x) > 0.0001f || std::abs(dir.z) > 0.0001f)
                   ? std::atan2(-dir.x, -dir.z)
                   : 0.0f;
    return {rx, ry, 0.0f};
  };

  Vector3 stageCenter = {0.0f, 2.0f, 0.0f};

  if (mainDirLight_) {
    Transform t = mainDirLight_->GetTransform();
    t.translate = sunPos;
    t.rotate = calcLightEuler(sunPos, stageCenter);
    mainDirLight_->SetTransform(t);
  }

  // スカイ補助光も太陽の反対側で連動し、影面を自然にフォロー
  if (subDirLight_) {
    Vector3 subPos;
    subPos.x = -sinA * (sunOrbitRadius_ * 0.7f);
    subPos.y = 14.0f + (1.0f - heightFactor) * 8.0f;
    subPos.z = 20.0f;
    Transform t = subDirLight_->GetTransform();
    t.translate = subPos;
    t.rotate = calcLightEuler(subPos, stageCenter);
    subDirLight_->SetTransform(t);
  }

  // 時間帯ループ（昼: 白で明るく → 夕: オレンジめで薄暗く → 夜: くらくして → 朝: オレンジめで薄暗く）
  if (isSunColorTransitionEnabled_) {
    struct SunKeyframe {
      float angle;
      Vector4 mainColor;
      float mainIntensity;
      Vector4 subColor;
      float subIntensity;
      Vector4 skyColor;
    };

    float actualNightMainInt = nightMainIntensity_ * nightIntensityScale_;
    float actualNightSubInt = nightSubIntensity_ * nightIntensityScale_;
    float actualNightSky = (std::clamp)(nightSkyBrightness_ * nightIntensityScale_, 0.0f, 1.0f);

    Vector4 actualNightSkyColor = {
        actualNightSky * 0.70f,
        actualNightSky * 0.85f,
        actualNightSky * 1.30f,
        1.0f
    };

    // 0: 昼(白で明るく), 1: 夕(オレンジめで薄暗く), 2: 夜(くらくして), 3: 朝(オレンジめで薄暗く), 4: 昼(ループ終端)
    const SunKeyframe kPhases[] = {
        {0.0f,
         dayMainColor_, dayMainIntensity_,
         daySubColor_, daySubIntensity_,
         daySkyColor_},
        {kHalfPi, // 90° (夕)
         sunsetMainColor_, sunsetMainIntensity_,
         sunsetSubColor_, sunsetSubIntensity_,
         sunsetSkyColor_},
        {3.14159265f, // 180° (夜)
         nightMainColor_, actualNightMainInt,
         nightSubColor_, actualNightSubInt,
         actualNightSkyColor},
        {4.71238898f, // 270° (朝)
         sunriseMainColor_, sunriseMainIntensity_,
         sunriseSubColor_, sunriseSubIntensity_,
         sunriseSkyColor_},
        {kTwoPi, // 360° (昼)
         dayMainColor_, dayMainIntensity_,
         daySubColor_, daySubIntensity_,
         daySkyColor_},
    };
    constexpr int kNumPhases = static_cast<int>(sizeof(kPhases) / sizeof(kPhases[0]));

    float wrapped = sunAngle_;
    while (wrapped < 0.0f) wrapped += kTwoPi;
    while (wrapped >= kTwoPi) wrapped -= kTwoPi;

    int idx0 = 0;
    int idx1 = 1;
    for (int i = 0; i < kNumPhases - 1; ++i) {
      if (wrapped >= kPhases[i].angle && wrapped <= kPhases[i + 1].angle) {
        idx0 = i;
        idx1 = i + 1;
        break;
      }
    }

    float segLen = kPhases[idx1].angle - kPhases[idx0].angle;
    float frac = (segLen > 0.0001f) ? (wrapped - kPhases[idx0].angle) / segLen : 0.0f;
    // Smoothstep で滑らかに色遷移
    float smoothT = frac * frac * (3.0f - 2.0f * frac);

    const auto &p0 = kPhases[idx0];
    const auto &p1 = kPhases[idx1];

    auto lerpColor = [](const Vector4 &a, const Vector4 &b, float t) -> Vector4 {
      return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
              a.z + (b.z - a.z) * t, 1.0f};
    };

    if (mainDirLight_) {
      mainDirLight_->SetColor(lerpColor(p0.mainColor, p1.mainColor, smoothT));
      mainDirLight_->SetIntensity(
          p0.mainIntensity + (p1.mainIntensity - p0.mainIntensity) * smoothT);
    }
    if (subDirLight_) {
      subDirLight_->SetColor(lerpColor(p0.subColor, p1.subColor, smoothT));
      subDirLight_->SetIntensity(
          p0.subIntensity + (p1.subIntensity - p0.subIntensity) * smoothT);
    }
    if (skyBox_) {
      skyBox_->SetColor(lerpColor(p0.skyColor, p1.skyColor, smoothT));
    }
  }
}

void GameScene::UpdateSettingsInput() {
  auto *gsm = GameSceneManager::GetInstance();
  if (!gsm) return;

  // 上下移動
  bool moveUp = Input::PushKey(DIK_UP) || Input::PushKey(DIK_W) ||
                GamePadInput::PushButton(XINPUT_GAMEPAD_DPAD_UP) ||
                GamePadInput::PushLeftStickUp();
  bool moveDown = Input::PushKey(DIK_DOWN) || Input::PushKey(DIK_S) ||
                  GamePadInput::PushButton(XINPUT_GAMEPAD_DPAD_DOWN) ||
                  GamePadInput::PushLeftStickDown();

  constexpr int kSettingsItemCount = 6; // 0: Master, 1: BGM, 2: SE, 3: Guide, 4: Reset, 5: Close
  if (moveUp) {
    settingsMenuIndex_ = (settingsMenuIndex_ - 1 + kSettingsItemCount) % kSettingsItemCount;
    SoundManager::GetInstance()->PlaySE(SoundManager::SE::LaneChange);
  } else if (moveDown) {
    settingsMenuIndex_ = (settingsMenuIndex_ + 1) % kSettingsItemCount;
    SoundManager::GetInstance()->PlaySE(SoundManager::SE::LaneChange);
  }

  // 左右音量変更 (Master / BGM / SE) または ガイド線ON/OFF
  bool moveLeft = Input::PushKey(DIK_LEFT) || Input::PushKey(DIK_A) ||
                  GamePadInput::PushButton(XINPUT_GAMEPAD_DPAD_LEFT) ||
                  GamePadInput::PushLeftStickLeft() ||
                  GamePadInput::PushButton(XINPUT_GAMEPAD_LEFT_SHOULDER);
  bool moveRight = Input::PushKey(DIK_RIGHT) || Input::PushKey(DIK_D) ||
                   GamePadInput::PushButton(XINPUT_GAMEPAD_DPAD_RIGHT) ||
                   GamePadInput::PushLeftStickRight() ||
                   GamePadInput::PushButton(XINPUT_GAMEPAD_RIGHT_SHOULDER);

  constexpr float kVolStep = 0.05f;

  struct VolumeMenuOption {
    float (GameSceneManager::*get)() const;
    void (GameSceneManager::*set)(float);
    bool playPreviewSe;
  };
  static constexpr VolumeMenuOption kVolumeOptions[3] = {
      {&GameSceneManager::GetMasterVolume, &GameSceneManager::SetMasterVolume, true},
      {&GameSceneManager::GetBGMVolume,    &GameSceneManager::SetBGMVolume,    false},
      {&GameSceneManager::GetSEVolume,     &GameSceneManager::SetSEVolume,     true},
  };

  if (settingsMenuIndex_ >= 0 && settingsMenuIndex_ < 3) {
    const float delta = moveLeft ? -kVolStep : (moveRight ? kVolStep : 0.0f);
    if (delta != 0.0f) {
      const auto &opt = kVolumeOptions[settingsMenuIndex_];
      float vol = std::clamp((gsm->*(opt.get))() + delta, 0.0f, 1.0f);
      (gsm->*(opt.set))(vol);
      if (opt.playPreviewSe) {
        SoundManager::GetInstance()->PlaySE(SoundManager::SE::ItemGet);
      }
    }
  } else if (settingsMenuIndex_ == 3) { // Action Guide Lines (ON / OFF)
    if (moveLeft || moveRight) {
      showActionGuideLines_ = !showActionGuideLines_;
      SoundManager::GetInstance()->PlaySE(SoundManager::SE::ItemGet);
    }
  }

  // 決定キー (ENTER / SPACE / パッドA)
  bool confirm = Input::PushKey(DIK_RETURN) || Input::PushKey(DIK_NUMPADENTER) ||
                 Input::PushKey(DIK_SPACE) || GamePadInput::PushButton(XINPUT_GAMEPAD_A);
  if (confirm) {
    if (settingsMenuIndex_ == 3) { // Action Guide Lines (ON / OFF)
      showActionGuideLines_ = !showActionGuideLines_;
      SoundManager::GetInstance()->PlaySE(SoundManager::SE::ItemGet);
    } else if (settingsMenuIndex_ == 4) { // Reset Default
      gsm->SetMasterVolume(0.5f);
      gsm->SetBGMVolume(0.35f);
      gsm->SetSEVolume(1.0f);
      showActionGuideLines_ = true;
      SoundManager::GetInstance()->PlaySE(SoundManager::SE::BonusHit);
    } else if (settingsMenuIndex_ == 5) { // Close
      CloseSettings();
      return;
    }
  }

  // 閉じるキー (ESC / パッドB)
  bool cancel = Input::PushKey(DIK_ESCAPE) || GamePadInput::PushButton(XINPUT_GAMEPAD_B);
  if (cancel) {
    CloseSettings();
    return;
  }
}

void GameScene::CloseSettings() {
  SaveSettingsToJson("GameSceneSettings");
  titleSubView_ = TitleSubView::None;
  if (currentGameState_) {
    currentGameState_->ClosePauseSettings();
  }
  SoundManager::GetInstance()->PlaySE(SoundManager::SE::Land);
}

void GameScene::UpdateWindPostEffect(float dt) {
  PostEffect *windEffect = PostEffect::GetEffectByShader("WindShader");
  if (!windEffect) {
    return;
  }

  // エンジン側の固定速度タイマー加算を止め、スクロール速度に連動した自前タイマーで駆動する
  windEffect->StopTimer();

  float targetRatio = 0.0f;
  float animSpeedScale = windAnimSpeedMin_;

  // ゲームプレイ中 (Playing) かつ 風エフェクト有効時のみ、十分に速度が出てから発動
  // ※ 1レーンモード時は横視点のため画面集中線（風ポストエフェクト）を無効化する
  if (windPostEffectEnabled_ && !IsOneLaneMode() &&
      (GetGameState() == GameState::Playing || GetGameState() == GameState::FirstPlaceCutIn)) {
    float curSpeed = stageSettings_->GetScrollSpeed();
    if (curSpeed > windStartSpeed_) {
      float speedRange = (std::max)(0.001f, windMaxSpeed_ - windStartSpeed_);
      float rawProgress = (curSpeed - windStartSpeed_) / speedRange;
      targetRatio = std::clamp(rawProgress, 0.0f, 1.0f);

      // 速度が上がるほど集中線の動きを速くする（最大到達速度を超えても上限付きでさらに加速）
      float speedProgress = std::clamp(rawProgress, 0.0f, 1.35f);
      animSpeedScale = windAnimSpeedMin_ +
                       (windAnimSpeedMax_ - windAnimSpeedMin_) * speedProgress;

      // スライディング（ロール）中は疾走感・アニメーション速度をさらにアップ
      if (player_->GetIsRolling()) {
        targetRatio = (std::min)(1.0f, targetRatio + 0.15f);
        animSpeedScale *= 1.15f;
      }

      // 60fps時のストロボ逆走を防ぐため倍率の上限を安全範囲に収める
      animSpeedScale = (std::min)(animSpeedScale, 3.8f);
    }
  }

  // スムーズな補間（急激な変化を防ぎ、自然にフェードイン・フェードアウト）
  float lerpSpeed = (targetRatio > windPostEffectRatio_) ? 5.0f : 8.0f;
  windPostEffectRatio_ = std::lerp(windPostEffectRatio_, targetRatio, std::clamp(dt * lerpSpeed, 0.0f, 1.0f));

  // 0.001以下は完全な0に丸めて負荷をカット
  if (windPostEffectRatio_ < 0.001f) {
    windPostEffectRatio_ = 0.0f;
  } else {
    // 位相飛びを防ぐため、毎フレーム (dt * 速度倍率) で積分して時間を進める
    windEffectTime_ += dt * animSpeedScale;
    if (windEffectTime_ > 10000.0f) {
      windEffectTime_ = std::fmod(windEffectTime_, 10000.0f);
    }
  }

  windEffect->SetTime(windEffectTime_);
  windEffect->SetRatio(windPostEffectRatio_);
  windEffect->SetValue1(windLineDensity_);
  windEffect->SetValue2(windBlurDistortion_);
}
