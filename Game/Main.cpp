#include "Engine/Core/Engine.h"

#include "Engine/Scene/RenderSceneExtractor.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/SceneSerializer.h"

#include <exception>
#include <iostream>

int main() {
	try {
		auto scene = Ember::SceneSerializer::load("Scenes/example.yaml");
		const auto frame = Ember::RenderSceneExtractor::extract(*scene);

		Ember::Engine engine;
		engine.initialize({.width = 1280, .height = 720, .title = "Ember"});
		engine.run(frame.scene, frame.camera);
		engine.shutdown();
		return 0;
	} catch (const std::exception& error) {
		std::cerr << "Ember: " << error.what() << '\n';
		return 1;
	}
}
