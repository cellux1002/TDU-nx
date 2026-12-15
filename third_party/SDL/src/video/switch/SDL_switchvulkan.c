/*
  Nintendo Switch Vulkan surface support for SDL3 (loaderless NVK).

  The Switch has no Vulkan loader and no libvulkan.so: NVK (danfromtico/mesa-switch)
  is linked statically into the application and resolves entry points through
  vk_icdGetInstanceProcAddr. So SDL's "load a loader library" step is a no-op, and
  the surface is created by asking the already-created VkInstance for
  vkCreateViSurfaceNN directly.
*/

#include "SDL_internal.h"

#if SDL_VIDEO_DRIVER_SWITCH

#include "SDL_switchvulkan.h"

#include <switch.h>

#include "../SDL_vulkan_internal.h"
#include "../khronos/vulkan/vulkan_vi.h"

/* SDL's bundled vulkan_core.h predates VK_NN_vi_surface; the structure type is
   not in the registry. Value taken from mesa-switch's vulkan_core.h. */
#ifndef VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN
#define VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN 1000062000
#endif

/* Loaderless: entry points are exported by the statically-linked driver. */
extern PFN_vkVoidFunction vk_icdGetInstanceProcAddr(VkInstance instance, const char *pName);

static const char *const SWITCH_Vulkan_Extensions[] = {
    VK_KHR_SURFACE_EXTENSION_NAME,
    VK_NN_VI_SURFACE_EXTENSION_NAME,
};

bool SWITCH_Vulkan_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    (void)_this;
    (void)path;
    /* No loader to load on Horizon. */
    return true;
}

void SWITCH_Vulkan_UnloadLibrary(SDL_VideoDevice *_this)
{
    (void)_this;
}

char const *const *SWITCH_Vulkan_GetInstanceExtensions(SDL_VideoDevice *_this, Uint32 *count)
{
    (void)_this;
    *count = SDL_arraysize(SWITCH_Vulkan_Extensions);
    return SWITCH_Vulkan_Extensions;
}

bool SWITCH_Vulkan_CreateSurface(SDL_VideoDevice *_this, SDL_Window *window, VkInstance instance,
                                 const struct VkAllocationCallbacks *allocator, VkSurfaceKHR *surface)
{
    (void)_this;
    (void)window;

    PFN_vkCreateViSurfaceNN createViSurface =
        (PFN_vkCreateViSurfaceNN)vk_icdGetInstanceProcAddr(instance, "vkCreateViSurfaceNN");
    if (createViSurface == NULL) {
        return SDL_SetError("vkCreateViSurfaceNN not available from NVK");
    }

    VkViSurfaceCreateInfoNN createInfo;
    SDL_zero(createInfo);
    createInfo.sType = VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN;
    createInfo.window = nwindowGetDefault();

    VkResult result = createViSurface(instance, &createInfo, allocator, surface);
    if (result != VK_SUCCESS) {
        return SDL_SetError("vkCreateViSurfaceNN failed: %d", (int)result);
    }
    return true;
}

void SWITCH_Vulkan_DestroySurface(SDL_VideoDevice *_this, VkInstance instance, VkSurfaceKHR surface,
                                  const struct VkAllocationCallbacks *allocator)
{
    (void)_this;
    PFN_vkDestroySurfaceKHR destroySurface =
        (PFN_vkDestroySurfaceKHR)vk_icdGetInstanceProcAddr(instance, "vkDestroySurfaceKHR");
    if (destroySurface != NULL) {
        destroySurface(instance, surface, allocator);
    }
}

#endif /* SDL_VIDEO_DRIVER_SWITCH */
