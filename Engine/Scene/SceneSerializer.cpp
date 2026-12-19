#include "Engine/Scene/SceneSerializer.h"

#include "Engine/Scene/Scene.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

#ifndef EMBER_ASSET_ROOT
#error EMBER_ASSET_ROOT must be defined for scene loading
#endif

namespace Ember {
namespace {

using Node = YAML::Node;

std::string location(std::string_view source, std::string_view context) {
	return std::string(source) + (context.empty() ? std::string{} : ": " + std::string(context));
}

[[noreturn]] void fail(std::string_view source, std::string_view context, std::string_view message) {
	throw std::runtime_error(location(source, context) + ": " + std::string(message));
}

void requireMap(const Node& node, std::string_view source, std::string_view context) {
	if (!node || !node.IsMap()) fail(source, context, "expected a mapping");
}

void requireSequence(const Node& node, std::string_view source, std::string_view context, std::size_t size) {
	if (!node || !node.IsSequence() || node.size() != size) {
		fail(source, context, "expected a sequence of " + std::to_string(size) + " values");
	}
}

std::string readString(const Node& node, std::string_view source, std::string_view context) {
	if (!node || !node.IsScalar()) fail(source, context, "expected a string");
	try {
		return node.as<std::string>();
	} catch (const YAML::Exception& error) {
		fail(source, context, error.what());
	}
}

bool readBool(const Node& node, std::string_view source, std::string_view context) {
	if (!node || !node.IsScalar()) fail(source, context, "expected a boolean");
	try {
		return node.as<bool>();
	} catch (const YAML::Exception& error) {
		fail(source, context, error.what());
	}
}

double readNumber(const Node& node, std::string_view source, std::string_view context) {
	if (!node || !node.IsScalar()) fail(source, context, "expected a number");
	try {
		const auto value = node.as<double>();
		if (!std::isfinite(value) || value > std::numeric_limits<float>::max() || value < -std::numeric_limits<float>::max()) {
			fail(source, context, "number must be finite and representable as a float");
		}
		return value;
	} catch (const YAML::Exception& error) {
		fail(source, context, error.what());
	}
}

float readFloat(const Node& node, std::string_view source, std::string_view context) {
	return static_cast<float>(readNumber(node, source, context));
}

glm::vec3 readVec3(const Node& node, std::string_view source, std::string_view context) {
	requireSequence(node, source, context, 3);
	return {readFloat(node[0], source, std::string(context) + "[0]"),
		readFloat(node[1], source, std::string(context) + "[1]"),
		readFloat(node[2], source, std::string(context) + "[2]")};
}

std::string readRequiredString(const Node& node, const char* key, std::string_view source, std::string_view context) {
	return readString(node[key], source, std::string(context) + "." + key);
}

float readOptionalFloat(const Node& node, const char* key, float fallback, std::string_view source, std::string_view context) {
	return node[key] ? readFloat(node[key], source, std::string(context) + "." + key) : fallback;
}

bool readOptionalBool(const Node& node, const char* key, bool fallback, std::string_view source, std::string_view context) {
	return node[key] ? readBool(node[key], source, std::string(context) + "." + key) : fallback;
}

void rejectUnknownKeys(const Node& node, const std::vector<std::string>& allowed, std::string_view source, std::string_view context) {
	requireMap(node, source, context);
	std::unordered_set<std::string> seen;
	for (const auto& entry : node) {
		const auto key = readString(entry.first, source, context);
		if (!seen.insert(key).second) fail(source, std::string(context) + "." + key, "duplicate field");
		if (std::find(allowed.begin(), allowed.end(), key) == allowed.end()) {
			fail(source, std::string(context) + "." + key, "unknown field");
		}
	}
}

int hexValue(char value) {
	if (value >= '0' && value <= '9') return value - '0';
	if (value >= 'a' && value <= 'f') return value - 'a' + 10;
	if (value >= 'A' && value <= 'F') return value - 'A' + 10;
	return -1;
}

EntityId parseId(const std::string& value, std::string_view source, std::string_view context) {
	if (value.size() != 36 || value[8] != '-' || value[13] != '-' || value[18] != '-' || value[23] != '-') {
		fail(source, context, "expected a UUID in 8-4-4-4-12 form");
	}
	std::string digits;
	digits.reserve(32);
	for (const auto character : value) {
		if (character == '-') continue;
		if (hexValue(character) < 0) fail(source, context, "UUID contains a non-hexadecimal character");
		digits.push_back(character);
	}
	const auto version = hexValue(digits[12]);
	const auto variant = hexValue(digits[16]);
	if (version != 4 || (variant & 0xC) != 0x8) fail(source, context, "expected a UUIDv4 identifier");
	EntityId id{};
	for (std::size_t index = 0; index < digits.size(); ++index) {
		const auto nibble = static_cast<std::uint64_t>(hexValue(digits[index]));
		if (index < 16) id.high = (id.high << 4) | nibble;
		else id.low = (id.low << 4) | nibble;
	}
	return id;
}

std::filesystem::path resolveScenePath(const std::filesystem::path& relativePath, std::string_view source) {
	if (relativePath.empty() || relativePath.is_absolute() || relativePath.has_root_name()) {
		fail(source, "path", "scene path must be relative to the configured asset root");
	}
	const auto normalized = relativePath.lexically_normal();
	for (const auto& part : normalized) {
		if (part == "..") fail(source, "path", "scene path must not escape the configured asset root");
	}
	std::error_code error;
	const auto root = std::filesystem::canonical(std::filesystem::path(EMBER_ASSET_ROOT), error);
	if (error) fail(source, "asset root", error.message());
	const auto file = std::filesystem::canonical(root / normalized, error);
	if (error) fail(source, "path", "cannot resolve scene file '" + (root / normalized).string() + "': " + error.message());
	const auto relative = file.lexically_relative(root);
	if (relative.empty() || *relative.begin() == "..") fail(source, "path", "resolved scene path escapes the configured asset root");
	if (!std::filesystem::is_regular_file(file, error) || error) fail(source, "path", "scene path is not a regular file");
	return file;
}

void parseTransform(const Node& node, Entity entity, std::string_view source, const std::string& context) {
	if (!node) return;
	rejectUnknownKeys(node, {"position", "rotation_degrees_xyz", "scale"}, source, context + ".transform");
	auto& transform = entity.getComponent<TransformComponent>();
	if (node["position"]) transform.position = readVec3(node["position"], source, context + ".transform.position");
	if (node["scale"]) transform.scale = readVec3(node["scale"], source, context + ".transform.scale");
	if (node["rotation_degrees_xyz"]) {
		const auto degrees = readVec3(node["rotation_degrees_xyz"], source, context + ".transform.rotation_degrees_xyz");
		const auto radians = glm::radians(degrees);
		transform.rotation = glm::angleAxis(radians.z, glm::vec3(0.0f, 0.0f, 1.0f)) *
			glm::angleAxis(radians.y, glm::vec3(0.0f, 1.0f, 0.0f)) *
			glm::angleAxis(radians.x, glm::vec3(1.0f, 0.0f, 0.0f));
	}
}

void parseComponents(const Node& components, Entity entity, std::string_view source, const std::string& context, std::size_t& primaryCameraCount) {
	if (!components) return;
	rejectUnknownKeys(components, {"mesh_renderer", "camera", "directional_light", "point_light", "script"}, source, context + ".components");

	if (components["mesh_renderer"]) {
		const auto component = components["mesh_renderer"];
		const auto componentContext = context + ".components.mesh_renderer";
		rejectUnknownKeys(component, {"mesh", "material"}, source, componentContext);
		const auto mesh = component["mesh"] ? readString(component["mesh"], source, componentContext + ".mesh") : "builtin:cube";
		const auto material = component["material"] ? readString(component["material"], source, componentContext + ".material") : "builtin:vertex-color";
		if (mesh != "builtin:cube") fail(source, componentContext + ".mesh", "only builtin:cube is currently supported");
		if (material != "builtin:vertex-color") fail(source, componentContext + ".material", "only builtin:vertex-color is currently supported");
		entity.addComponent<MeshRendererComponent>();
	}

	if (components["camera"]) {
		const auto component = components["camera"];
		const auto componentContext = context + ".components.camera";
		rejectUnknownKeys(component, {"primary", "vertical_field_of_view_degrees", "near_plane", "far_plane"}, source, componentContext);
		CameraComponent camera;
		camera.primary = readOptionalBool(component, "primary", camera.primary, source, componentContext);
		const auto fovDegrees = readOptionalFloat(component, "vertical_field_of_view_degrees",
			glm::degrees(camera.verticalFieldOfView), source, componentContext);
		camera.verticalFieldOfView = glm::radians(fovDegrees);
		camera.nearPlane = readOptionalFloat(component, "near_plane", camera.nearPlane, source, componentContext);
		camera.farPlane = readOptionalFloat(component, "far_plane", camera.farPlane, source, componentContext);
		if (camera.verticalFieldOfView <= 0.0f || camera.verticalFieldOfView >= glm::pi<float>() ||
			camera.nearPlane <= 0.0f || camera.farPlane <= camera.nearPlane) {
			fail(source, componentContext, "camera FOV must be between 0 and 180 degrees and planes must satisfy 0 < near < far");
		}
		if (camera.primary) ++primaryCameraCount;
		entity.addComponent<CameraComponent>(camera);
	}

	if (components["directional_light"]) {
		const auto component = components["directional_light"];
		const auto componentContext = context + ".components.directional_light";
		rejectUnknownKeys(component, {"direction", "color", "intensity"}, source, componentContext);
		DirectionalLightComponent light;
		if (component["direction"]) light.direction = readVec3(component["direction"], source, componentContext + ".direction");
		if (component["color"]) light.color = readVec3(component["color"], source, componentContext + ".color");
		light.intensity = readOptionalFloat(component, "intensity", light.intensity, source, componentContext);
		if (glm::dot(light.direction, light.direction) <= 0.0f || glm::any(glm::lessThan(light.color, glm::vec3(0.0f))) || light.intensity < 0.0f) {
			fail(source, componentContext, "direction must be nonzero and color/intensity must be nonnegative");
		}
		entity.addComponent<DirectionalLightComponent>(light);
	}

	if (components["point_light"]) {
		const auto component = components["point_light"];
		const auto componentContext = context + ".components.point_light";
		rejectUnknownKeys(component, {"color", "intensity", "range"}, source, componentContext);
		PointLightComponent light;
		if (component["color"]) light.color = readVec3(component["color"], source, componentContext + ".color");
		light.intensity = readOptionalFloat(component, "intensity", light.intensity, source, componentContext);
		light.range = readOptionalFloat(component, "range", light.range, source, componentContext);
		if (glm::any(glm::lessThan(light.color, glm::vec3(0.0f))) || light.intensity < 0.0f || light.range <= 0.0f) {
			fail(source, componentContext, "color/intensity must be nonnegative and range must be positive");
		}
		entity.addComponent<PointLightComponent>(light);
	}

	if (components["script"]) {
		const auto component = components["script"];
		const auto componentContext = context + ".components.script";
		rejectUnknownKeys(component, {"source_path"}, source, componentContext);
		const auto scriptPath = std::filesystem::path(readRequiredString(component, "source_path", source, componentContext));
		if (scriptPath.empty() || scriptPath.is_absolute() || scriptPath.has_root_name()) {
			fail(source, componentContext + ".source_path", "script path must be relative to the asset root");
		}
		for (const auto& part : scriptPath.lexically_normal()) {
			if (part == "..") fail(source, componentContext + ".source_path", "script path must not escape the asset root");
		}
		entity.addComponent<ScriptComponent>(ScriptComponent{scriptPath.lexically_normal().generic_string()});
	}
}

std::unique_ptr<Scene> parseScene(const Node& root, std::string_view source) {
	rejectUnknownKeys(root, {"schema_version", "name", "entities"}, source, "scene");
	if (!root["schema_version"] || readNumber(root["schema_version"], source, "schema_version") != 1.0) {
		fail(source, "schema_version", "expected supported schema version 1");
	}
	if (root["name"] && readString(root["name"], source, "name").empty()) fail(source, "name", "scene name must not be empty");
	const auto entitiesNode = root["entities"];
	if (!entitiesNode || !entitiesNode.IsSequence()) fail(source, "entities", "expected a sequence");

	struct PendingEntity {
		Entity entity;
		bool hasParent = false;
		EntityId parent{};
		std::string context;
	};
	std::vector<PendingEntity> pending;
	pending.reserve(entitiesNode.size());
	std::unordered_set<EntityId, EntityIdHash> ids;
	std::size_t primaryCameraCount = 0;
	auto scene = std::make_unique<Scene>();

	for (std::size_t index = 0; index < entitiesNode.size(); ++index) {
		const auto node = entitiesNode[index];
		const auto context = "entities[" + std::to_string(index) + "]";
		rejectUnknownKeys(node, {"id", "name", "parent", "transform", "components"}, source, context);
		const auto id = parseId(readRequiredString(node, "id", source, context), source, context + ".id");
		if (!ids.insert(id).second) fail(source, context + ".id", "duplicate entity UUID");
		const auto name = node["name"] ? readString(node["name"], source, context + ".name") : "Entity";
		if (name.empty()) fail(source, context + ".name", "entity name must not be empty");
		auto entity = scene->createEntityWithId(id, name);
		parseTransform(node["transform"], entity, source, context);
		parseComponents(node["components"], entity, source, context, primaryCameraCount);
		PendingEntity item{entity, false, {}, context};
		if (node["parent"] && !node["parent"].IsNull()) {
			item.hasParent = true;
			item.parent = parseId(readString(node["parent"], source, context + ".parent"), source, context + ".parent");
		}
		pending.push_back(std::move(item));
	}

	for (const auto& item : pending) {
		if (!item.hasParent) continue;
		const auto parent = scene->findEntity(item.parent);
		if (!parent.isValid()) fail(source, item.context + ".parent", "references an unknown entity UUID");
		try {
			scene->setParent(item.entity, parent);
		} catch (const std::exception& error) {
			fail(source, item.context + ".parent", error.what());
		}
	}
	if (primaryCameraCount != 1) {
		fail(source, "entities", "scene must contain exactly one primary camera (found " + std::to_string(primaryCameraCount) + ")");
	}
	return scene;
}

}

std::unique_ptr<Scene> SceneSerializer::load(const std::filesystem::path& assetRelativePath) {
	const auto source = assetRelativePath.generic_string();
	const auto file = resolveScenePath(assetRelativePath, source);
	std::ifstream input(file, std::ios::binary);
	if (!input) throw std::runtime_error(source + ": failed to open scene file '" + file.string() + "'");
	std::ostringstream contents;
	contents << input.rdbuf();
	if (input.bad()) throw std::runtime_error(source + ": failed to read scene file '" + file.string() + "'");
	return deserialize(contents.str(), source);
}

std::unique_ptr<Scene> SceneSerializer::deserialize(std::string_view yaml, std::string_view source) {
	try {
		return parseScene(YAML::Load(std::string(yaml)), source);
	} catch (const YAML::Exception& error) {
		throw std::runtime_error(std::string(source) + ": YAML parse error: " + error.what());
	} catch (const std::exception& error) {
		const auto prefix = std::string(source) + ":";
		if (std::string_view(error.what()).starts_with(prefix)) throw;
		throw std::runtime_error(prefix + " " + error.what());
	}
}

}
