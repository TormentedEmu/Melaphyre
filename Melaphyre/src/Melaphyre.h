#pragma once

// The engine's public API for applications (editor, runtime, tests). Include this from
// application code; engine code includes the specific headers it needs.

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/Assert.h"
#include "Melaphyre/Core/Buffer.h"
#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Core/Input.h"
#include "Melaphyre/Core/KeyCodes.h"
#include "Melaphyre/Core/Layer.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/MouseCodes.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/Timer.h"
#include "Melaphyre/Core/Timestep.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Core/Window.h"

#include "Melaphyre/Events/ApplicationEvent.h"
#include "Melaphyre/Events/Event.h"
#include "Melaphyre/Events/KeyEvent.h"
#include "Melaphyre/Events/MouseEvent.h"

#include "Melaphyre/Math/Geometry.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Math/Projection.h"

#include "Melaphyre/Debug/Instrumentor.h"
