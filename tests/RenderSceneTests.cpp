#include "Engine/Scene/RenderSceneExtractor.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/SceneSerializer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

void require(bool condition, const char* message) {
	if (!condition) throw std::runtime_error(message);
}

template <typename Exception = std::exception, typename Function>
void requireThrows(Function&& function, const std::string& messagePart) {
	try {
		function();
	} catch (const Exception& error) {
		if (std::string(error.what()).find(messagePart) != std::string::npos) return;
		throw std::runtime_error("Unexpected error message: " + std::string(error.what()));
	}
	throw std::runtime_error("Expected operation to fail");
}

void requireMatrixNear(const glm::mat4& actual, const glm::mat4& expected, const char* message) {
	for (int column = 0; column < 4; ++column) {
		for (int row = 0; row < 4; ++row) {
			if (std::abs(actual[column][row] - expected[column][row]) > 0.0001f) {
				throw std::runtime_error(message);
			}
		}
	}
}

}

int main() {
	try {
		static_assert(!std::is_same_v<Ember::MeshHandle, Ember::MaterialHandle>);

		Ember::Scene scene;
		auto parent = scene.createEntity("Parent");
		auto child = scene.createEntity("Child");
		auto grandchild = scene.createEntity("Grandchild");
		require(parent.id() != child.id(), "Entities must have distinct stable identifiers");
		require(((parent.id().high >> 12) & 0xF) == 4 && ((parent.id().low >> 62) & 0x3) == 2,
			"Entity identifiers should use the UUIDv4 version and variant bits");
		require(scene.findEntity(parent.id()).isValid(), "An entity ID should resolve in its owning scene");
		require(parent.hasComponent<Ember::NameComponent>() && parent.hasComponent<Ember::TransformComponent>(),
			"New entities should automatically own name and transform components");
		requireThrows<std::logic_error>([&] { parent.addComponent<Ember::NameComponent>(Ember::NameComponent{"Duplicate"}); },
			"already has this component");
		requireThrows<std::logic_error>([&] { parent.removeComponent<Ember::TransformComponent>(); },
			"required for every entity");
		requireThrows<std::logic_error>([&] { child.addComponent<Ember::ParentComponent>(Ember::ParentComponent{parent.id()}); },
			"Scene::setParent");
		requireThrows<std::logic_error>([&] { child.removeComponent<Ember::ParentComponent>(); }, "Scene::setParent");
		requireThrows<std::logic_error>([&] { child.getComponent<Ember::ParentComponent>(); }, "Hierarchy links");

		auto& parentTransform = parent.getComponent<Ember::TransformComponent>();
		parentTransform.position = {1.0f, 2.0f, 3.0f};
		parentTransform.rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
		auto& childTransform = child.getComponent<Ember::TransformComponent>();
		childTransform.position = {1.0f, 0.0f, 0.0f};
		childTransform.rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
		childTransform.scale = {2.0f, 1.0f, 1.0f};
		grandchild.getComponent<Ember::TransformComponent>().position = {0.0f, 1.0f, 0.0f};
		scene.setParent(child, parent);
		scene.setParent(grandchild, child);
		const auto expectedWorld = parentTransform.localMatrix() * childTransform.localMatrix();
		requireMatrixNear(scene.worldTransform(child), expectedWorld,
			"World transforms should compose parent times local for noncommuting rotations");
		requireMatrixNear(scene.worldTransform(grandchild), expectedWorld * grandchild.getComponent<Ember::TransformComponent>().localMatrix(),
			"Nested world transforms should compose each ancestor in order");
		const auto preservedLocal = childTransform.localMatrix();
		require(scene.children(parent).size() == 1 && scene.children(parent).front() == child,
			"Children should be derived from the authoritative parent relationship");
		requireThrows<std::invalid_argument>([&] { scene.setParent(parent, grandchild); }, "hierarchy cycle");

		auto otherParent = scene.createEntity("Other parent");
		scene.setParent(child, otherParent);
		requireMatrixNear(childTransform.localMatrix(), preservedLocal, "Reparenting should preserve the local transform");
		require(scene.children(parent).empty() && scene.children(otherParent).size() == 1,
			"Reparenting should replace the previous parent without changing child identity");
		scene.setParent(child);
		require(scene.children(otherParent).empty(), "An empty parent should detach an entity");
		scene.setParent(child, parent);

		auto cube = scene.createEntity("Cube");
		cube.addComponent<Ember::MeshRendererComponent>();
		cube.addComponent<Ember::PointLightComponent>(Ember::PointLightComponent{{0.8f, 0.7f, 0.6f}, 2.0f, 5.0f});
		auto cameraEntity = scene.createEntity("Camera");
		auto& cameraTransform = cameraEntity.getComponent<Ember::TransformComponent>();
		cameraTransform.position = {0.0f, 0.0f, 5.0f};
		cameraTransform.rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
		cameraEntity.addComponent<Ember::CameraComponent>();
		auto directionalLight = scene.createEntity("Directional light");
		directionalLight.addComponent<Ember::DirectionalLightComponent>();
		const auto frame = Ember::RenderSceneExtractor::extract(scene);
		require(frame.scene.objects.size() == 1 && frame.scene.objects.front().mesh == Ember::BuiltinCubeMesh,
			"Extraction should emit only mesh-renderer objects with their typed handles");
		require(frame.scene.directionalLights.size() == 1 && frame.scene.pointLights.size() == 1,
			"Extraction should include transformed directional and point lights");
		require(glm::length(frame.scene.directionalLights.front().direction - glm::vec3(0.0f, -1.0f, 0.0f)) < 0.0001f &&
			glm::length(frame.scene.pointLights.front().color - glm::vec3(0.8f, 0.7f, 0.6f)) < 0.0001f &&
			std::abs(frame.scene.pointLights.front().intensity - 2.0f) < 0.0001f &&
			std::abs(frame.scene.pointLights.front().range - 5.0f) < 0.0001f,
			"Extraction should preserve light direction, color, intensity and range");
		require(glm::length(frame.camera.position - glm::vec3(0.0f, 0.0f, 5.0f)) < 0.0001f &&
			glm::length(frame.camera.up - glm::vec3(-1.0f, 0.0f, 0.0f)) < 0.0001f,
			"Camera extraction should retain the entity world position and orientation");
		frame.scene.validate();

		auto secondCamera = scene.createEntity("Second camera");
		secondCamera.addComponent<Ember::CameraComponent>();
		requireThrows<std::runtime_error>([&] { Ember::RenderSceneExtractor::extract(scene); }, "more than one primary camera");
		secondCamera.removeComponent<Ember::CameraComponent>();
		cameraEntity.removeComponent<Ember::CameraComponent>();
		requireThrows<std::runtime_error>([&] { Ember::RenderSceneExtractor::extract(scene); }, "no primary camera");

		auto loadedScene = Ember::SceneSerializer::load("Scenes/example.yaml");
		require(loadedScene->entities().size() == 4, "The example YAML should load all entities with persisted IDs");
		const auto loadedCube = Ember::RenderSceneExtractor::extract(*loadedScene);
		require(loadedCube.scene.objects.size() == 1 && loadedCube.scene.directionalLights.size() == 1 &&
			loadedCube.scene.pointLights.size() == 1,
			"The YAML example should extract the cube and both supported light types");
		require(glm::length(loadedCube.camera.position - glm::vec3(0.0f, 0.0f, 5.0f)) < 0.0001f,
			"The YAML camera transform should be used for rendering");
		const std::string invalidScene =
			"schema_version: 1\nentities:\n"
			"  - id: not-a-uuid\n"
			"    components:\n      camera: { primary: true }\n";
		requireThrows<std::runtime_error>([&] { Ember::SceneSerializer::deserialize(invalidScene, "invalid.yaml"); },
			"entities[0].id");
		requireThrows<std::runtime_error>([] { Ember::SceneSerializer::load("../outside.yaml"); }, "must not escape");

		auto hierarchicalScene = Ember::SceneSerializer::deserialize(
			"schema_version: 1\nentities:\n"
			"  - id: a1000000-0000-4000-8000-000000000001\n"
			"    name: Parent\n    transform:\n      position: [1.0, 2.0, 3.0]\n      rotation_degrees_xyz: [30.0, 45.0, 60.0]\n"
			"  - id: 9f4b2a1c-6d3e-4a80-9b71-2e5c8f0a1d34\n"
			"    name: Child\n    parent: a1000000-0000-4000-8000-000000000001\n"
			"    transform:\n      position: [1.0, 0.0, 0.0]\n      rotation_degrees_xyz: [0.0, 90.0, 0.0]\n"
			"    components:\n      mesh_renderer: {}\n"
			"  - id: 2a7c1d9e-5b3f-4c60-8a12-6e9f0b4d3c21\n    components:\n      camera: {}\n",
			"nested.yaml");
		auto persistedParent = hierarchicalScene->findEntity({0xa100000000004000ULL, 0x8000000000000001ULL});
		auto persistedChild = hierarchicalScene->findEntity({0x9f4b2a1c6d3e4a80ULL, 0x9b712e5c8f0a1d34ULL});
		require(persistedParent.isValid() && persistedChild.isValid() &&
			hierarchicalScene->children(persistedParent).size() == 1 && hierarchicalScene->children(persistedParent).front() == persistedChild,
			"The loader should restore persisted IDs and parent relationships");
		const auto& loadedRotation = persistedParent.getComponent<Ember::TransformComponent>().rotation;
		const auto expectedRotation = glm::angleAxis(glm::radians(60.0f), glm::vec3(0.0f, 0.0f, 1.0f)) *
			glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f)) *
			glm::angleAxis(glm::radians(30.0f), glm::vec3(1.0f, 0.0f, 0.0f));
		requireMatrixNear(glm::mat4_cast(loadedRotation), glm::mat4_cast(expectedRotation),
			"YAML Euler angles should use intrinsic XYZ rotation order");
		requireMatrixNear(hierarchicalScene->worldTransform(persistedChild),
			persistedParent.getComponent<Ember::TransformComponent>().localMatrix() *
			persistedChild.getComponent<Ember::TransformComponent>().localMatrix(),
			"The loader should preserve local transforms under parent-world composition");
		const std::string duplicateIds =
			"schema_version: 1\nentities:\n"
			"  - id: 2a7c1d9e-5b3f-4c60-8a12-6e9f0b4d3c21\n    components: { camera: { primary: true } }\n"
			"  - id: 2a7c1d9e-5b3f-4c60-8a12-6e9f0b4d3c21\n";
		requireThrows<std::runtime_error>([&] { Ember::SceneSerializer::deserialize(duplicateIds, "duplicate.yaml"); },
			"duplicate entity UUID");
		const std::string invalidParent =
			"schema_version: 1\nentities:\n"
			"  - id: a1000000-0000-4000-8000-000000000001\n    parent: 3a7c1d9e-5b3f-4c60-8a12-6e9f0b4d3c21\n"
			"  - id: 2a7c1d9e-5b3f-4c60-8a12-6e9f0b4d3c21\n    components: { camera: { primary: true } }\n";
		requireThrows<std::runtime_error>([&] { Ember::SceneSerializer::deserialize(invalidParent, "parent.yaml"); },
			"unknown entity UUID");

		scene.destroyEntity(parent);
		require(!parent.isValid() && !child.isValid() && !grandchild.isValid(),
			"Destroying an entity should invalidate its handle and all descendant handles");
		requireThrows<std::logic_error>([&] { child.getComponent<Ember::TransformComponent>(); }, "invalid entity");
		require(scene.entities().size() == 5, "Subtree destruction should preserve unrelated entities");

		Ember::RenderScene invalidRenderScene;
		invalidRenderScene.objects.push_back({glm::mat4(1.0f), {}, Ember::BuiltinVertexColorMaterial});
		requireThrows<std::invalid_argument>([&] { invalidRenderScene.validate(); }, "object 0 has no mesh handle");
		Ember::RenderScene invalidMaterialScene;
		invalidMaterialScene.objects.push_back({glm::mat4(1.0f), Ember::BuiltinCubeMesh, {}});
		requireThrows<std::invalid_argument>([&] { invalidMaterialScene.validate(); }, "object 0 has no material handle");

		Ember::RenderScene tooManyDirectionalLights;
		tooManyDirectionalLights.directionalLights.resize(Ember::MaxDirectionalLights + 1);
		requireThrows<std::invalid_argument>([&] { tooManyDirectionalLights.validate(); }, "at most 1 directional light");
		Ember::RenderScene tooManyPointLights;
		tooManyPointLights.pointLights.resize(Ember::MaxPointLights + 1);
		requireThrows<std::invalid_argument>([&] { tooManyPointLights.validate(); }, "at most 8 point lights");
		Ember::RenderScene invalidDirectionalLight;
		invalidDirectionalLight.directionalLights.push_back({glm::vec3(0.0f), glm::vec3(1.0f), 1.0f});
		requireThrows<std::invalid_argument>([&] { invalidDirectionalLight.validate(); }, "directional light 0 has invalid values");
		Ember::RenderScene invalidPointLight;
		invalidPointLight.pointLights.push_back({glm::vec3(0.0f), glm::vec3(1.0f), 1.0f, 0.0f});
		requireThrows<std::invalid_argument>([&] { invalidPointLight.validate(); }, "point light 0 has invalid values");

		std::cout << "Scene and render extraction tests passed\n";
		return 0;
	} catch (const std::exception& error) {
		std::cerr << "Scene and render extraction tests failed: " << error.what() << '\n';
		return 1;
	}
}
