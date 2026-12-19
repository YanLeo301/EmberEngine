#pragma once

#include "Engine/RenderData/RenderHandles.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstddef>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <unordered_map>
#include <vector>

namespace Ember {

struct EntityId {
	std::uint64_t high = 0;
	std::uint64_t low = 0;
	friend constexpr bool operator==(EntityId, EntityId) = default;
	friend constexpr bool operator<(EntityId left, EntityId right) {
		return left.high < right.high || (left.high == right.high && left.low < right.low);
	}
};

struct EntityIdHash {
	std::size_t operator()(EntityId id) const noexcept;
};

struct NameComponent {
	std::string value;
};

struct TransformComponent {
	glm::vec3 position{0.0f};
	glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
	glm::vec3 scale{1.0f};

	glm::mat4 localMatrix() const;
};

struct ParentComponent {
	EntityId parent;
};

struct MeshRendererComponent {
	MeshHandle mesh = BuiltinCubeMesh;
	MaterialHandle material = BuiltinVertexColorMaterial;
};

struct CameraComponent {
	bool primary = true;
	float verticalFieldOfView = glm::radians(45.0f);
	float nearPlane = 0.1f;
	float farPlane = 100.0f;
};

struct DirectionalLightComponent {
	glm::vec3 direction{0.0f, -1.0f, 0.0f};
	glm::vec3 color{1.0f};
	float intensity = 1.0f;
};

struct PointLightComponent {
	glm::vec3 color{1.0f};
	float intensity = 1.0f;
	float range = 10.0f;
};

struct ScriptComponent {
	std::string sourcePath;
};

class Scene;

class Entity {
public:
	Entity() = default;

	bool isValid() const;
	EntityId id() const { return entityId; }

	template <typename T, typename... Args>
	T& addComponent(Args&&... args);

	template <typename T>
	T& getComponent();

	template <typename T>
	const T& getComponent() const;

	template <typename T>
	bool hasComponent() const;

	template <typename T>
	bool removeComponent();

	friend bool operator==(const Entity&, const Entity&) = default;

private:
	friend class Scene;
	Entity(Scene* owner, EntityId id) : scene(owner), entityId(id) {}

	Scene* scene = nullptr;
	EntityId entityId{};
};

class Scene {
public:
	Scene();
	Scene(const Scene&) = delete;
	Scene& operator=(const Scene&) = delete;
	Scene(Scene&&) = delete;
	Scene& operator=(Scene&&) = delete;

	Entity createEntity(std::string name = "Entity");
	Entity createEntityWithId(EntityId id, std::string name = "Entity");
	Entity findEntity(EntityId id);
	bool isValid(Entity entity) const;
	void destroyEntity(Entity entity);
	void setParent(Entity child, Entity parent = {});
	std::vector<Entity> children(Entity parent);
	std::vector<Entity> entities();
	glm::mat4 worldTransform(Entity entity) const;

	template <typename T, typename... Args>
	T& addComponent(Entity entity, Args&&... args) {
		if constexpr (std::is_same_v<T, ParentComponent>) {
			throw std::logic_error("Use Scene::setParent to change the hierarchy");
		} else {
			const auto handle = resolve(entity);
			if (registry.all_of<T>(handle)) {
				throw std::logic_error("Entity already has this component");
			}
			return registry.emplace<T>(handle, std::forward<Args>(args)...);
		}
	}

	template <typename T>
	T& getComponent(Entity entity) {
		const auto handle = resolve(entity);
		if constexpr (std::is_same_v<T, ParentComponent>) {
			throw std::logic_error("Hierarchy links are managed by Scene::setParent");
		} else {
			return registry.get<T>(handle);
		}
	}

	template <typename T>
	const T& getComponent(Entity entity) const {
		const auto handle = resolve(entity);
		if constexpr (std::is_same_v<T, ParentComponent>) {
			throw std::logic_error("Hierarchy links are managed by Scene::setParent");
		} else {
			return registry.get<T>(handle);
		}
	}

	template <typename T>
	bool hasComponent(Entity entity) const {
		return registry.all_of<T>(resolve(entity));
	}

	template <typename T>
	bool removeComponent(Entity entity) {
		const auto handle = resolve(entity);
		if constexpr (std::is_same_v<T, NameComponent> || std::is_same_v<T, TransformComponent>) {
			throw std::logic_error("Name and transform components are required for every entity");
		} else if constexpr (std::is_same_v<T, ParentComponent>) {
			throw std::logic_error("Use Scene::setParent to change the hierarchy");
		} else {
			return registry.remove<T>(handle) != 0;
		}
	}

private:
	friend class Entity;
	entt::entity resolve(Entity entity) const;
	EntityId makeId();
	void destroySubtree(Entity entity);

	entt::registry registry;
	std::unordered_map<EntityId, entt::entity, EntityIdHash> entitiesById;
	std::mt19937_64 idGenerator;
};

template <typename T, typename... Args>
T& Entity::addComponent(Args&&... args) {
	if (!isValid()) throw std::logic_error("Cannot add a component to an invalid entity");
	return scene->addComponent<T>(*this, std::forward<Args>(args)...);
}

template <typename T>
T& Entity::getComponent() {
	if (!isValid()) throw std::logic_error("Cannot access a component on an invalid entity");
	return scene->getComponent<T>(*this);
}

template <typename T>
const T& Entity::getComponent() const {
	if (!isValid()) throw std::logic_error("Cannot access a component on an invalid entity");
	return scene->getComponent<T>(*this);
}

template <typename T>
bool Entity::hasComponent() const {
	return isValid() && scene->hasComponent<T>(*this);
}

template <typename T>
bool Entity::removeComponent() {
	if (!isValid()) throw std::logic_error("Cannot remove a component from an invalid entity");
	return scene->removeComponent<T>(*this);
}

}
