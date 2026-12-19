#include "Engine/Renderer/Renderer.h"

#include "Engine/Platform/Window.h"

#include <glm/gtc/matrix_transform.hpp>

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4100 4189 4324)
#endif
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace Ember {
namespace {

void check(VkResult result, const char* operation) {
	if (result != VK_SUCCESS) {
		throw std::runtime_error(std::string(operation) + " failed (VkResult " + std::to_string(result) + ")");
	}
}

VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT,
	VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
	std::cerr << "Vulkan validation: " << data->pMessage << '\n';
	return VK_FALSE;
}

VkDebugUtilsMessengerCreateInfoEXT debugInfo() {
	VkDebugUtilsMessengerCreateInfoEXT info{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
	info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
	info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
					   VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
	info.pfnUserCallback = debugCallback;
	return info;
}

struct QueueFamilies {
	std::optional<std::uint32_t> graphics;
	std::optional<std::uint32_t> present;
};

struct Vertex {
	glm::vec3 position;
	glm::vec3 color;
	glm::vec3 normal;
};

struct alignas(16) LightingUniform {
	std::array<float, 4> cameraPosition{};
	std::array<float, 4> directionalDirectionIntensity{};
	std::array<float, 4> directionalColor{};
	std::array<std::array<float, 4>, MaxPointLights> pointPositions{};
	std::array<std::array<float, 4>, MaxPointLights> pointColors{};
	std::array<std::uint32_t, 4> counts{};
};
static_assert(sizeof(LightingUniform) == 320);
static_assert(offsetof(LightingUniform, directionalDirectionIntensity) == 16);
static_assert(offsetof(LightingUniform, directionalColor) == 32);
static_assert(offsetof(LightingUniform, pointPositions) == 48);
static_assert(offsetof(LightingUniform, pointColors) == 176);
static_assert(offsetof(LightingUniform, counts) == 304);

struct TransformData {
	glm::mat4 mvp;
	glm::mat4 model;
};
static_assert(sizeof(TransformData) == 128);

std::vector<char> readShader(const char* name) {
	const auto path = std::string(EMBER_SHADER_DIR) + "/" + name;
	std::ifstream file(path, std::ios::ate | std::ios::binary);
	if (!file) throw std::runtime_error("Failed to open compiled shader: " + path);
	const auto size = file.tellg();
	if (size <= 0 || size % 4 != 0) throw std::runtime_error("Compiled shader has an invalid size: " + path);
	std::vector<char> bytes(static_cast<std::size_t>(size));
	file.seekg(0);
	if (!file.read(bytes.data(), size)) throw std::runtime_error("Failed to read compiled shader: " + path);
	return bytes;
}

QueueFamilies findQueues(VkPhysicalDevice device, VkSurfaceKHR surface) {
	std::uint32_t count = 0;
	vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
	std::vector<VkQueueFamilyProperties> properties(count);
	vkGetPhysicalDeviceQueueFamilyProperties(device, &count, properties.data());
	QueueFamilies result;
	for (std::uint32_t i = 0; i < count; ++i) {
		if (properties[i].queueCount == 0) continue;
		if (properties[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) result.graphics = i;
		VkBool32 supported = VK_FALSE;
		check(vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &supported), "Query surface support");
		if (supported) result.present = i;
		if (result.graphics && result.present) break;
	}
	return result;
}

bool supportsSwapchain(VkPhysicalDevice device) {
	std::uint32_t count = 0;
	check(vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr), "Enumerate device extensions");
	std::vector<VkExtensionProperties> extensions(count);
	check(vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data()), "Enumerate device extensions");
	for (const auto& extension : extensions) {
		if (std::string(extension.extensionName) == VK_KHR_SWAPCHAIN_EXTENSION_NAME) return true;
	}
	return false;
}

}

struct Renderer::Impl {
	explicit Impl(Window& owner) : window(owner) {}
	~Impl() { cleanup(); }

