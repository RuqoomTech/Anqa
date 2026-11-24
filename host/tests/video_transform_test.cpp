// The swapchain's transform rules (#41, video_internal.h): IDENTITY whenever the surface allows
// it, the surface's own otherwise, and a VK_SUBOPTIMAL_KHR only rebuilds a swapchain that does
// follow the surface's rotation. On the phone, landscape showed the frame turned 90 degrees
// without the first rule and rebuilt the swapchain every frame without the second.
#include "check.h"
#include "video_internal.h"

using namespace anqa;

static VkSurfaceCapabilitiesKHR caps(VkSurfaceTransformFlagsKHR supported, VkSurfaceTransformFlagBitsKHR current) {
    VkSurfaceCapabilitiesKHR c{};
    c.supportedTransforms = supported;
    c.currentTransform = current;
    return c;
}

int main() {
    const VkSurfaceTransformFlagsKHR rotations = VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR |
                                                 VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR |
                                                 VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR;
    // A desktop window: only IDENTITY, and that is the current one.
    CHECK_EQ(present_transform(caps(VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR, VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)),
             VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR);
    // Android in landscape: the surface is rotated, but IDENTITY is offered, so the compositor rotates.
    CHECK_EQ(present_transform(caps(VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR | rotations,
                                    VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR)),
             VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR);
    // A surface without IDENTITY keeps its own transform (the only valid choice left).
    CHECK_EQ(present_transform(caps(rotations, VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR)),
             VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR);

    Video v;
    CHECK(rebuild_on_suboptimal(v));  // follows the surface: SUBOPTIMAL means something changed
    v.unrotated = true;
    CHECK(!rebuild_on_suboptimal(v));  // Android reports it every frame for an unrotated swapchain
    return check_result();
}
