#include "Engine/Scene/RenderSceneExtractor.h"

#include "Engine/Scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>

#include <stdexcept>

namespace Ember {

RenderFrame RenderSceneExtractor::extract(Scene& source) {
	RenderFrame result;
	bool hasPrimaryCamera = false;
	for (auto entity : source.entities()) {
		const auto world = source.worldTransform(entity);
		if (entity.hasComponent<MeshRendererComponent>()) {
			const auto& mesh = entity.getComponent<MeshRendererComponent>();
			result.scene.objects.push_back({world, mesh.mesh, mesh.material});
		}
		if (entity.hasComponent<CameraComponent>()) {
			const auto& camera = entity.getComponent<CameraComponent>();
			if (camera.primary) {
				if (hasPrimaryCamera) throw std::runtime_error("Scene has more than one primary camera");
				hasPrimaryCamera = true;
				const auto position = glm::vec3(world[3]);
				const auto direction = glm::normalize(glm::vec3(world * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f)));
				result.camera.position = position;
				result.camera.target = position + direction;
				result.camera.up = glm::normalize(glm::vec3(world * glm::vec4(0.0f, 1.0f, 0.0f, 0.0f)));
				result.camera.verticalFieldOfView = camera.verticalFieldOfView;
				result.camera.nearPlane = camera.nearPlane;
				result.camera.farPlane = camera.farPlane;
			}
		}
		if (entity.hasComponent<DirectionalLightComponent>()) {
			const auto& light = entity.getComponent<DirectionalLightComponent>();
			const auto direction = glm::normalize(glm::mat3(world) * light.direction);
			result.scene.directionalLights.push_back({direction, light.color, light.intensity});
		}
		if (entity.hasComponent<PointLightComponent>()) {
			const auto& light = entity.getComponent<PointLightComponent>();
			result.scene.pointLights.push_back({glm::vec3(world[3]), light.color, light.intensity, light.range});
		}
	}
	if (!hasPrimaryCamera) throw std::runtime_error("Scene has no primary camera");
	result.scene.validate();
	result.camera.projection(1.0f);
	return result;
}

}