	Window& window;
	VkInstance instance = VK_NULL_HANDLE;
	VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
	VkSurfaceKHR surface = VK_NULL_HANDLE;
	VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
	VkDevice device = VK_NULL_HANDLE;
	VmaAllocator allocator = VK_NULL_HANDLE;
	VkQueue graphicsQueue = VK_NULL_HANDLE;
	VkQueue presentQueue = VK_NULL_HANDLE;
	QueueFamilies queues;
	VkSwapchainKHR swapchain = VK_NULL_HANDLE;
	VkFormat format = VK_FORMAT_UNDEFINED;
	VkExtent2D extent{};
	std::vector<VkImage> images;
	std::vector<VkImageView> views;
	std::vector<VkSemaphore> renderFinished;
	VkFormat depthFormat = VK_FORMAT_D32_SFLOAT;
	VkImage depthImage = VK_NULL_HANDLE;
	VmaAllocation depthAllocation = VK_NULL_HANDLE;
	VkImageView depthView = VK_NULL_HANDLE;
	VkImageLayout depthLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	VkBuffer vertexBuffer = VK_NULL_HANDLE;
	VmaAllocation vertexAllocation = VK_NULL_HANDLE;
	VkBuffer indexBuffer = VK_NULL_HANDLE;
	VmaAllocation indexAllocation = VK_NULL_HANDLE;
	VkBuffer lightingBuffer = VK_NULL_HANDLE;
	VmaAllocation lightingAllocation = VK_NULL_HANDLE;
	VkDescriptorSetLayout lightingSetLayout = VK_NULL_HANDLE;
	VkDescriptorPool lightingDescriptorPool = VK_NULL_HANDLE;
	VkDescriptorSet lightingDescriptorSet = VK_NULL_HANDLE;
	std::uint32_t indexCount = 0;
	VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
	VkPipeline pipeline = VK_NULL_HANDLE;
	VkCommandPool commandPool = VK_NULL_HANDLE;
	VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
	VkSemaphore imageAvailable = VK_NULL_HANDLE;
	VkFence inFlight = VK_NULL_HANDLE;

	void initialize();
	void createInstance();
	void createDevice();
	void createGeometry();
	void createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buffer, VmaAllocation& allocation);
	void createDepthResources();
	void createLightingResources();
	void updateLighting(const RenderScene& scene, const Camera& camera);
	void createGraphicsPipeline();
	VkShaderModule createShaderModule(const std::vector<char>& code);
	bool createSwapchain();
	void destroySwapchain() noexcept;
	void destroyDepthResources() noexcept;
	void destroyPipeline() noexcept;
	void cleanup() noexcept;
	void drawFrame(const RenderScene& scene, const Camera& camera);
	void record(std::uint32_t imageIndex, const RenderScene& scene, const Camera& camera);
};

void Renderer::Impl::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buffer, VmaAllocation& allocation) {
	VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
	info.size = size;
	info.usage = usage;
	info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	VmaAllocationCreateInfo allocationInfo{};
	allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
	allocationInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
	allocationInfo.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
	check(vmaCreateBuffer(allocator, &info, &allocationInfo, &buffer, &allocation, nullptr), "Create geometry buffer");
}

void Renderer::Impl::createLightingResources() {
	VkDescriptorSetLayoutBinding binding{};
	binding.binding = 0;
	binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	binding.descriptorCount = 1;
	binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
	layoutInfo.bindingCount = 1;
	layoutInfo.pBindings = &binding;
	check(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &lightingSetLayout), "Create lighting descriptor set layout");

	VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1};
	VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
	poolInfo.maxSets = 1;
	poolInfo.poolSizeCount = 1;
	poolInfo.pPoolSizes = &poolSize;
	check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &lightingDescriptorPool), "Create lighting descriptor pool");

	VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
	allocateInfo.descriptorPool = lightingDescriptorPool;
	allocateInfo.descriptorSetCount = 1;
	allocateInfo.pSetLayouts = &lightingSetLayout;
	check(vkAllocateDescriptorSets(device, &allocateInfo, &lightingDescriptorSet), "Allocate lighting descriptor set");

	createBuffer(sizeof(LightingUniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, lightingBuffer, lightingAllocation);
	VkDescriptorBufferInfo bufferInfo{};
	bufferInfo.buffer = lightingBuffer;
	bufferInfo.offset = 0;
	bufferInfo.range = sizeof(LightingUniform);
	VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
	write.dstSet = lightingDescriptorSet;
	write.dstBinding = 0;
	write.descriptorCount = 1;
	write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	write.pBufferInfo = &bufferInfo;
	vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
}

void Renderer::Impl::updateLighting(const RenderScene& scene, const Camera& camera) {
	LightingUniform data{};
	data.cameraPosition = {camera.position.x, camera.position.y, camera.position.z, 1.0f};
	data.counts[0] = static_cast<std::uint32_t>(scene.directionalLights.size());
	data.counts[1] = static_cast<std::uint32_t>(scene.pointLights.size());
	if (!scene.directionalLights.empty()) {
		const auto& light = scene.directionalLights.front();
		const auto direction = glm::normalize(light.direction);
		data.directionalDirectionIntensity = {direction.x, direction.y, direction.z, light.intensity};
		data.directionalColor = {light.color.x, light.color.y, light.color.z, 0.0f};
	}
	for (std::size_t index = 0; index < scene.pointLights.size(); ++index) {
		const auto& light = scene.pointLights[index];
		data.pointPositions[index] = {light.position.x, light.position.y, light.position.z, light.range};
		data.pointColors[index] = {light.color.x, light.color.y, light.color.z, light.intensity};
	}
	void* mapped = nullptr;
	check(vmaMapMemory(allocator, lightingAllocation, &mapped), "Map lighting uniform buffer");
	std::memcpy(mapped, &data, sizeof(data));
	vmaUnmapMemory(allocator, lightingAllocation);
}

