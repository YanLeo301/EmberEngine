#include "Engine/Platform/Window.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <iostream>
#include <limits>
#include <stdexcept>

namespace Ember {

Window::Window(std::uint32_t width, std::uint32_t height, const std::string& title) {
	if (width == 0 || height == 0 || width > static_cast<std::uint32_t>((std::numeric_limits<int>::max)()) ||
		height > static_cast<std::uint32_t>((std::numeric_limits<int>::max)())) {
		throw std::invalid_argument("Window dimensions must be positive and fit in an int");
	}
	glfwSetErrorCallback([](int code, const char* message) {
		std::cerr << "GLFW error " << code << ": " << message << '\n';
	});
	if (!glfwInit()) {
		throw std::runtime_error("Failed to initialize GLFW");
	}
	glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
	window = glfwCreateWindow(static_cast<int>(width), static_cast<int>(height), title.c_str(), nullptr, nullptr);
	if (!window) {
		glfwTerminate();
		throw std::runtime_error("Failed to create GLFW window");
	}
	glfwSetWindowAspectRatio(window, static_cast<int>(width), static_cast<int>(height));
	glfwSetWindowUserPointer(window, this);
	glfwSetFramebufferSizeCallback(window, [](GLFWwindow* window, int, int) {
		static_cast<Window*>(glfwGetWindowUserPointer(window))->resized = true;
	});
	glfwSetScrollCallback(window, [](GLFWwindow* window, double, double offsetY) {
		static_cast<Window*>(glfwGetWindowUserPointer(window))->mouse.scroll += offsetY;
	});
}

Window::~Window() {
	if (window) glfwDestroyWindow(window);
	glfwTerminate();
}

bool Window::shouldClose() const { return glfwWindowShouldClose(window) != 0; }
void Window::pollEvents() {
	glfwPollEvents();
	double x = 0.0;
	double y = 0.0;
	glfwGetCursorPos(window, &x, &y);
	const bool held = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
	if (held && dragging) {
		mouse.dragX += x - lastCursorX;
		mouse.dragY += y - lastCursorY;
	}
	dragging = held;
	lastCursorX = x;
	lastCursorY = y;
}

MouseInput Window::takeMouseInput() {
	const auto result = mouse;
	mouse = {};
	return result;
}
bool Window::takeResize() {
	const bool wasResized = resized;
	resized = false;
	return wasResized;
}

}
