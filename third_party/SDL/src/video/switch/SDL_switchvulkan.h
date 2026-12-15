/*
  Nintendo Switch Vulkan surface support for SDL3.

  The Switch has no Vulkan loader: NVK (danfromtico/mesa-switch) is linked
  statically into the application and exposes entry points through
  vk_icdGetInstanceProcAddr. This file implements the SDL Vulkan hooks over
  that loaderless setup, presenting through VK_NN_vi_surface on the default
  NWindow.
*/

#include "SDL_internal.h"

#ifndef SDL_switchvulkan_h_
#define SDL_switchvulkan_h_

#include "../SDL_sysvideo.h"

#if SDL_VIDEO_DRIVER_SWITCH

bool SWITCH_Vulkan_LoadLibrary(SDL_VideoDevice *_this, const char *path);
void SWITCH_Vulkan_UnloadLibrary(SDL_VideoDevice *_this);
char const *const *SWITCH_Vulkan_GetInstanceExtensions(SDL_VideoDevice *_this, Uint32 *count);
bool SWITCH_Vulkan_CreateSurface(SDL_VideoDevice *_this, SDL_Window *window, VkInstance instance,
                                 const struct VkAllocationCallbacks *allocator, VkSurfaceKHR *surface);
void SWITCH_Vulkan_DestroySurface(SDL_VideoDevice *_this, VkInstance instance, VkSurfaceKHR surface,
                                  const struct VkAllocationCallbacks *allocator);

#endif /* SDL_VIDEO_DRIVER_SWITCH */
#endif /* SDL_switchvulkan_h_ */
