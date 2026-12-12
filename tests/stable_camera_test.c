#include "exe.h"
#include "game/gmath.h"
#include "render/camera.h"
#include "render/city.h"
#include "vfs_host.h"
#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    if (!vfs_mount_default()) {
        puts("SKIP: no data root");
        return 0;
    }
    char error[256];
    if (!exe_init(error, sizeof error) || !camera_init_tables())
        return 1;
    math_init_tables();
    CameraWorld world = {.peds = true, .cars = true};
    CameraPlayer p = {.target_kind = CAM_TARGET_PED,
                      .target = {.x = 100 << 22, .y = 100 << 22, .z = 256 << 16, .w = 8, .h = 8}};
    camera_set_viewport(&p, 854, 480);
    camera_set_stable(true);
    camera_init(&p, &world);
    if (p.vp.zoom != 160) return 1;
    p.target_kind = CAM_TARGET_CAR;
    p.target.speed = 0; /* renderer must react to motion even at zero reported speed */
    int old_pan = 0;
    for (int frame = 0; frame < 240; frame++) {
        int before = p.vp.zoom;
        p.target.x += 14 << 16;
        p.target.angle = (frame * 7) % 1024;
        p.target.z = (frame < 120 ? 256 : 192) << 16;
        camera_update(&p, &world);
        int pan = p.vp.x - p.cam.target_x;
        if (p.vp.zoom > before || before - p.vp.zoom > 2 ||
            p.vp.height + (p.target.z >> 16) != 300 ||
            pan < old_pan || pan - old_pan > 8 || p.vp.y != p.cam.target_y ||
            (p.rect.left + p.rect.right) / 2 != p.cam.target_x) return 1;
        old_pan = pan;
    }
    if (p.vp.zoom != 112 || old_pan < 80 || old_pan > 110) return 1;
    for (int f = 0; f < 45; f++) {
        p.target.x -= 14 << 16;
        camera_update(&p, &world);
    }
    if (p.vp.x >= p.cam.target_x - 70) return 1;
    p.target.speed = 0;
    /* With the lens settled, retain a grace period every tick at speed. */
    for (int f = 0; f < 40; f++) {
        camera_update(&p, &world);
        if (p.vp.zoom != 112) return 1;
    }
    for (int f = 0; f < 300; f++) camera_update(&p, &world);
    if (p.vp.zoom != 160 || p.vp.x != p.cam.target_x) return 1;
    camera_set_fixed_wide(true);
    for (int f = 0; f < 250; f++) camera_update(&p, &world);
    if (p.vp.zoom != 112) return 1;
    p.target.speed = 48;
    for (int f = 0; f < 250; f++) {
        p.target.x += 14 << 16;
        camera_update(&p, &world);
        if (p.vp.zoom != 112 || p.vp.x != p.cam.target_x) return 1;
    }
    /* Follow a descending train through the old zero-depth frame. Run the
       city projection itself with rasterization disabled. */
    render_draw_blocks = render_draw_sprites = false;
    p.target_kind = CAM_TARGET_KIND1;
    bool safe_heights = true;
    for (int fixed = 0; fixed <= 1; fixed++) {
        camera_set_fixed_wide(fixed != 0);
        for (int z = 280; z <= 320; z++) {
            p.target.z = z << 16;
            camera_update(&p, &world);
            render_compute_visible_rect(&p.vp);
            render_copy_camera(&p.vp);
            render_draw_city(NULL, NULL, &p.vp);
            int expected_height = z > 284 ? 16 : 300 - z;
            if (p.vp.height != expected_height) safe_heights = false;
        }
    }
    render_draw_blocks = render_draw_sprites = true;
    if (!safe_heights) return 1;
    p.target_kind = CAM_TARGET_CAR;
    p.target.z = 192 << 16;
    camera_set_stable(false);
    camera_update(&p, &world);
    if (p.vp.zoom == 112 && p.vp.height + (p.target.z >> 16) == 300) return 1;
    puts("PASS: look-ahead, speed easing, stop delay, fixed wide, train projection and Classic camera");
    return 0;
}
