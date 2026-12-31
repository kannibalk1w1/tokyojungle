/* The camera for a screen that is not 16:9 (post_lift hook in func_001F51D0).
 *
 * The renderer can fill such a window (rsx_vkb_request_wide): it stretches the
 * 1280x720 world over it, so the game's camera must see that much more, or
 * everything would look fat. A wider screen shows more to the sides, a taller
 * one (the Steam Deck's 16:10) more above and below; nothing is cut off.
 * Only cameras that draw the whole frame: not those that draw into a picture.
 */
#include "recomp_bridge.h"
#include "tj_photo.h"

#include <stdint.h>
#ifdef TJ_ENABLE_VULKAN_BRIDGE
#include "rsx_vk_bridge.h"
#endif

void tj_camera_shape(uint32_t camera, double* across, double* up)
{
#ifdef TJ_ENABLE_VULKAN_BRIDGE
    const double shape = rsx_vkb_shape();
    if (vm_read32(camera + 0x8) != 1280 || vm_read32(camera + 0xC) != 720) return;
    const double zoom = tj_photo_zoom();
    if (zoom != 1.0) { *across = (float)(*across * zoom); *up = (float)(*up * zoom); }
    if (shape == 1.0) return;
    if (shape > 1.0) *across = (float)(*across / shape);
    else *up = (float)(*up * shape);
#else
    (void)camera; (void)across; (void)up;
#endif
}
