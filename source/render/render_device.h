#pragma once

#include "gs_render_helper.h"

#if defined( OTDU_VULKAN )
#include "vulkan/render_device.h"
#else
static_assert( false, "Unimplemented API/missing preprocessor!" );
#endif
