#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace Ember {

class Window;
class Renderer;
struct Camera;
struct RenderScene;

struct EngineConfig {
	std::uint32_t width = 1280;
	std::uint32_t height = 720;
	std::string title = "Ember";
};

class Engine {
public:
	Engine();
	~Engine();
	Engine(const Engine&) = delete;
	Engine& operator=(const Engine&) = delete;

	void initialize(const EngineConfig& config);
	void run(const RenderScene& scene, const Camera& camera);
	void shutdown() noexcept;

private:
	std::unique_ptr<Window> window;
	std::unique_ptr<Renderer> renderer;
};

}
