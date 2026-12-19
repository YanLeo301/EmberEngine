#pragma once

#include <cstdint>
#include <string>

struct GLFWwindow;

namespace Ember {

struct MouseInput {
	double dragX = 0.0;
	double dragY = 0.0;
	double scroll = 0.0;
};

class Window {
public:
	Window(std::uint32_t width, std::uint32_t height, const std::string& title);
	~Window();
	Window(const Window&) = delete;
	Window& operator=(const Window&) = delete;

	GLFWwindow* native() const { return window; }
	bool shouldClose() const;
	void pollEvents();
	bool takeResize();
	// Returns the input accumulated since the last call and resets it.
	MouseInput takeMouseInput();

private:
	GLFWwindow* window = nullptr;
	bool resized = false;
	MouseInput mouse;
	bool dragging = false;
	double lastCursorX = 0.0;
	double lastCursorY = 0.0;
};

}
