#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>
#include <iosfwd>
#include <optional>

namespace ef::vk {
// Native HDR10 output. The game keeps drawing its SDR picture into
// runtime-owned stand-in images. The swapchain below it (or Streamline's
// proxy images) is HDR10 PQ, written by an encoding pass at the game's present.

// Startup and F10, caller holds rt->guard. Reads ef-vulkan-hdr.ini and,
// when enabled, installs the Streamline swapchain hooks.
void hdr_configure();
// Interval counters for log_frame. Caller holds rt->guard.
void hdr_report(std::ostream &log);
// Caller holds rt->guard. HDR output is in use for at least one swapchain.
bool hdr_active();
// Any thread. Enabled in ef-vulkan-hdr.ini and not abandoned after a failure
// in this session; no swapchain needs to exist yet.
bool hdr_wanted() noexcept;
// Any thread. Wanted, or a swapchain still depends on this module. When
// false every hook takes the SDR path without locking.
bool hdr_engaged() noexcept;
// Caller holds rt->guard. The image is a live stand-in.
bool hdr_stand_in(VkImage image);
// Device destruction, after the menu surfaces closed. Caller holds rt->guard.
void hdr_close();

// The layer below a swapchain hook.
struct HdrNext {
    PFN_vkCreateSwapchainKHR create{};
    PFN_vkGetSwapchainImagesKHR images{};
    PFN_vkQueuePresentKHR present{};
    PFN_vkDestroySwapchainKHR destroy{};
};

// Streamline's sl.interposer.dll exports. They always forward; the game
// sees stand-ins only when HDR output applies. Called without rt->guard.
VkResult hdr_interposer_create(const HdrNext &next,VkDevice d,const VkSwapchainCreateInfoKHR *ci,
                               const VkAllocationCallbacks *a,VkSwapchainKHR *out);
VkResult hdr_interposer_images(const HdrNext &next,VkDevice d,VkSwapchainKHR chain,uint32_t *count,VkImage *images);
VkResult hdr_interposer_present(const HdrNext &next,VkQueue queue,const VkPresentInfoKHR *info);
void hdr_interposer_destroy(const HdrNext &next,VkDevice d,VkSwapchainKHR chain,const VkAllocationCallbacks *a);
// streamline.cpp: installs the four exports above once. True when all are live.
bool hook_streamline_swapchain() noexcept;
// Tests only, caller holds rt->guard: a fake layer below stands in for
// Streamline's hooks and for a display offering HDR10.
void hdr_assume_layer_for_tests();

// Device-level hooks, called without rt->guard. Nothing returned: not an
// HDR swapchain at this layer, continue with the SDR path.
std::optional<VkResult> hdr_device_create(VkDevice d,const VkSwapchainCreateInfoKHR *ci,
                                          const VkAllocationCallbacks *a,VkSwapchainKHR *out,const char *caller);
std::optional<VkResult> hdr_device_images(VkDevice d,VkSwapchainKHR chain,uint32_t *count,VkImage *images);
bool hdr_device_destroy(VkDevice d,VkSwapchainKHR chain,const VkAllocationCallbacks *a);

enum class HdrRole {
    Sdr,    // not involved: the existing present path
    Game,   // the game's own present of a device-level HDR swapchain: encode
    Lower   // Streamline presents its HDR swapchain: no menu, no capture rows
};
// Caller holds rt->guard.
HdrRole hdr_role(const VkPresentInfoKHR &info);
// Caller holds rt->guard. Paints the menu onto the stand-in, then encodes it
// into the image below. The semaphore to present with, or null on failure.
VkSemaphore hdr_encode(VkQueue queue,const VkPresentInfoKHR &info);
}