void Renderer::Impl::createGeometry() {
	constexpr float n = -0.5f;
	constexpr float p = 0.5f;
	const std::array<Vertex, 24> vertices{{
		{{n,n,p},{0.3f,0.3f,0.3f},{0.0f,0.0f,1.0f}}, {{p,n,p},{0.3f,0.3f,0.3f},{0.0f,0.0f,1.0f}}, {{p,p,p},{0.3f,0.3f,0.3f},{0.0f,0.0f,1.0f}}, {{n,p,p},{0.3f,0.3f,0.3f},{0.0f,0.0f,1.0f}},
		{{p,n,n},{0.25f,0.85f,0.35f},{0.0f,0.0f,-1.0f}}, {{n,n,n},{0.25f,0.85f,0.35f},{0.0f,0.0f,-1.0f}}, {{n,p,n},{0.25f,0.85f,0.35f},{0.0f,0.0f,-1.0f}}, {{p,p,n},{0.25f,0.85f,0.35f},{0.0f,0.0f,-1.0f}},
		{{p,n,p},{0.25f,0.55f,1.0f},{1.0f,0.0f,0.0f}}, {{p,n,n},{0.25f,0.55f,1.0f},{1.0f,0.0f,0.0f}}, {{p,p,n},{0.25f,0.55f,1.0f},{1.0f,0.0f,0.0f}}, {{p,p,p},{0.25f,0.55f,1.0f},{1.0f,0.0f,0.0f}},
		{{n,n,n},{1.0f,0.8f,0.2f},{-1.0f,0.0f,0.0f}}, {{n,n,p},{1.0f,0.8f,0.2f},{-1.0f,0.0f,0.0f}}, {{n,p,p},{1.0f,0.8f,0.2f},{-1.0f,0.0f,0.0f}}, {{n,p,n},{1.0f,0.8f,0.2f},{-1.0f,0.0f,0.0f}},
		{{n,p,p},{0.9f,0.35f,0.95f},{0.0f,1.0f,0.0f}}, {{p,p,p},{0.9f,0.35f,0.95f},{0.0f,1.0f,0.0f}}, {{p,p,n},{0.9f,0.35f,0.95f},{0.0f,1.0f,0.0f}}, {{n,p,n},{0.9f,0.35f,0.95f},{0.0f,1.0f,0.0f}},
		{{n,n,n},{0.2f,0.9f,0.9f},{0.0f,-1.0f,0.0f}}, {{p,n,n},{0.2f,0.9f,0.9f},{0.0f,-1.0f,0.0f}}, {{p,n,p},{0.2f,0.9f,0.9f},{0.0f,-1.0f,0.0f}}, {{n,n,p},{0.2f,0.9f,0.9f},{0.0f,-1.0f,0.0f}}
	}};
	std::array<std::uint32_t, 36> indices{};
	for (std::uint32_t face = 0; face < 6; ++face) {
		const std::uint32_t vertex = face * 4;
		const std::uint32_t index = face * 6;
		indices[index + 0] = vertex + 0;
		indices[index + 1] = vertex + 1;
		indices[index + 2] = vertex + 2;
		indices[index + 3] = vertex + 2;
		indices[index + 4] = vertex + 3;
		indices[index + 5] = vertex + 0;
	}
	createBuffer(sizeof(vertices), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, vertexBuffer, vertexAllocation);
	void* mapped = nullptr;
	check(vmaMapMemory(allocator, vertexAllocation, &mapped), "Map vertex buffer memory");
	std::memcpy(mapped, vertices.data(), sizeof(vertices));
	vmaUnmapMemory(allocator, vertexAllocation);
	createBuffer(sizeof(indices), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, indexBuffer, indexAllocation);
	check(vmaMapMemory(allocator, indexAllocation, &mapped), "Map index buffer memory");
	std::memcpy(mapped, indices.data(), sizeof(indices));
	vmaUnmapMemory(allocator, indexAllocation);
	indexCount = static_cast<std::uint32_t>(indices.size());
}

VkShaderModule Renderer::Impl::createShaderModule(const std::vector<char>& code) {
	VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
	info.codeSize = code.size();
	info.pCode = reinterpret_cast<const std::uint32_t*>(code.data());
	VkShaderModule module = VK_NULL_HANDLE;
	check(vkCreateShaderModule(device, &info, nullptr, &module), "Create shader module");
	return module;
}

