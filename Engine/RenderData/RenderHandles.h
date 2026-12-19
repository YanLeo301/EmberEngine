#pragma once

#include <cstdint>

namespace Ember {

struct MeshHandle {
	std::uint32_t value = 0;
	friend constexpr bool operator==(MeshHandle, MeshHandle) = default;
};

struct MaterialHandle {
	std::uint32_t value = 0;
	friend constexpr bool operator==(MaterialHandle, MaterialHandle) = default;
};

inline constexpr MeshHandle BuiltinCubeMesh{1};
inline constexpr MaterialHandle BuiltinVertexColorMaterial{1};

}
