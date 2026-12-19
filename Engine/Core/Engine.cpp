#include "Engine/Core/Engine.h"

#include "Engine/Core/OrbitCamera.h"
#include "Engine/Platform/Window.h"
#include "Engine/Renderer/Renderer.h"

#include <stdexcept>

namespace Ember {

Engine::Engine() = default;
Engine::~Engine() { shutdown(); }

void Engine::initialize(const EngineConfig& config) {
	if (window || renderer) throw std::logic_error("Engine is already initialized");
	auto newWindow = std::make_unique<Window>(config.width, config.height, config.title);
	auto newRenderer = std::make_unique<Renderer>(*newWindow);
	window = std::move(newWindow);
	renderer = std::move(newRenderer);
}

void Engine::run(const RenderScene& scene, const Camera& camera) {
	if (!window || !renderer) throw std::logic_error("Engine is not initialized");
	OrbitCamera orbit(camera);
	while (!window->shouldClose()) {
		window->pollEvents();
		const auto input = window->takeMouseInput();
		orbit.apply(input.dragX, input.dragY, input.scroll);
		if (!window->shouldClose()) renderer->render(scene, orbit.current());
	}
}

void Engine::shutdown() noexcept {
	renderer.reset();
	window.reset();
}

}