void Renderer::Impl::createDepthResources() {
	const std::array<VkFormat, 3> candidates{{VK_FORMAT_D32_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D16_UNORM}};
	VkFormatProperties properties{};
	bool found = false;
	for (auto candidate : candidates) {
		vkGetPhysicalDeviceFormatProperties(physicalDevice, candidate, &properties);
		if (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
			depthFormat = candidate;
			found = true;
			break;
		}
	}
	if (!found) throw std::runtime_error("No supported depth attachment format is available");
	VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.extent = {extent.width, extent.height, 1};
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = 1;
	imageInfo.format = depthFormat;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	imageInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	VmaAllocationCreateInfo allocationInfo{};
	allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
	allocationInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
	check(vmaCreateImage(allocator, &imageInfo, &allocationInfo, &depthImage, &depthAllocation, nullptr), "Create depth image");
	VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
	viewInfo.image = depthImage;
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
	viewInfo.format = depthFormat;
	viewInfo.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
	check(vkCreateImageView(device, &viewInfo, nullptr, &depthView), "Create depth image view");
	depthLayout = VK_IMAGE_LAYOUT_UNDEFINED;
}

void Renderer::Impl::createGraphicsPipeline() {
	const auto vertexCode = readShader("cube.vert.spv");
	const auto fragmentCode = readShader("cube.frag.spv");
	const VkShaderModule vertexShader = createShaderModule(vertexCode);
	VkShaderModule fragmentShader = VK_NULL_HANDLE;
	try {
		fragmentShader = createShaderModule(fragmentCode);
		VkPushConstantRange pushConstant{};
		pushConstant.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
		pushConstant.offset = 0;
		pushConstant.size = sizeof(TransformData);
		VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
		layoutInfo.setLayoutCount = 1;
		layoutInfo.pSetLayouts = &lightingSetLayout;
		layoutInfo.pushConstantRangeCount = 1;
		layoutInfo.pPushConstantRanges = &pushConstant;
		check(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &pipelineLayout), "Create graphics pipeline layout");
		const VkPipelineShaderStageCreateInfo stages[] = {
			{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertexShader, "main", nullptr},
			{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragmentShader, "main", nullptr}
		};
		const VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
		const VkVertexInputAttributeDescription attributes[] = {
			{0, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<std::uint32_t>(offsetof(Vertex, position))},
			{1, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<std::uint32_t>(offsetof(Vertex, color))},
			{2, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<std::uint32_t>(offsetof(Vertex, normal))}
		};
		VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
		vertexInput.vertexBindingDescriptionCount = 1;
		vertexInput.pVertexBindingDescriptions = &binding;
		vertexInput.vertexAttributeDescriptionCount = 3;
		vertexInput.pVertexAttributeDescriptions = attributes;
		VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
		assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
		VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
		viewport.viewportCount = 1;
		viewport.scissorCount = 1;
		VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
		raster.polygonMode = VK_POLYGON_MODE_FILL;
		raster.cullMode = VK_CULL_MODE_NONE;
		raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
		raster.lineWidth = 1.0f;
		VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
		multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
		VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
		depth.depthTestEnable = VK_TRUE;
		depth.depthWriteEnable = VK_TRUE;
		depth.depthCompareOp = VK_COMPARE_OP_LESS;
		VkPipelineColorBlendAttachmentState blendAttachment{};
		blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
			VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
		VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
		blend.attachmentCount = 1;
		blend.pAttachments = &blendAttachment;
		const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
		VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
		dynamic.dynamicStateCount = 2;
		dynamic.pDynamicStates = dynamicStates;
		VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
		rendering.colorAttachmentCount = 1;
		rendering.pColorAttachmentFormats = &format;
		rendering.depthAttachmentFormat = depthFormat;
		VkGraphicsPipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
		pipelineInfo.pNext = &rendering;
		pipelineInfo.stageCount = 2;
		pipelineInfo.pStages = stages;
		pipelineInfo.pVertexInputState = &vertexInput;
		pipelineInfo.pInputAssemblyState = &assembly;
		pipelineInfo.pViewportState = &viewport;
		pipelineInfo.pRasterizationState = &raster;
		pipelineInfo.pMultisampleState = &multisample;
		pipelineInfo.pDepthStencilState = &depth;
		pipelineInfo.pColorBlendState = &blend;
		pipelineInfo.pDynamicState = &dynamic;
		pipelineInfo.layout = pipelineLayout;
		check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline), "Create cube graphics pipeline");
	} catch (...) {
		vkDestroyShaderModule(device, vertexShader, nullptr);
		if (fragmentShader) vkDestroyShaderModule(device, fragmentShader, nullptr);
		throw;
	}
	vkDestroyShaderModule(device, vertexShader, nullptr);
	vkDestroyShaderModule(device, fragmentShader, nullptr);
}

