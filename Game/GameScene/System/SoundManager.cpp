#include "SoundManager.h"
#include "../GameSceneManager.h"
#include <Resource/Audio.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace {
struct SoundAssetSpec {
    const char* key;
    std::string path;
    float volumeScale;
};

std::array<SoundAssetSpec, 4> gBgmSpecs = {{
    {"None",  "",                                  1.0f}, // BGM::None
    {"Title", "Resources/Audio/BGM/BGM_Title.mp3", 1.0f}, // BGM::Title
    {"Play",  "Resources/Audio/BGM/BGM_Play.mp3",  0.5f}, // BGM::Play (音圧補正)
    {"Boss",  "Resources/Audio/BGM/BGM_Boss.mp3",  0.7f}, // BGM::Boss (音圧補正)
}};

std::array<SoundAssetSpec, static_cast<size_t>(SoundManager::SE::Count)> gSeSpecs = {{
    {"Jump",         "Resources/Audio/SE/SE_Jump.wav",                1.0f},
    {"Land",         "Resources/Audio/SE/SE_Land.wav",                1.0f},
    {"Slide",        "Resources/Audio/SE/SE_Slide.wav",               1.0f},
    {"LaneChange",   "Resources/Audio/SE/SE_LaneChange.wav",          1.0f},
    {"ItemGet",      "Resources/Audio/SE/SE_ItemGet.wav",             1.0f},
    {"Barrier",      "Resources/Audio/SE/SE_Barrier.wav",             1.0f},
    {"BarrierBreak", "Resources/Audio/SE/SE_BarrierBreak.wav",        1.0f},
    {"BonusHit",     "Resources/Audio/SE/SE_BonusHit.wav",            1.0f},
    {"ClearBomb",    "Resources/Audio/SE/SE_ClearBomb.wav",           1.0f},
    {"Crash",        "Resources/Audio/SE/SE_Crash.wav",               1.0f},
    {"BossReflect",  "Resources/Audio/SE/SE_BossReflect.wav",         1.0f},
    {"BossLand",     "Resources/Audio/SE/SE_BossLand.wav",            1.0f},
    {"BossHit",      "Resources/Audio/SE/SE_BossDamage.wav",          1.0f},
    {"BossDefeat",   "Resources/Audio/SE/SE_BossDefeat.wav",          1.0f},
    {"Start",        "Resources/Audio/SE/SE_Start.wav",               0.2f},
    {"Freeze",       "Resources/Audio/SE/Transition/Freeze.mp3",      1.0f},
    {"IceCracking",  "Resources/Audio/SE/Transition/IceCracking.mp3", 1.0f},
}};
} // namespace

SoundManager* SoundManager::GetInstance() {
    static SoundManager instance;
    return &instance;
}

