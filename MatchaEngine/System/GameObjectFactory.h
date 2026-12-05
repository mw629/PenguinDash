#pragma once
#include <memory>
#include <string>
#include <unordered_map>
#include "../GameObjects/Object/GameObject.h"
#include "../GameObjects/Object/RenderObject.h"
#include "../GameObjects/Light/DirectionalLight.h"
#include "../GameObjects/Light/PointLight.h"
#include "../GameObjects/Light/SpotLight.h"

class GameObjectFactory {
public:
    static std::shared_ptr<GameObject> Create(const std::string& type) {
        using Creator = std::shared_ptr<GameObject>(*)();
        static const std::unordered_map<std::string, Creator> kCreators = {
            { "RenderObject",     []() -> std::shared_ptr<GameObject> { return std::make_shared<RenderObject>(); } },
            { "DirectionalLight", []() -> std::shared_ptr<GameObject> { return std::make_shared<DirectionalLight>(); } },
            { "PointLight",       []() -> std::shared_ptr<GameObject> { return std::make_shared<PointLight>(); } },
            { "SpotLight",        []() -> std::shared_ptr<GameObject> { return std::make_shared<SpotLight>(); } },
        };
        if (auto it = kCreators.find(type); it != kCreators.end()) {
            return it->second();
        }
        return std::make_shared<GameObject>();
    }
};