void Renderer::Impl::createInstance() {
	if (!glfwVulkanSupported()) throw std::runtime_error("GLFW could not find a Vulkan loader or compatible ICD");
	std::uint32_t apiVersion = VK_API_VERSION_1_0;
	const auto enumerateVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
		vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceVersion"));
	if (enumerateVersion) check(enumerateVersion(&apiVersion), "Query Vulkan instance version");
	if (apiVersion < VK_API_VERSION_1_3) throw std::runtime_error("Vulkan 1.3 or newer is required");

	std::uint32_t extensionCount = 0;
	const char** requiredExtensions = glfwGetRequiredInstanceExtensions(&extensionCount);
	if (!requiredExtensions || extensionCount == 0) throw std::runtime_error("GLFW did not provide Vulkan surface extensions");
	std::vector<const char*> extensions(requiredExtensions, requiredExtensions + extensionCount);
	std::vector<const char*> layers;
#ifndef NDEBUG
	std::uint32_t layerCount = 0;
	check(vkEnumerateInstanceLayerProperties(&layerCount, nullptr), "Enumerate instance layers");
	std::vector<VkLayerProperties> availableLayers(layerCount);
	check(vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data()), "Enumerate instance layers");
	const bool validationAvailable = std::any_of(availableLayers.begin(), availableLayers.end(), [](const auto& layer) {
		return std::string(layer.layerName) == "VK_LAYER_KHRONOS_validation";
	});
	if (!validationAvailable) throw std::runtime_error("Debug builds require VK_LAYER_KHRONOS_validation; install the Vulkan SDK");
	layers.push_back("VK_LAYER_KHRONOS_validation");
	extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
#endif
	VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
	app.pApplicationName = "Ember";
	app.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
	app.pEngineName = "Ember";
	app.engineVersion = VK_MAKE_VERSION(0, 1, 0);
	app.apiVersion = VK_API_VERSION_1_3;
	VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
	info.pApplicationInfo = &app;
	info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
	info.ppEnabledExtensionNames = extensions.data();
	info.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
	info.ppEnabledLayerNames = layers.data();
#ifndef NDEBUG
	auto debug = debugInfo();
	info.pNext = &debug;
#endif
	check(vkCreateInstance(&info, nullptr, &instance), "Create Vulkan instance");
#ifndef NDEBUG
	const auto createMessenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
		vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
	if (!createMessenger) throw std::runtime_error("VK_EXT_debug_utils is unavailable");
	check(createMessenger(instance, &debug, nullptr, &messenger), "Create debug messenger");
#endif
}

void Renderer::Impl::createDevice() {
	std::uint32_t count = 0;
	check(vkEnumeratePhysicalDevices(instance, &count, nullptr), "Enumerate physical devices");
	if (!count) throw std::runtime_error("No Vulkan physical devices found");
	std::vector<VkPhysicalDevice> devices(count);
	check(vkEnumeratePhysicalDevices(instance, &count, devices.data()), "Enumerate physical devices");
	for (auto candidate : devices) {
		VkPhysicalDeviceProperties properties{};
		vkGetPhysicalDeviceProperties(candidate, &properties);
		if (properties.apiVersion < VK_API_VERSION_1_3 || !supportsSwapchain(candidate)) continue;
		const auto candidateQueues = findQueues(candidate, surface);
		if (!candidateQueues.graphics || !candidateQueues.present) continue;
		VkPhysicalDeviceVulkan13Features features13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
		VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
		features.pNext = &features13;
		vkGetPhysicalDeviceFeatures2(candidate, &features);
		if (!features13.dynamicRendering || !features13.synchronization2) continue;
		std::uint32_t formats = 0, modes = 0;
		check(vkGetPhysicalDeviceSurfaceFormatsKHR(candidate, surface, &formats, nullptr), "Query surface formats");
		check(vkGetPhysicalDeviceSurfacePresentModesKHR(candidate, surface, &modes, nullptr), "Query present modes");
		if (!formats || !modes) continue;
		physicalDevice = candidate;
		queues = candidateQueues;
		break;
	}
	if (!physicalDevice) throw std::runtime_error("No Vulkan 1.3 device supports graphics, presentation, swapchains, dynamic rendering and synchronization2");
	const float priority = 1.0f;
	std::vector<VkDeviceQueueCreateInfo> queueInfos;
	for (auto family : {*queues.graphics, *queues.present}) {
		if (!queueInfos.empty() && queueInfos.front().queueFamilyIndex == family) continue;
		VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
		queueInfo.queueFamilyIndex = family;
		queueInfo.queueCount = 1;
		queueInfo.pQueuePriorities = &priority;
		queueInfos.push_back(queueInfo);
	}
	VkPhysicalDeviceVulkan13Features features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
	features.dynamicRendering = VK_TRUE;
	features.synchronization2 = VK_TRUE;
	const char* extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
	VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
	info.pNext = &features;
	info.queueCreateInfoCount = static_cast<std::uint32_t>(queueInfos.size());
	info.pQueueCreateInfos = queueInfos.data();
	info.enabledExtensionCount = 1;
	info.ppEnabledExtensionNames = extensions;
	check(vkCreateDevice(physicalDevice, &info, nullptr, &device), "Create logical device");
	vkGetDeviceQueue(device, *queues.graphics, 0, &graphicsQueue);
	vkGetDeviceQueue(device, *queues.present, 0, &presentQueue);
}

