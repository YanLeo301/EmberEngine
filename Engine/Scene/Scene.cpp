#include "Engine/Scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <functional>
#include <stdexcept>
#include <unordered_set>

namespace Ember {

std::size_t EntityIdHash::operator()(EntityId id) const noexcept {
	const auto high = std::hash<std::uint64_t>{}(id.high);
	const auto low = std::hash<std::uint64_t>{}(id.low);
	return high ^ (low + 0x9e3779b9 + (high << 6) + (high >> 2));
}

glm::mat4 TransformComponent::localMatrix() const {
	return glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(glm::normalize(rotation)) *
		glm::scale(glm::mat4(1.0f), scale);
}

Scene::Scene() {
	std::random_device source;
	std::seed_seq seed{source(), source(), source(), source(), source(), source(), source(), source()};
	idGenerator.seed(seed);
}

EntityId Scene::makeId() {
	EntityId id;
	do {
		id = {idGenerator(), idGenerator()};
		id.high = (id.high & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000004000ULL;
		id.low = (id.low & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;
	} while ((id.high == 0 && id.low == 0) || entitiesById.contains(id));
	return id;
}

Entity Scene::createEntity(std::string name) {
	return createEntityWithId(makeId(), std::move(name));
}

Entity Scene::createEntityWithId(EntityId id, std::string name) {
	if (id.high == 0 && id.low == 0) throw std::invalid_argument("Entity ID must not be zero");
	if (entitiesById.contains(id)) throw std::invalid_argument("Entity ID already exists in this scene");
	const auto handle = registry.create();
	try {
		registry.emplace<NameComponent>(handle, NameComponent{std::move(name)});
		registry.emplace<TransformComponent>(handle);
		entitiesById.emplace(id, handle);
	} catch (...) {
		registry.destroy(handle);
		throw;
	}
	return Entity(this, id);
}

Entity Scene::findEntity(EntityId id) {
	return entitiesById.contains(id) ? Entity(this, id) : Entity{};
}

bool Scene::isValid(Entity entity) const {
	if (entity.scene != this) return false;
	const auto found = entitiesById.find(entity.entityId);
	return found != entitiesById.end() && registry.valid(found->second);
}

entt::entity Scene::resolve(Entity entity) const {
	if (!isValid(entity)) throw std::logic_error("Entity handle is invalid or belongs to another scene");
	return entitiesById.at(entity.entityId);
}

bool Entity::isValid() const {
	return scene && scene->isValid(*this);
}

void Scene::destroyEntity(Entity entity) {
	resolve(entity);
	destroySubtree(entity);
}

void Scene::destroySubtree(Entity entity) {
	for (const auto child : children(entity)) destroySubtree(child);
	const auto handle = resolve(entity);
	entitiesById.erase(entity.entityId);
	registry.destroy(handle);
}

void Scene::setParent(Entity child, Entity parent) {
	resolve(child);
	if (!parent.scene) {
		if (parent.entityId.high != 0 || parent.entityId.low != 0) {
			throw std::invalid_argument("Parent handle is invalid");
		}
		registry.remove<ParentComponent>(resolve(child));
		return;
	}
	resolve(parent);
	if (child == parent) throw std::invalid_argument("An entity cannot be its own parent");

	auto cursor = parent;
	while (cursor.isValid() && cursor.hasComponent<ParentComponent>()) {
		const auto cursorHandle = resolve(cursor);
		cursor = findEntity(registry.get<ParentComponent>(cursorHandle).parent);
		if (!cursor.isValid()) throw std::logic_error("Scene hierarchy contains an invalid parent reference");
		if (cursor == child) throw std::invalid_argument("Parent assignment would create a hierarchy cycle");
	}

	const auto childHandle = resolve(child);
	if (registry.all_of<ParentComponent>(childHandle)) {
		registry.get<ParentComponent>(childHandle).parent = parent.entityId;
	} else {
		registry.emplace<ParentComponent>(childHandle, ParentComponent{parent.entityId});
	}
}

std::vector<Entity> Scene::children(Entity parent) {
	resolve(parent);
	std::vector<Entity> result;
	for (const auto& [id, handle] : entitiesById) {
		if (registry.all_of<ParentComponent>(handle) && registry.get<ParentComponent>(handle).parent == parent.entityId) {
			result.push_back(Entity(this, id));
		}
	}
	std::sort(result.begin(), result.end(), [](const Entity& left, const Entity& right) { return left.id() < right.id(); });
	return result;
}

std::vector<Entity> Scene::entities() {
	std::vector<Entity> result;
	result.reserve(entitiesById.size());
	for (const auto& [id, handle] : entitiesById) {
		if (registry.valid(handle)) result.push_back(Entity(this, id));
	}
	std::sort(result.begin(), result.end(), [](const Entity& left, const Entity& right) { return left.id() < right.id(); });
	return result;
}

glm::mat4 Scene::worldTransform(Entity entity) const {
	resolve(entity);
	std::unordered_set<EntityId, EntityIdHash> visiting;
	std::function<glm::mat4(EntityId)> calculate = [&](EntityId current) -> glm::mat4 {
		const auto found = entitiesById.find(current);
		if (found == entitiesById.end() || !registry.valid(found->second)) {
			throw std::logic_error("Scene hierarchy contains an invalid parent reference");
		}
		if (!visiting.insert(current).second) throw std::logic_error("Scene hierarchy contains a cycle");
		const auto handle = found->second;
		const auto local = registry.get<TransformComponent>(handle).localMatrix();
		if (!registry.all_of<ParentComponent>(handle)) return local;
		return calculate(registry.get<ParentComponent>(handle).parent) * local;
	};
	return calculate(entity.entityId);
}

}
