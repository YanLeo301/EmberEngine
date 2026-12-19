#pragma once

#include <glm/glm.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

#include <stdexcept>

namespace Ember {

struct Camera {
	glm::vec3 position{2.6f, 2.1f, 3.2f};
	glm::vec3 target{0.0f, 0.0f, 0.0f};
	glm::vec3 up{0.0f, 1.0f, 0.0f};
	float verticalFieldOfView = glm::radians(45.0f);
	float nearPlane = 0.1f;
	float farPlane = 100.0f;

	glm::mat4 view() const {
		return glm::lookAtRH(position, target, up);
	}

	glm::mat4 projection(float aspectRatio) const {
		if (aspectRatio <= 0.0f || nearPlane <= 0.0f || farPlane <= nearPlane ||
			verticalFieldOfView <= 0.0f || verticalFieldOfView >= 3.14159265f) {
			throw std::invalid_argument("Camera projection parameters are invalid");
		}
		auto result = glm::perspectiveRH_ZO(verticalFieldOfView, aspectRatio, nearPlane, farPlane);
		result[1][1] *= -1.0f;
		return result;
	}
};

}