void Renderer::Impl::initialize() {
	createInstance();
	check(glfwCreateWindowSurface(instance, window.native(), nullptr, &surface), "Create window surface");
	createDevice();
	VmaAllocatorCreateInfo allocatorInfo{};
	allocatorInfo.instance = instance;
	allocatorInfo.physicalDevice = physicalDevice;
	allocatorInfo.device = device;
	allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
	check(vmaCreateAllocator(&allocatorInfo, &allocator), "Create Vulkan memory allocator");
	createLightingResources();
	VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
	poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
	poolInfo.queueFamilyIndex = *queues.graphics;
	check(vkCreateCommandPool(device, &poolInfo, nullptr, &commandPool), "Create command pool");
	VkCommandBufferAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
	allocateInfo.commandPool = commandPool;
	allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	allocateInfo.commandBufferCount = 1;
	check(vkAllocateCommandBuffers(device, &allocateInfo, &commandBuffer), "Allocate command buffer");
	createGeometry();
	VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
	check(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &imageAvailable), "Create acquire semaphore");
	VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
	fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
	check(vkCreateFence(device, &fenceInfo, nullptr, &inFlight), "Create frame fence");
	createSwapchain();
}

bool Renderer::Impl::createSwapchain() {
	int width = 0, height = 0;
	glfwGetFramebufferSize(window.native(), &width, &height);
	while ((width == 0 || height == 0) && !window.shouldClose()) {
		glfwWaitEvents();
		glfwGetFramebufferSize(window.native(), &width, &height);
	}
	if (window.shouldClose()) return false;
	check(vkDeviceWaitIdle(device), "Wait for device before swapchain recreation");
	destroySwapchain();
	VkSurfaceCapabilitiesKHR caps{};
	check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice, surface, &caps), "Query surface capabilities");
	if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) throw std::runtime_error("Surface does not support color attachments");
	std::uint32_t count = 0;
	check(vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &count, nullptr), "Query surface formats");
	if (!count) throw std::runtime_error("Surface has no supported formats");
	std::vector<VkSurfaceFormatKHR> formats(count);
	check(vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &count, formats.data()), "Query surface formats");
	auto chosen = formats.front();
	if (formats.size() == 1 && chosen.format == VK_FORMAT_UNDEFINED) chosen.format = VK_FORMAT_B8G8R8A8_SRGB;
	for (const auto& candidate : formats) {
		if (candidate.format == VK_FORMAT_B8G8R8A8_SRGB && candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
			chosen = candidate;
			break;
		}
	}
	format = chosen.format;
	if (caps.currentExtent.width != (std::numeric_limits<std::uint32_t>::max)()) {
		extent = caps.currentExtent;
	} else {
		extent.width = std::clamp(static_cast<std::uint32_t>(width), caps.minImageExtent.width, caps.maxImageExtent.width);
		extent.height = std::clamp(static_cast<std::uint32_t>(height), caps.minImageExtent.height, caps.maxImageExtent.height);
	}
	std::uint32_t imageCount = caps.minImageCount + 1;
	if (caps.maxImageCount > 0) imageCount = (std::min)(imageCount, caps.maxImageCount);
	VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
	for (auto candidate : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
						   VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR}) {
		if (caps.supportedCompositeAlpha & candidate) { alpha = candidate; break; }
	}
	const std::uint32_t familyIndices[] = {*queues.graphics, *queues.present};
	VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
	info.surface = surface;
	info.minImageCount = imageCount;
	info.imageFormat = chosen.format;
	info.imageColorSpace = chosen.colorSpace;
	info.imageExtent = extent;
	info.imageArrayLayers = 1;
	info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
	if (*queues.graphics != *queues.present) {
		info.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
		info.queueFamilyIndexCount = 2;
		info.pQueueFamilyIndices = familyIndices;
	} else {
		info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
	}
	info.preTransform = caps.currentTransform;
	info.compositeAlpha = alpha;
	info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
	info.clipped = VK_TRUE;
	check(vkCreateSwapchainKHR(device, &info, nullptr, &swapchain), "Create swapchain");
	check(vkGetSwapchainImagesKHR(device, swapchain, &imageCount, nullptr), "Query swapchain images");
	images.resize(imageCount);
	check(vkGetSwapchainImagesKHR(device, swapchain, &imageCount, images.data()), "Query swapchain images");
	images.resize(imageCount);
	views.reserve(imageCount);
	renderFinished.reserve(imageCount);
	for (auto image : images) {
		VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
		viewInfo.image = image;
		viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
		viewInfo.format = format;
		viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		VkImageView view = VK_NULL_HANDLE;
		check(vkCreateImageView(device, &viewInfo, nullptr, &view), "Create swapchain image view");
		views.push_back(view);
		VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
		VkSemaphore semaphore = VK_NULL_HANDLE;
		check(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &semaphore), "Create present semaphore");
		renderFinished.push_back(semaphore);
	}
	createDepthResources();
	createGraphicsPipeline();
	window.takeResize();
	return true;
}

