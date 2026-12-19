#pragma once

#include "Engine/Renderer/Camera.h"
#include "Engine/Renderer/RenderScene.h"

namespace Ember {

class Scene;

struct RenderFrame {
	RenderScene scene;
	Camera camera;
};

class RenderSceneExtractor {
public:
	static RenderFrame extract(Scene& source);
};

}
