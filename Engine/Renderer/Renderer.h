#pragma once

#include "Engine/Renderer/Camera.h"
#include "Engine/Renderer/RenderScene.h"

#include <memory>

namespace Ember {

class Window;

class Renderer {
public:
	explicit Renderer(Window& window);
	~Renderer();
	Renderer(const Renderer&) = delete;
	Renderer& operator=(const Renderer&) = delete;

	void render(const RenderScene& scene, const Camera& camera);

private:
	struct Impl;
	std::unique_ptr<Impl> impl;
};

}