void Renderer::Impl::record(std::uint32_t imageIndex, const RenderScene& scene, const Camera& camera) {
	VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
	begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	check(vkBeginCommandBuffer(commandBuffer, &begin), "Begin command buffer");
	VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
	// The acquire semaphore wait must also precede the layout transition itself.
	barrier.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
	barrier.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
	barrier.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
	barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.image = images[imageIndex];
	barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
	VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
	dependency.imageMemoryBarrierCount = 1;
	dependency.pImageMemoryBarriers = &barrier;
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
	VkImageMemoryBarrier2 depthBarrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
	depthBarrier.srcStageMask = depthLayout == VK_IMAGE_LAYOUT_UNDEFINED
		? VK_PIPELINE_STAGE_2_NONE
		: VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
	depthBarrier.srcAccessMask = depthLayout == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	depthBarrier.dstStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT;
	depthBarrier.dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	depthBarrier.oldLayout = depthLayout;
	depthBarrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
	depthBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	depthBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	depthBarrier.image = depthImage;
	depthBarrier.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
	VkDependencyInfo depthDependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
	depthDependency.imageMemoryBarrierCount = 1;
	depthDependency.pImageMemoryBarriers = &depthBarrier;
	vkCmdPipelineBarrier2(commandBuffer, &depthDependency);
	depthLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
	VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
	color.imageView = views[imageIndex];
	color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	color.clearValue.color = {{0.035f, 0.06f, 0.10f, 1.0f}};
	VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
	depth.imageView = depthView;
	depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
	depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	depth.clearValue.depthStencil = {1.0f, 0};
	VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
	rendering.renderArea = {{0, 0}, extent};
	rendering.layerCount = 1;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachments = &color;
	rendering.pDepthAttachment = &depth;
	vkCmdBeginRendering(commandBuffer, &rendering);
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
	const VkViewport viewport{0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
	const VkRect2D scissor{{0, 0}, extent};
	vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
	vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
	const VkDeviceSize offset = 0;
	vkCmdBindVertexBuffers(commandBuffer, 0, 1, &vertexBuffer, &offset);
	vkCmdBindIndexBuffer(commandBuffer, indexBuffer, 0, VK_INDEX_TYPE_UINT32);
	const glm::mat4 viewProjection = camera.projection(
		static_cast<float>(extent.width) / static_cast<float>(extent.height)) * camera.view();
	vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout,
		0, 1, &lightingDescriptorSet, 0, nullptr);
	for (const RenderObject& object : scene.objects) {
		const TransformData transform{viewProjection * object.transform, object.transform};
		vkCmdPushConstants(commandBuffer, pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(transform), &transform);
		vkCmdDrawIndexed(commandBuffer, indexCount, 1, 0, 0, 0);
	}
	vkCmdEndRendering(commandBuffer);
	barrier.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
	barrier.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
	barrier.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
	barrier.dstAccessMask = 0;
	barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
	vkCmdPipelineBarrier2(commandBuffer, &dependency);
	check(vkEndCommandBuffer(commandBuffer), "End command buffer");
}

