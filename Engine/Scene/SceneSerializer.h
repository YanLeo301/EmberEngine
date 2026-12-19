#pragma once

#include <filesystem>
#include <memory>
#include <string_view>

namespace Ember {

class Scene;

class SceneSerializer {
public:
	static std::unique_ptr<Scene> load(const std::filesystem::path& assetRelativePath);
	static std::unique_ptr<Scene> deserialize(std::string_view yaml, std::string_view source = "<memory>");
};

}
