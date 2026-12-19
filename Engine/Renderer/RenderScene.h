#pragma once

#include "Engine/RenderData/RenderHandles.h"

#include <glm/glm.hpp>

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace Ember {

inline constexpr std::size_t MaxDirectionalLights = 1;
inline constexpr std::size_t MaxPointLights = 8;

struct RenderObject {
	glm::mat4 transform{1.0f};
	MeshHandle mesh = BuiltinCubeMesh;
	MaterialHandle material = BuiltinVertexColorMaterial;
};

struct RenderDirectionalLight {
	glm::vec3 direction{0.0f, -1.0f, 0.0f};
	glm::vec3 color{1.0f};
	float intensity = 1.0f;
};

struct RenderPointLight {
	glm::vec3 position{0.0f};
	glm::vec3 color{1.0f};
	float intensity = 1.0f;
	float range = 10.0f;
};

struct RenderScene {
	std::vector<RenderObject> objects;
	std::vector<RenderDirectionalLight> directionalLights;
	std::vector<RenderPointLight> pointLights;

	void validate() const {
		if (directionalLights.size() > MaxDirectionalLights) {
			throw std::invalid_argument("RenderScene supports at most " + std::to_string(MaxDirectionalLights) + " directional light");
		}
		if (pointLights.size() > MaxPointLights) {
			throw std::invalid_argument("RenderScene supports at most " + std::to_string(MaxPointLights) + " point lights");
		}
		for (std::size_t index = 0; index < objects.size(); ++index) {
			if (objects[index].mesh.value == 0) {
				throw std::invalid_argument("RenderScene object " + std::to_string(index) + " has no mesh handle");
			}
			if (objects[index].material.value == 0) {
				throw std::invalid_argument("RenderScene object " + std::to_string(index) + " has no material handle");
			}
		}
		for (std::size_t index = 0; index < directionalLights.size(); ++index) {
			const auto& light = directionalLights[index];
			const float directionLengthSquared = glm::dot(light.direction, light.direction);
			if (!std::isfinite(light.direction.x) || !std::isfinite(light.direction.y) || !std::isfinite(light.direction.z) ||
				!std::isfinite(directionLengthSquared) || directionLengthSquared <= 0.0f ||
				!std::isfinite(light.color.x) || !std::isfinite(light.color.y) || !std::isfinite(light.color.z) ||
				glm::any(glm::lessThan(light.color, glm::vec3(0.0f))) || !std::isfinite(light.intensity) || light.intensity < 0.0f) {
				throw std::invalid_argument("RenderScene directional light " + std::to_string(index) + " has invalid values");
			}
		}
		for (std::size_t index = 0; index < pointLights.size(); ++index) {
			const auto& light = pointLights[index];
			if (!std::isfinite(light.position.x) || !std::isfinite(light.position.y) || !std::isfinite(light.position.z) ||
				!std::isfinite(light.color.x) || !std::isfinite(light.color.y) || !std::isfinite(light.color.z) ||
				glm::any(glm::lessThan(light.color, glm::vec3(0.0f))) || !std::isfinite(light.intensity) || light.intensity < 0.0f ||
				!std::isfinite(light.range) || light.range <= 0.0f) {
				throw std::invalid_argument("RenderScene point light " + std::to_string(index) + " has invalid values");
			}
		}
	}
};

}
