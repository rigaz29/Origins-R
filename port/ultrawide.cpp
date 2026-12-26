/*
 * Origins-R -- the games' camera at the screen's width (display.ultrawide)
 *
 * Both games run on one engine. Its camera has the vertical field of view at +0xF0 and the aspect at +0xF4 (480:272, the
 * PSP's screen), and the projection, the planes that things out of view are left out by, and the near plane's corners
 * each read that aspect. Made wider there, the vertical view stays and the sides are added, and nothing is missing in
 * them. scripts/hooks_coo.json and hooks_gos.json have the lifted code call these one instruction after each read, with
 * the aspect in the register of the name.
 *
 * What is flat (text, meters, menus) goes through a matrix of its own and stays 16:9 in the middle: the backend sees to
 * that (rsx_d3d12_backend_flat_register).
 */
#include "ppu_context.h"
#include "rsx_d3d12_backend.h"

/* The vertex constants the world-to-clip matrix, the flat one and each flat piece's own start at, in both games' programs. */
enum { CAMERA_REG = 0, FLAT_REG = 4, FLAT_LOCAL_REG = 160 };
/* The camera's, in the programs that lay shadows over the scene and in three small ones (k_view_proj in the disc's shaders). */
enum { CAMERA_REG_SHADOW = 52, CAMERA_REG_SMALL = 20 };

extern "C" void origins_wide_start(void)
{
    /* FSR 3.1 / 4.1 (graphics.scaling = fsr3) goes by the camera at any width. */
    rsx_d3d12_backend_camera_register(CAMERA_REG, -1, -1);
    rsx_d3d12_backend_camera_also(CAMERA_REG_SHADOW);
    rsx_d3d12_backend_camera_also(CAMERA_REG_SMALL);
    rsx_d3d12_backend_flat_register(FLAT_REG, FLAT_LOCAL_REG);
}

static void widen(ppu_context* ctx, int reg)
{
    const float r = rsx_d3d12_backend_wide_ratio();
    if (r != 1.0f) ctx->fpr[reg] = (float)ctx->fpr[reg] * r;
}

extern "C" void origins_wide_f1(ppu_context* ctx, uint32_t) { widen(ctx, 1); }
extern "C" void origins_wide_f2(ppu_context* ctx, uint32_t) { widen(ctx, 2); }
extern "C" void origins_wide_f30(ppu_context* ctx, uint32_t) { widen(ctx, 30); }
extern "C" void origins_wide_f31(ppu_context* ctx, uint32_t) { widen(ctx, 31); }