bool SoundManager::LoadSoundTableFromJson(const std::string& filePath) {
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

        if (root.contains("bgm") && root["bgm"].is_object()) {
            const auto& bgmObj = root["bgm"];
            for (size_t i = 1; i < gBgmSpecs.size(); ++i) {
                if (bgmObj.contains(gBgmSpecs[i].key) &&
                    bgmObj[gBgmSpecs[i].key].is_object()) {
                    const auto& entry = bgmObj[gBgmSpecs[i].key];
                    if (entry.contains("path") && entry["path"].is_string()) {
                        gBgmSpecs[i].path = entry["path"].get<std::string>();
                    }
                    if (entry.contains("volumeScale") && entry["volumeScale"].is_number()) {
                        gBgmSpecs[i].volumeScale =
                            std::clamp(entry["volumeScale"].get<float>(), 0.0f, 2.0f);
                    }
                }
            }
        }

        if (root.contains("se") && root["se"].is_object()) {
            const auto& seObj = root["se"];
            for (size_t i = 0; i < gSeSpecs.size(); ++i) {
                if (seObj.contains(gSeSpecs[i].key) &&
                    seObj[gSeSpecs[i].key].is_object()) {
                    const auto& entry = seObj[gSeSpecs[i].key];
                    if (entry.contains("path") && entry["path"].is_string()) {
                        gSeSpecs[i].path = entry["path"].get<std::string>();
                    }
                    if (entry.contains("volumeScale") && entry["volumeScale"].is_number()) {
                        gSeSpecs[i].volumeScale =
                            std::clamp(entry["volumeScale"].get<float>(), 0.0f, 2.0f);
                    }
                }
            }
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

void SoundManager::Initialize() {
    if (isInitialized_) return;

    // 外部JSON（SoundTable.json）からサウンドパスと音量補正を読み込む
    LoadSoundTableFromJson(kDefaultSoundTablePath);

    // BGMの読み込み（テーブル駆動）
    for (size_t i = 0; i < gBgmSpecs.size(); ++i) {
        if (!gBgmSpecs[i].path.empty()) {
            bgmHandles_[i] = Audio::Load(gBgmSpecs[i].path.c_str());
        }
    }

    // SEの読み込み（テーブル駆動）
    for (size_t i = 0; i < gSeSpecs.size(); ++i) {
        if (!gSeSpecs[i].path.empty()) {
            seHandles_[i] = Audio::Load(gSeSpecs[i].path.c_str());
        }
    }

    isInitialized_ = true;
}

void SoundManager::Finalize() {
    StopBGM();
    isInitialized_ = false;
}

float SoundManager::GetEffectiveBGMVolume() const {
    auto* gsm = GameSceneManager::GetInstance();
    float vol = gsm->GetMasterVolume() * gsm->GetBGMVolume();

    size_t bgmIdx = static_cast<size_t>(currentBGM_);
    if (bgmIdx < gBgmSpecs.size()) {
        vol *= gBgmSpecs[bgmIdx].volumeScale;
    }

    return std::clamp(vol, 0.0f, 1.0f);
}

float SoundManager::GetEffectiveSEVolume(float volumeMultiplier) const {
    auto* gsm = GameSceneManager::GetInstance();
    float vol = gsm->GetMasterVolume() * gsm->GetSEVolume() * volumeMultiplier;
    return std::clamp(vol, 0.0f, 1.0f);
}

void SoundManager::PlayBGM(BGM bgm, bool loop) {
    if (!isInitialized_) Initialize();

    int bgmIdx = static_cast<int>(bgm);
    if (bgmIdx < 0 || bgmIdx >= 4) return;

    // 既に同じBGMが再生中ならそのまま継続
    if (currentBGM_ == bgm && currentBgmHandle_ >= 0 && Audio::IsPlaying(currentBgmHandle_)) {
        return;
    }

    // 既存BGM停止
    if (currentBgmHandle_ >= 0) {
        Audio::Stop(currentBgmHandle_);
    }

    currentBGM_ = bgm;
    currentBgmHandle_ = bgmHandles_[bgmIdx];

    if (currentBgmHandle_ >= 0) {
        float vol = GetEffectiveBGMVolume();
        Audio::Play(currentBgmHandle_, loop, vol);
        lastBgmVolume_ = vol;
    }
}

void SoundManager::StopBGM() {
    if (currentBgmHandle_ >= 0) {
        Audio::Stop(currentBgmHandle_);
    }
    currentBGM_ = BGM::None;
    currentBgmHandle_ = -1;
    isBgmPaused_ = false;
}

void SoundManager::PauseBGM() {
    if (currentBgmHandle_ >= 0 && !isBgmPaused_) {
        Audio::Stop(currentBgmHandle_);
        isBgmPaused_ = true;
    }
}

void SoundManager::ResumeBGM() {
    if (currentBgmHandle_ >= 0 && isBgmPaused_) {
        float vol = GetEffectiveBGMVolume();
        Audio::Play(currentBgmHandle_, true, vol);
        isBgmPaused_ = false;
    }
}

void SoundManager::PlaySE(SE se, float volumeMultiplier) {
    if (!isInitialized_) Initialize();

    int seIdx = static_cast<int>(se);
    if (seIdx < 0 || seIdx >= static_cast<int>(SE::Count)) return;

    int handle = seHandles_[seIdx];
    if (handle >= 0) {
        volumeMultiplier *= gSeSpecs[static_cast<size_t>(seIdx)].volumeScale;
        float vol = GetEffectiveSEVolume(volumeMultiplier);
        Audio::Play(handle, false, vol);
    }
}

void SoundManager::StopSE(SE se) {
    int seIdx = static_cast<int>(se);
    if (seIdx < 0 || seIdx >= static_cast<int>(SE::Count)) return;

    int handle = seHandles_[seIdx];
    if (handle >= 0) {
        Audio::Stop(handle);
    }
}

void SoundManager::StopAllSE() {
    for (int i = 0; i < static_cast<int>(SE::Count); ++i) {
        int handle = seHandles_[i];
        if (handle >= 0) {
            Audio::Stop(handle);
        }
    }
}

void SoundManager::StopAll() {
    StopBGM();
    StopAllSE();
}

void SoundManager::Update() {
    if (currentBgmHandle_ >= 0) {
        float currentVol = GetEffectiveBGMVolume();
        if (std::abs(currentVol - lastBgmVolume_) > 0.001f) {
            Audio::SetVolume(currentBgmHandle_, currentVol);
            lastBgmVolume_ = currentVol;
        }
    }
}

