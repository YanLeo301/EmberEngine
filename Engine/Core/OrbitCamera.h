#pragma once

#include "Engine/Renderer/Camera.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

namespace Ember {

// Orbits a camera around a pivot; the initial view is kept until the first input arrives.
class OrbitCamera {
public:
	explicit OrbitCamera(const Camera& initial, glm::vec3 pivotPoint = glm::vec3(0.0f))
		: camera(initial), pivot(pivotPoint) {
		const auto offset = camera.position - pivot;
		distance = std::max(glm::length(offset), MinDistance);
		yaw = std::atan2(offset.x, offset.z);
		pitch = glm::length(offset) > 0.0f ? std::asin(std::clamp(offset.y / glm::length(offset), -1.0f, 1.0f)) : 0.0f;
	}

	const Camera& current() const { return camera; }

	// Returns true if the camera changed.
	bool apply(double dragX, double dragY, double scroll) {
		if (dragX == 0.0 && dragY == 0.0 && scroll == 0.0) return false;
		yaw -= static_cast<float>(dragX) * RotateSpeed;
		pitch = std::clamp(pitch + static_cast<float>(dragY) * RotateSpeed, -MaxPitch, MaxPitch);
		distance = std::clamp(distance * std::pow(ZoomFactor, static_cast<float>(scroll)), MinDistance, MaxDistance);
		const float cosPitch = std::cos(pitch);
		camera.position = pivot + distance * glm::vec3(cosPitch * std::sin(yaw), std::sin(pitch), cosPitch * std::cos(yaw));
		camera.target = pivot;
		camera.up = glm::vec3(0.0f, 1.0f, 0.0f);
		return true;
	}

private:
	static constexpr float RotateSpeed = 0.005f;
	static constexpr float ZoomFactor = 0.9f;
	static constexpr float MinDistance = 0.5f;
	static constexpr float MaxDistance = 50.0f;
	static constexpr float MaxPitch = 1.553f;

	Camera camera;
	glm::vec3 pivot;
	float distance = 1.0f;
	float yaw = 0.0f;
	float pitch = 0.0f;
};

}
