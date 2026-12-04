#pragma once

// Precompiled header of the Melaphyre engine library. Every engine .cpp file includes it first.
// Only stable headers belong here: the standard library, glm, and the core engine headers that
// almost every file uses. Never operating-system headers.

#include "Melaphyre/Core/PlatformDetection.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/Assert.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Debug/Instrumentor.h"