void Renderer::Impl::drawFrame(const RenderScene& scene, const Camera& camera) {
	scene.validate();
	for (const RenderObject& object : scene.objects) {
		if (object.mesh != BuiltinCubeMesh || object.material != BuiltinVertexColorMaterial) {
			throw std::invalid_argument("The foundation renderer only supports the built-in cube mesh and vertex-color material");
		}
	}
	if (!swapchain) {
		if (!createSwapchain()) return;
	}
	check(vkWaitForFences(device, 1, &inFlight, VK_TRUE, UINT64_MAX), "Wait for frame fence");
	updateLighting(scene, camera);
	std::uint32_t index = 0;
	const VkResult acquired = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, imageAvailable, VK_NULL_HANDLE, &index);
	if (acquired == VK_ERROR_OUT_OF_DATE_KHR) { createSwapchain(); return; }
	if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR) check(acquired, "Acquire swapchain image");
	check(vkResetCommandBuffer(commandBuffer, 0), "Reset command buffer");
	record(index, scene, camera);
	check(vkResetFences(device, 1, &inFlight), "Reset frame fence");
	VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
	wait.semaphore = imageAvailable;
	wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
	VkCommandBufferSubmitInfo command{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
	command.commandBuffer = commandBuffer;
	VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
	// Reacquiring this image ensures its previous presentation has consumed this semaphore.
	signal.semaphore = renderFinished[index];
	signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
	VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
	submit.waitSemaphoreInfoCount = 1;
	submit.pWaitSemaphoreInfos = &wait;
	submit.commandBufferInfoCount = 1;
	submit.pCommandBufferInfos = &command;
	submit.signalSemaphoreInfoCount = 1;
	submit.pSignalSemaphoreInfos = &signal;
	check(vkQueueSubmit2(graphicsQueue, 1, &submit, inFlight), "Submit frame");
	VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
	present.waitSemaphoreCount = 1;
	present.pWaitSemaphores = &renderFinished[index];
	present.swapchainCount = 1;
	present.pSwapchains = &swapchain;
	present.pImageIndices = &index;
	const VkResult result = vkQueuePresentKHR(presentQueue, &present);
	if (result != VK_SUCCESS && result != VK_ERROR_OUT_OF_DATE_KHR && result != VK_SUBOPTIMAL_KHR) check(result, "Present frame");
	if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR || acquired == VK_SUBOPTIMAL_KHR || window.takeResize()) {
		createSwapchain();
	}
}

void Renderer::Impl::destroyPipeline() noexcept {
	if (!device) return;
	if (pipeline) vkDestroyPipeline(device, pipeline, nullptr);
	pipeline = VK_NULL_HANDLE;
	if (pipelineLayout) vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
	pipelineLayout = VK_NULL_HANDLE;
}

void Renderer::Impl::destroyDepthResources() noexcept {
	if (!device) return;
	if (depthView) vkDestroyImageView(device, depthView, nullptr);
	depthView = VK_NULL_HANDLE;
	if (depthImage) vmaDestroyImage(allocator, depthImage, depthAllocation);
	depthImage = VK_NULL_HANDLE;
	depthAllocation = VK_NULL_HANDLE;
	depthLayout = VK_IMAGE_LAYOUT_UNDEFINED;
}

void Renderer::Impl::destroySwapchain() noexcept {
	if (!device) return;
	destroyPipeline();
	destroyDepthResources();
	for (auto semaphore : renderFinished) vkDestroySemaphore(device, semaphore, nullptr);
	renderFinished.clear();
	for (auto view : views) vkDestroyImageView(device, view, nullptr);
	views.clear();
	images.clear();
	if (swapchain) vkDestroySwapchainKHR(device, swapchain, nullptr);
	swapchain = VK_NULL_HANDLE;
}

void Renderer::Impl::cleanup() noexcept {
	if (device) {
		// Presentation can still use swapchain resources after the graphics fence signals.
		const VkResult idle = vkDeviceWaitIdle(device);
		if (idle != VK_SUCCESS) std::cerr << "Vulkan: device idle during shutdown failed (VkResult " << idle << ")\n";
		destroySwapchain();
		if (vertexBuffer) vmaDestroyBuffer(allocator, vertexBuffer, vertexAllocation);
		if (indexBuffer) vmaDestroyBuffer(allocator, indexBuffer, indexAllocation);
		if (lightingBuffer) vmaDestroyBuffer(allocator, lightingBuffer, lightingAllocation);
		if (lightingDescriptorPool) vkDestroyDescriptorPool(device, lightingDescriptorPool, nullptr);
		if (lightingSetLayout) vkDestroyDescriptorSetLayout(device, lightingSetLayout, nullptr);
		if (inFlight) vkDestroyFence(device, inFlight, nullptr);
		if (imageAvailable) vkDestroySemaphore(device, imageAvailable, nullptr);
		if (commandPool) vkDestroyCommandPool(device, commandPool, nullptr);
		if (allocator) vmaDestroyAllocator(allocator);
		vkDestroyDevice(device, nullptr);
	}
	if (surface) vkDestroySurfaceKHR(instance, surface, nullptr);
	if (messenger) {
		const auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
			vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
		if (destroy) destroy(instance, messenger, nullptr);
	}
	if (instance) vkDestroyInstance(instance, nullptr);
}

Renderer::Renderer(Window& window) : impl(std::make_unique<Impl>(window)) { impl->initialize(); }
Renderer::~Renderer() = default;
void Renderer::render(const RenderScene& scene, const Camera& camera) { impl->drawFrame(scene, camera); }

}
