#include "atlas.h"
#include "app.h"
#include "settings.h"
#include "game/checkpoint.h"
#include "game/analog.h"
#include "font.h"
#include "game/coll.h"
#include "game/game.h"
#include "game/route.h"
#include "game/trigger.h"
#include "hud/hud.h"
#include "map.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 854, H = 480, TOP = 32, BOTTOM = 446, CX = W/2, CY = (TOP + BOTTOM)/2, DRAWER_W = 248 };
static uint32_t pixels[W * H], previous_pad;
static uint8_t previous[KEY_COUNT], terrain[256][256];
static Font *font;
static bool prefs_loaded, opened, show_player = true, show_target, route_on, mute_until_release;
enum Panel { PLAY, PAUSE, OPTIONS, AUDIO, CONTROLS, DISPLAY, GAMEPLAY, BINDINGS, DIALOGUE, MAP_OPTIONS, CONFIRM_LEAVE, RESTORE_SAVE };
enum PauseItem { PAUSE_RESUME, PAUSE_MAP, PAUSE_DIALOGUE, PAUSE_RESTORE, PAUSE_SAVE, PAUSE_SETTINGS, PAUSE_LEAVE };
static enum Panel panel;
static CheckpointSlot restore;
static CheckpointInfo restore_info[2];
static bool minimap, terrain_ready, from_pause, binding, previous_mouse, previous_right, dragging_map, drag_moved;
static bool save_exit, save_failed, drag_view, pointer_was_inside;
static float previous_pointer_x, previous_pointer_y;

static bool pointer_moved(void)
{
    bool moved = mouse_input.inside && (!pointer_was_inside ||
        mouse_input.x != previous_pointer_x || mouse_input.y != previous_pointer_y);
    pointer_was_inside = mouse_input.inside;
    previous_pointer_x = mouse_input.x;
    previous_pointer_y = mouse_input.y;
    return app_using_mouse() && moved;
}
static int row, dialogue_first;
enum { DIALOGUE_VISIBLE = 8, DIALOGUE_Y = 76, DIALOGUE_PITCH = 40, DIALOGUE_LIST_W = 264 };
static int cx, cy, view_x, view_y, map_sx, map_sy, zoom = 1, waypoint_x = -1, waypoint_y;
static float stick_x, stick_y, drag_x, drag_y, drag_begin_x, drag_begin_y;
static char map_notice[64];
enum { NOTE_LIMIT = 24, MAP_ROWS = 7, MAP_ROW_TOP = 68, MAP_ROW_H = 25 };
typedef struct { uint8_t x, y; } MapNote;
typedef struct { uint8_t count; MapNote points[NOTE_LIMIT]; } MapNotes;
typedef struct { uint16_t section; MapNotes notes; } LevelPlaces;
static LevelPlaces places;
static const char places_file[] = "atlas-level-places.bin";
static const uint32_t note_color = 0xf5f2e9;
/* Road layers are separate nodes. The collision engine treats layer 4 as
   the lowest possible driving surface. Each link masks the reachable layers. */
enum { ROAD_FLOORS = MAP_Z - 1, ROAD_NODES = MAP_W * MAP_H * ROAD_FLOORS, COVERED_ROAD = 8 };
static uint8_t road_layers[MAP_H][MAP_W], visible_floor[MAP_H][MAP_W];
static uint8_t road_links[ROAD_NODES][4];
static int queue[ROAD_NODES], parent[ROAD_NODES], search_nodes;
enum { MISSION_ROUTE, PIN_ROUTE, ROUTE_COUNT };
typedef struct {
    int start, end, length;
    int path[ROAD_NODES];
} AtlasRoute;
static AtlasRoute routes[ROUTE_COUNT];
typedef struct { int x, y, height, node; bool valid; } RoadAnchor;
static RoadAnchor start_anchor, goal_anchors[ROUTE_COUNT];

typedef struct {
    const NavZone *zone;
    int width;
    uint32_t *glyphs;
    int x, y;
} DistrictLabel;
static DistrictLabel labels_cache[NAV_MAX];
static int labels_count;
static bool labels_ready;
static int labels_zoom;
static const uint32_t route_colors[ROUTE_COUNT][2] = {{0xc56cff, 0xe9b9ff}, {0xffb12b, 0xffdb79}};
static const uint32_t paint_color = 0xc2e971;
static const int dx[] = {1, -1, 0, 0}, dy[] = {0, 0, 1, -1};

static int road_node(int x, int y, int z) { return (z * MAP_H + y) * MAP_W + x; }

static int road_height(int x, int y, int z, int ox, int oy)
{
    const Map *m = g_game.map;
    if (!(m->type_cache[z][y][x] & 0x80)) return z * 64 + 63;
    return map_get_ground_z(m, (x * 64 + ox) * 65536, (y * 64 + oy) * 65536, z * 0x400000) >> 16;
}

static int edge_height(int x, int y, int z, int dir, int cross)
{
    int px = dir < 2 ? (dir == 0 ? 63 : 0) : cross;
    int py = dir >= 2 ? (dir == 2 ? 63 : 0) : cross;
    return road_height(x, y, z, px, py);
}

static bool road_join(int x, int y, int z, int nx, int ny, int nz, int dir)
{
    for (int cross = 16; cross <= 48; cross += 16)
        if (abs(edge_height(x, y, z, dir, cross) - edge_height(nx, ny, nz, dir ^ 1, cross)) <= 6)
            return true;
    return false;
}

/* Fill short paved breaks between roads, including crossing decks marked as
   pavement. Match the height of adjoining surfaces at the seam. */
static void add_paved_connectors(void)
{
    const Map *m = g_game.map;
    for (int z = 0; z < ROAD_FLOORS; z++)
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++) {
                if ((m->type_cache[z][y][x] >> 4 & 7) != 2) continue;
                for (int dir = 0; dir < 4; dir += 2) {
                    int px = x, py = y;
                    for (int step = 1; step <= 5; step++) {
                        int nx = px + dx[dir], ny = py + dy[dir];
                        if (nx == MAP_W || ny == MAP_H || !road_join(px, py, z, nx, ny, z, dir)) break;
                        int type = m->type_cache[z][ny][nx] >> 4 & 7;
                        if (type == 2) {
                            for (int i = 1; i < step; i++)
                                road_layers[y + i*dy[dir]][x + i*dx[dir]] |= 1u << z;
                            break;
                        }
                        if (type != 3) break;
                        px = nx;
                        py = ny;
                    }
                }
            }
}

static void build_road_links(void)
{
    memset(road_links, 0, sizeof road_links);
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            for (int z = 0; z < ROAD_FLOORS; z++) {
                if (!(road_layers[y][x] & (1u << z))) continue;
                uint8_t *links = road_links[road_node(x, y, z)];
                for (int dir = 0; dir < 4; dir += 2) {
                    int nx = x + dx[dir], ny = y + dy[dir];
                    if (nx == MAP_W || ny == MAP_H || !road_layers[ny][nx]) continue;
                    for (int nz = z > 0 ? z - 1 : z; nz <= z + 1 && nz < ROAD_FLOORS; nz++) {
                        if (!(road_layers[ny][nx] & (1u << nz))) continue;
                        if (!road_join(x, y, z, nx, ny, nz, dir)) continue;
                        links[dir] |= 1u << nz;
                        road_links[road_node(nx, ny, nz)][dir ^ 1] |= 1u << z;
                    }
                }
            }
        }
}

static int clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static void sample_terrain(void)
{
    if (terrain_ready || !g_game.map) return;
    terrain_ready = true;
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            int top = MAP_Z, kind = 0;
            uint8_t mask = 0, ramps = 0;
            for (int z = 0; z < MAP_Z; z++) {
                uint8_t flags = g_game.map->type_cache[z][y][x];
                int tile = (flags >> 4) & 7;
                if (tile && !kind) top = z, kind = tile;
                if (tile == 2 && z < ROAD_FLOORS) mask |= 1u << z;
                /* Some bridges mark the sloped approach as pavement, even
                   between a road at street level and the road on the deck. */
                if (tile == 3 && (flags & 0x80) && z < ROAD_FLOORS) ramps |= 1u << z;
            }
            terrain[y][x] = kind == 2 || !mask ? kind : COVERED_ROAD;
            visible_floor[y][x] = (uint8_t)top;
            road_layers[y][x] = mask | ramps;
        }
    add_paved_connectors();
    build_road_links();
}

static int nearest_road(int x, int y, int height)
{
    int best = -1, best_cost = 0;
    for (int yy = clamp(y - 12); yy <= clamp(y + 12); yy++)
        for (int xx = clamp(x - 12); xx <= clamp(x + 12); xx++) {
            int dist = abs(xx - x) + abs(yy - y);
            if (dist > 12 || !road_layers[yy][xx]) continue;
            for (int z = 0; z < ROAD_FLOORS; z++) {
                if (!(road_layers[yy][xx] & (1u << z))) continue;
                int cost = 16 * dist;
                if (height >= 0) cost += abs(road_height(xx, yy, z, 32, 32) - height);
                if (best < 0 || cost < best_cost) {
                    best_cost = cost;
                    best = road_node(xx, yy, z);
                }
            }
        }
    return best;
}

static void find_route(AtlasRoute *route, int start, int end, bool force, bool pin)
{
    if (!force && route->start == start && route->end == end) return;
    route->start = start;
    route->end = end;
    route->length = 0;
    if (start < 0 || end < 0) return;
    for (int i = 0; i < search_nodes; i++) parent[queue[i]] = 0;
    search_nodes = 1;
    queue[0] = start;
    parent[start] = start + 1;
    for (int head = 0; head < search_nodes && !parent[end]; head++) {
        int at = queue[head], ax = at % MAP_W, ay = at / MAP_W % MAP_H;
        for (int i = 0; i < 4; i++) {
            unsigned layers = road_links[at][i];
            for (int z = 0; layers; layers >>= 1, z++) {
                if (!(layers & 1)) continue;
                int next = road_node(ax + dx[i], ay + dy[i], z);
                if (parent[next]) continue;
                parent[next] = at + 1;
                queue[search_nodes++] = next;
            }
        }
    }
    if (pin && !parent[end]) {
        /* A map pin has no height. If the road it snapped to is isolated,
           use a reachable deck directly above or below the same tile. */
        int column = end % (MAP_W * MAP_H);
        for (int z = 0; z < ROAD_FLOORS; z++) {
            int candidate = z * MAP_W * MAP_H + column;
            if (parent[candidate]) {
                end = candidate;
                break;
            }
        }
    }
    if (!parent[end]) return;
    for (int node = end;; node = parent[node] - 1) {
        route->path[route->length++] = node;
        if (node == start) break;
    }
}

static int snap_to_road(RoadAnchor *anchor, int x, int y, int height)
{
    if (!anchor->valid || anchor->x != x || anchor->y != y || anchor->height != height)
        *anchor = (RoadAnchor){x, y, height, nearest_road(x,y,height), true};
    return anchor->node;
}

static void plan_route(bool force)
{
    int x, y, height, tx, ty, th;
    bool has_player = hud_map_position(0, &x, &y, &height);
    if (has_player && waypoint_x >= 0 && abs(x - waypoint_x) + abs(y - waypoint_y) <= 2)
        waypoint_x = -1;
    int start = route_on && has_player ? snap_to_road(&start_anchor,x,y,height) : -1;
    int mission = start >= 0 && show_target &&
        (hud_map_position(1, &tx, &ty, &th) || hud_map_position(2, &tx, &ty, &th)) ?
        snap_to_road(&goal_anchors[MISSION_ROUTE],tx,ty,th) : -1;
    int pin = start >= 0 && waypoint_x >= 0 ? snap_to_road(&goal_anchors[PIN_ROUTE],waypoint_x,waypoint_y,-1) : -1;
    find_route(&routes[MISSION_ROUTE], start, mission, force, false);
    find_route(&routes[PIN_ROUTE], start, pin, force, true);
}

static int map_offset(int delta) { return delta * zoom * 11 / 8; }

static int map_view_center(int cursor, int view_pixels, int zoom_level)
{
    int margin = view_pixels*4/(zoom_level*11);
    if (drag_view) return cursor;
    if (margin >= MAP_W/2) return MAP_W/2;
    if (cursor < margin) return margin;
    if (cursor >= MAP_W-margin) return MAP_W-margin-1;
    return cursor;
}

typedef struct {
    uint32_t *pixels;
    int stride, left, top, right, bottom, sx, sy, cx, cy, scale, divisor;
} RouteView;

static void overlay_pixel(const RouteView *v, int x, int y, uint32_t color, bool pin)
{
    if (x < v->left || x >= v->right || y < v->top || y >= v->bottom) return;
    uint32_t *pixel = v->pixels + y * v->stride + x;
    if (pin && (*pixel == surface_from_xrgb(route_colors[MISSION_ROUTE][0]) ||
                *pixel == surface_from_xrgb(route_colors[MISSION_ROUTE][1]))) return;
    *pixel = color;
}

static void draw_route(const RouteView *v, int kind, int offset, int radius, bool outline)
{
    const AtlasRoute *route = &routes[kind];
    for (int i = 0; i < route->length; i++) {
        int node = route->path[i], nx = node % MAP_W, ny = node / MAP_W % MAP_H;
        int x = v->sx + (nx - v->cx)*v->scale/v->divisor + offset;
        int y = v->sy + (ny - v->cy)*v->scale/v->divisor + offset;
        int next = route->path[i + (i + 1 < route->length)];
        int end_x = v->sx + (next % MAP_W - v->cx)*v->scale/v->divisor + offset;
        int end_y = v->sy + (next / MAP_W % MAP_H - v->cy)*v->scale/v->divisor + offset;
        if ((x < v->left - radius && end_x < v->left - radius) ||
            (x >= v->right + radius && end_x >= v->right + radius) ||
            (y < v->top - radius && end_y < v->top - radius) ||
            (y >= v->bottom + radius && end_y >= v->bottom + radius)) continue;
        bool covered = node / (MAP_W * MAP_H) > visible_floor[ny][nx];
        uint32_t color = surface_from_xrgb(outline ? 0x22172e : route_colors[kind][covered]);
        int step_x = (end_x > x) - (end_x < x), step_y = (end_y > y) - (end_y < y);
        for (;;) {
            for (int oy = -radius; oy <= radius; oy++)
                for (int ox = -radius; ox <= radius; ox++)
                    overlay_pixel(v, x + ox, y + oy, color, !outline && kind == PIN_ROUTE);
            if (x == end_x && y == end_y) break;
            x += step_x;
            y += step_y;
        }
    }
}

static void draw_routes(const RouteView *v)
{
    const int radius = v->scale >= 2 * v->divisor ? 1 : 0;
    const bool paired = routes[MISSION_ROUTE].length > 0 && routes[PIN_ROUTE].length > 0;
    int offset = paired ? radius + 1 : 0;

    /* Lay down both outlines before either colored stroke. Even at an
       intersection, the outline of one route cannot obscure the other. */
    for (int kind = 0; kind < ROUTE_COUNT; kind++)
        draw_route(v, kind, kind == MISSION_ROUTE ? -offset : offset, radius + 1, true);
    for (int kind = 0; kind < ROUTE_COUNT; kind++)
        draw_route(v, kind, kind == MISSION_ROUTE ? -offset : offset, radius, false);
}

static void paint_logo(const RouteView *v, int x, int y, int size)
{
    /* Original pixel-art spray can with a nozzle, spray and a shaded body. */
    static const char *const shape[] = {
        "      .. ",
        "   ++.   ",
        "   ++    ",
        "  ++++   ",
        "  +##+   ",
        "  +##+   ",
        "  ++++   ",
        "  ====   ",
    };
    for (int row = 0; row < 10*size; row++) {
        for (int col = 0; col < 11*size; col++) {
            int r = row/size - 1, c = col/size - 1;
            char ink = r >= 0 && r < 8 && c >= 0 && c < 9 ? shape[r][c] : ' ';
            uint32_t color = ink == '#' ? 0xf2ffb7 : ink == '=' ? 0x79a34c :
                             ink == ' ' ? 0x303822 : paint_color;
            overlay_pixel(v, x + col - 5*size, y + row - 5*size, surface_from_xrgb(color), false);
        }
    }
}

static void note_logo(const RouteView *v, int x, int y, bool compact)
{
    if (compact) {
        static const uint8_t pin[] = {14,31,27,31,14,4};
        for (int j = 0; j < 6; j++)
            for (int i = 0; i < 5; i++)
                if (pin[j] & (1u << i))
                    overlay_pixel(v, x+i-2, y+j-3,
                                  surface_from_xrgb(j >= 4 || i == 0 || i == 4 ? 0x152829 : note_color), false);
        return;
    }
    for (int j = -5; j <= 6; j++) {
        int half = j <= 1 ? (j == -5 ? 2 : 4) : (6-j)/2;
        for (int i = -half; i <= half; i++) {
            uint32_t c = abs(i) == half || j == -5 ? 0x152829 : note_color;
            if (abs(i) <= 1 && j >= -3 && j <= -1) c = 0x152829;
            overlay_pixel(v, x + i, y + j, surface_from_xrgb(c), false);
        }
    }
}

static void toggle_note(int x, int y)
{
    if (!places.section) return;
    MapNotes *list = &places.notes;
    map_notice[0] = 0;
    for (int i = 0; i < list->count; i++) {
        MapNote *at = &list->points[i];
        if (abs(at->x - x) + abs(at->y - y) <= 1) {
            memmove(at, at + 1, (size_t)(list->count - i - 1) * sizeof *at);
            list->count--;
            goto save;
        }
    }
    if (list->count == NOTE_LIMIT) {
        snprintf(map_notice, sizeof map_notice, "Place marker limit reached");
        return;
    }
    list->points[list->count++] = (MapNote){(uint8_t)x, (uint8_t)y};
save:
    if (!plat_save_user_file(places_file, &places, sizeof places))
        snprintf(map_notice, sizeof map_notice, "Could not save place markers");
}

static void dot(int x, int y, int r, uint32_t color)
{
    int sx = map_sx + map_offset(x - view_x), sy = map_sy + map_offset(y - view_y);
    for (int yy = sy - r; yy <= sy + r; yy++)
        for (int xx = sx - r; xx <= sx + r; xx++)
            if (xx >= 0 && xx < W && yy >= TOP && yy < BOTTOM)
                pixels[yy * W + xx] = color;
}

static void label(int x, int y, const char *s)
{
    Surface screen = {pixels, W, H, W};
    if (font && x + font_string_width(font, s) < W)
        font_draw_string(&screen, font, x, y, s);
}

static const uint32_t colors[] = {0x17242e, 0x275167, 0xe7d4a6, 0x957f67,
                                 0x46674e, 0x615e60, 0x554a50, 0x554a50, 0x8aa7b3};

static void box(int x, int y, int w, int h, uint32_t color)
{
    for (int r = y; r < y+h; r++)
        for (int c = x; c < x+w; c++) pixels[r*W+c] = surface_from_xrgb(color);
}

static int map_mode(void)
{
    if (!show_player && !show_target && !route_on) return 0;
    if (show_player && !show_target && !route_on) return 1;
    if (show_player && show_target && route_on) return 2;
    return -1;
}

static void small_label(int x, int y, const char *text)
{
    static uint32_t glyphs[W * 40];
    if (!font || font->height > 40) return;
    int width = font_string_width(font, text);
    if (width <= 0 || width > W) return;
    memset(glyphs, 0, (size_t)width * font->height * sizeof *glyphs);
    Surface tmp = {glyphs, width, font->height, width};
    font_draw_string(&tmp, font, 0, 0, text);
    for (int j = 0; j < font->height * 3/4; j++)
        for (int i = 0; i < width * 3/4; i++) {
            uint32_t color = glyphs[(j*4/3)*width + i*4/3];
            if (color && (unsigned)(x+i) < W && (unsigned)(y+j) < H)
                pixels[(y+j)*W + x+i] = color;
        }
}

static void pad_icon(int x, int y, const char *button)
{
    struct Glyph { char letter; uint8_t rows[5]; };
    static const struct Glyph shapes[] = {
        {'A',{2,5,7,5,5}}, {'B',{6,5,6,5,6}}, {'X',{5,5,2,5,5}}, {'Y',{5,5,2,2,2}},
        {'M',{5,7,7,5,5}}, {'W',{5,5,7,7,5}}, {'C',{7,4,4,4,7}}, {'G',{7,4,5,5,7}},
        {'E',{7,4,6,4,7}}, {'N',{5,7,7,7,5}}, {'H',{5,5,7,5,5}}, {'^',{2,7,2,2,2}},
        {'-',{0,0,7,0,0}}, {'=',{0,7,0,7,0}}, {'L',{4,4,4,4,7}}, {'R',{6,5,6,5,5}}, {'S',{7,4,7,1,7}}, {'+',{0,2,7,2,0}},
    };
    int width = button[1] ? 23 : 17;
    uint32_t c = button[0] == 'A' ? 0x70bb63 : button[0] == 'X' ? 0x73bdf6 :
                 button[0] == 'Y' ? 0xf2d15f : button[0] == 'B' ? 0xf3837d : 0xabbcc6;
    if (!app_using_controller()) c = 0xc6d3d7;
    box(x+2,y,width-4,16,0x4c6067);
    box(x,y+2,width,12,0x4c6067);
    box(x+2,y+2,width-4,12,c);
    if (button[0] == 'M' && button[1]) {
        /* Mouse button or wheel highlighted inside the mouse silhouette. */
        box(x+7,y+2,9,12,0x1d2c35);
        box(x+8,y+3,7,10,c);
        box(x+11,y+3,1,5,0x1d2c35);
        box(x+8,y+7,7,1,0x1d2c35);
        if (button[1] == 'W') box(x+10,y+4,3,3,0x54807f);
        else box(x+(button[1] == 'L' ? 8 : 12),y+3,3,4,0x54807f);
        return;
    }
    if (button[0] == 'V') { /* View button, overlapping rectangles. */
        box(x+4,y+4,7,5,0x1d2c35);
        box(x+5,y+5,5,3,c);
        box(x+7,y+7,7,5,0x1d2c35);
        box(x+8,y+8,5,3,c);
        return;
    }
    for (int n = 0; button[n]; n++)
        for (unsigned g = 0; g < sizeof shapes / sizeof shapes[0]; g++)
            if (shapes[g].letter == button[n])
                for (int r = 0; r < 5; r++)
                    for (int b = 0; b < 3; b++)
                        if (shapes[g].rows[r] & (1u << (2-b)))
                            box(x + (button[1] ? 5 : 6) + n*7 + b*2, y+3+r*2, 2, 2, 0x1d2c35);
}

static void clear_district_labels(void)
{
    for (int i = 0; i < labels_count; i++) free(labels_cache[i].glyphs);
    labels_count = 0;
    labels_ready = false;
    labels_zoom = 0;
}

static void prepare_district_labels(void)
{
    if (labels_ready) return;
    labels_ready = true;
    for (int i = 0; i < g_nav_count && labels_count < NAV_MAX; i++) {
        const NavZone *zone = &g_nav[i];
        if (!zone->name[0] || zone->w >= 250 || zone->h >= 250) continue;
        int n = 0;
        while (n < labels_count && strcmp(labels_cache[n].zone->name, zone->name)) n++;
        if (n < labels_count) {
            const NavZone *previous = labels_cache[n].zone;
            if (zone->w*zone->h > previous->w*previous->h) labels_cache[n].zone = zone;
            continue;
        }
        int width = font_string_width(font, zone->name);
        if (width <= 0 || width >= W-12) continue;
        uint32_t *glyphs = calloc((size_t)width*font->height, sizeof *glyphs);
        if (!glyphs) continue;
        Surface raster = {glyphs, width, font->height, width};
        font_draw_string(&raster, font, 0, 0, zone->name);
        labels_cache[labels_count++] = (DistrictLabel){.zone=zone, .width=width, .glyphs=glyphs};
    }
}

/* Place district names in map coordinates once per zoom level. Panning then
   moves every label by the same amount, even as neighbours leave the screen. */
static void position_districts(void)
{
    if (labels_zoom == zoom) return;
    labels_zoom = zoom;
    const int shifts[][2] = {{0,0},{0,-1},{0,1},{-1,0},{1,0},{0,-2},{0,2},
                            {-1,-1},{1,-1},{-1,1},{1,1},{0,-3},{0,3},
                            {-2,0},{2,0},{-2,-1},{2,-1},{-2,1},{2,1}};
    int height = font->height, max_x = map_offset(MAP_W-1), max_y = map_offset(MAP_H-1);
    for (int i = 0; i < labels_count; i++) {
        DistrictLabel *d = &labels_cache[i];
        const NavZone *zone = d->zone;
        int sx = map_offset(zone->x + zone->w/2) - d->width/2;
        int sy = map_offset(zone->y + zone->h/2) - height/2;
        d->x = -1;
        for (unsigned n = 0; n < sizeof shifts/sizeof shifts[0]; n++) {
            int x = sx + shifts[n][0]*(d->width/2+6);
            int y = sy + shifts[n][1]*(height+3);
            if (x < 3) x = 3;
            if (x + d->width > max_x-3) x = max_x-d->width-3;
            if (y < 3) y = 3;
            if (y + height > max_y-3) y = max_y-height-3;
            bool crowded = false;
            for (int j = 0; j < i; j++) {
                const DistrictLabel *other = &labels_cache[j];
                if (other->x >= 0 && abs(y-other->y) < height+2 &&
                    x < other->x+other->width+4 && other->x < x+d->width+4) {
                    crowded = true;
                    break;
                }
            }
            if (!crowded) { d->x = x; d->y = y; break; }
        }
    }
}

static void draw_districts(void)
{
    if (zoom < 2 || !font) return;
    prepare_district_labels();
    position_districts();
    int origin_x = map_sx - map_offset(view_x), origin_y = map_sy - map_offset(view_y);
    int left = panel == MAP_OPTIONS ? DRAWER_W : 0, height = font->height;
    uint32_t outline = surface_from_xrgb(0x182027);
    for (int i = 0; i < labels_count; i++) {
        const DistrictLabel *d = &labels_cache[i];
        int x = origin_x + d->x, y = origin_y + d->y, width = d->width;
        if (d->x < 0 || x < left+1 || y < TOP+1 || x+width >= W || y+height >= BOTTOM) continue;
        for (int dy = 0; dy < height; dy++)
            for (int dx = 0; dx < width; dx++) {
                if (!d->glyphs[dy*width+dx]) continue;
                uint32_t *p = pixels + (y+dy)*W+x+dx;
                p[-W] = p[W] = p[-1] = p[1] = outline;
            }
        for (int dy = 0; dy < height; dy++)
            for (int dx = 0; dx < width; dx++) {
                uint32_t ink = d->glyphs[dy*width+dx];
                if (ink) pixels[(y+dy)*W+x+dx] = ink;
            }
    }
}

static void draw_shop_markers(const RouteView *view, bool compact)
{
    int xs[TRIGGER_MAX], ys[TRIGGER_MAX], count = 0;
    for (int i = 0; i < g_mrt.ntriggers; i++) {
        const Trigger *shop = trigger_get(i);
        if (shop->kind != 3 || shop->state == TRIG_DEAD) continue;
        bool duplicate = false;
        for (int n = 0; n < count; n++)
            if (abs(xs[n] - shop->x) + abs(ys[n] - shop->y) <= 3) duplicate = true;
        if (duplicate) continue;
        xs[count] = shop->x;
        ys[count++] = shop->y;
        int x = view->sx + (shop->x-view->cx)*view->scale/view->divisor;
        int y = view->sy + (shop->y-view->cy)*view->scale/view->divisor;
        if (!compact) paint_logo(view,x,y,1);
        else if (x >= view->left+2 && x < view->right-2 && y >= view->top+3 && y < view->bottom-3) {
            for (int j = -3; j <= 3; j++)
                for (int k = -2; k <= 2; k++)
                    overlay_pixel(view,x+k,y+j,surface_from_xrgb(
                        abs(k) == 2 || abs(j) == 3 || (j == -2 && k) ? 0x303822 : paint_color),false);
        }
    }
}

static void draw_map_drawer(void)
{
    const char *choices[] = {"Paper map", "Player view", "Navigator", "Show player", "Mission markers",
                             "Navigation routes", "HUD minimap"};
    bool flags[] = {map_mode() == 0, map_mode() == 1, map_mode() == 2, show_player, show_target, route_on, minimap};
    box(0, TOP, DRAWER_W, BOTTOM-TOP, 0x23333d);
    label(13, 38, "Map options");
    for (int i = 0; i < MAP_ROWS; i++) {
        int y = MAP_ROW_TOP + i*MAP_ROW_H;
        if (row == i) box(5,y-1,DRAWER_W-10,23,0x35596b);
        small_label(14,y+2,choices[i]);
        box(DRAWER_W-25,y+5,8,8,flags[i] ? 0x8ad48c : 0x637887);
    }
    const RouteView legend = {.pixels=pixels,.stride=W,.left=0,.top=TOP,.right=DRAWER_W,.bottom=BOTTOM};
    const char *labels[] = {"You", "Mission", "Mission route", "Pin route", "Place marker", "Paint shop"};
    const uint32_t chips[] = {0x38e8da,0xff5555,route_colors[MISSION_ROUTE][0],route_colors[PIN_ROUTE][0]};
    box(12,246,DRAWER_W-24,1,0x435761);
    for (int i = 0; i < 6; i++) {
        int y = 252 + 25*i;
        if (i < 4) box(16,y+6,12,9,chips[i]);
        else if (i == 4) note_logo(&legend,22,y+10,false);
        else paint_logo(&legend,22,y+10,2);
        small_label(42,y+2,labels[i]);
    }
}

typedef struct { const char *key, *second_key, *text; } MapHint;

static int hint_icon_width(const char *button)
{
    return button ? (button[1] ? 23 : 17) + 5 : 0;
}

static void draw_hint_row(const MapHint *hints, size_t count)
{
    int width = 0;
    for (size_t i = 0; i < count; i++)
        width += hint_icon_width(hints[i].key) + hint_icon_width(hints[i].second_key) +
                 (font ? font_string_width(font, hints[i].text)*3/4 : 0);
    int gap = (W-24-width)/(int)(count-1);
    int x = 12;
    for (size_t i = 0; i < count; i++) {
        if (hints[i].key) {
            pad_icon(x,BOTTOM+9,hints[i].key);
            x += hint_icon_width(hints[i].key);
        }
        if (hints[i].second_key) {
            pad_icon(x,BOTTOM+9,hints[i].second_key);
            x += hint_icon_width(hints[i].second_key);
        }
        small_label(x,BOTTOM+7,hints[i].text);
        x += (font ? font_string_width(font, hints[i].text)*3/4 : 0) + gap;
    }
}

static void draw_map_controls(void)
{
    static const MapHint gamepad[] = {
        {"LS",NULL,"Pan"}, {"LB","RB","Zoom"}, {"A",NULL,"Centre"},
        {"B",NULL,"Route pin"}, {"Y",NULL,"Place marker"}, {"V",NULL,"Close map"},
    };
    static const MapHint keyboard[] = {
        {"^","ML","Pan"}, {"MW","-=","Zoom"}, {"C",NULL,"Centre"},
        {"ML","EN","Route pin"}, {"MR","G","Place marker"}, {"M",NULL,"Close map"},
    };
    static const MapHint drawer_pad[] = {
        {"+",NULL,"Choose"}, {"A",NULL,"Select"}, {"B",NULL,"Close options"}, {"V",NULL,"Close map"},
    };
    static const MapHint drawer_keys[] = {
        {"^",NULL,"Choose"}, {"EN","ML","Select"}, {"H",NULL,"Close options"},
    };
    box(0,BOTTOM,W,H-BOTTOM,0x16242d);
    if (panel == MAP_OPTIONS) {
        if (app_using_controller()) draw_hint_row(drawer_pad, sizeof drawer_pad / sizeof drawer_pad[0]);
        else draw_hint_row(drawer_keys, sizeof drawer_keys / sizeof drawer_keys[0]);
    } else {
        if (app_using_controller()) draw_hint_row(gamepad, sizeof gamepad / sizeof gamepad[0]);
        else draw_hint_row(keyboard, sizeof keyboard / sizeof keyboard[0]);
    }
}

static void draw(void)
{
    uint32_t palette[sizeof colors / sizeof *colors];
    for (unsigned i = 0; i < sizeof colors / sizeof *colors; i++) palette[i] = surface_from_xrgb(colors[i]);
    view_x = map_view_center(cx,W,zoom);
    view_y = map_view_center(cy,BOTTOM-TOP,zoom);
    int scale = zoom * 11;
    map_sx = CX - (view_x == cx ? (int)lroundf(stick_x*scale/8) : 0);
    map_sy = CY - (view_y == cy ? (int)lroundf(stick_y*scale/8) : 0);
    int columns[W];
    for (int x = 0; x < W; x++) {
        int mx = (x-map_sx)*8 + view_x*scale + scale/2;
        columns[x] = (unsigned)mx < MAP_W*(unsigned)scale ? mx/scale : MAP_W;
    }
    uint32_t background = surface_from_xrgb(0x101a20);
    for (int y = TOP; y < BOTTOM; y++) {
        int my = (y-map_sy)*8 + view_y*scale + scale/2;
        const uint8_t *tiles = (unsigned)my < MAP_H*(unsigned)scale ? terrain[my/scale] : NULL;
        uint32_t *dest = pixels + y*W;
        for (int x = 0; x < W; x++)
            dest[x] = tiles && columns[x] < MAP_W ? palette[tiles[columns[x]]] : background;
    }
    const RouteView view = {pixels,W,0,TOP,W,BOTTOM,map_sx,map_sy,view_x,view_y,scale,8};
    draw_routes(&view);
    draw_shop_markers(&view,false);
    const MapNotes *list = &places.notes;
    for (int i = 0; i < list->count; i++)
        note_logo(&view,map_sx + map_offset(list->points[i].x-view_x),map_sy + map_offset(list->points[i].y-view_y),false);
    for (int i = 0; i < 3; i++) {
        int x,y;
        if ((i == 0 ? show_player : show_target) && hud_map_position(i,&x,&y,NULL))
            dot(x,y,3,surface_from_xrgb(i == 0 ? 0x38e8da : 0xff5555));
    }
    if (waypoint_x >= 0) dot(waypoint_x,waypoint_y,3,surface_from_xrgb(0xffbe38));
    draw_districts();
    if (!app_using_mouse()) {
        int cursor_x = map_sx + map_offset(cx-view_x) + (int)lroundf(stick_x*scale/8);
        int cursor_y = map_sy + map_offset(cy-view_y) + (int)lroundf(stick_y*scale/8);
        for (int d = -8; d <= 8; d++) {
            if (abs(d) < 2) continue;
            uint32_t dark = surface_from_xrgb(0x17242e);
            for (int t = -1; t <= 1; t++) {
                overlay_pixel(&view,cursor_x+t,cursor_y+d,dark,false);
                overlay_pixel(&view,cursor_x+d,cursor_y+t,dark,false);
            }
        }
        for (int d = -7; d <= 7; d++) {
            if (abs(d) < 3) continue;
            overlay_pixel(&view,cursor_x,cursor_y+d,0xffffffff,false);
            overlay_pixel(&view,cursor_x+d,cursor_y,0xffffffff,false);
        }
    }
    box(0,0,W,TOP,0x16242d);
    int city = g_game.map->style;
    const char *cities[] = {"City", "Liberty City", "San Andreas", "Vice City"};
    char status[96], area[64];
    area_get_name(cx,cy,area);
    snprintf(status,sizeof status,"%s   %dx",cities[city >= 1 && city <= 3 ? city : 0], zoom);
    small_label(12,5,status);
    if (map_notice[0]) small_label(235,5,map_notice);
    else if (route_on && (routes[MISSION_ROUTE].end >= 0 || routes[PIN_ROUTE].end >= 0) &&
             !routes[MISSION_ROUTE].length && !routes[PIN_ROUTE].length)
        small_label(235,5,"No road route");
    else if (strcmp(area,"unknown area")) small_label(235,5,area);
    bool over_options = app_using_mouse() && mouse_input.inside &&
                        (int)(mouse_input.x*W) >= W-163 && (int)(mouse_input.y*H) < TOP;
    box(W-163,3,160,26,over_options ? 0x345466 : 0x2a424f);
    if (app_using_controller()) pad_icon(W-152,8,"X");
    small_label(W-(app_using_controller() ? 123 : 149),5,
                app_using_controller() ? "Map options" : "H: Map options");
    if (panel == MAP_OPTIONS) draw_map_drawer();
    draw_map_controls();
    app_draw_map_hand(pixels,W,H,dragging_map && drag_moved);
    plat_present(pixels,W,H);
}

static void save_options(void)
{
    uint8_t options = show_player | (show_target << 1) | (route_on << 2) |
                      (minimap << 3);
    plat_save_user_file("atlas-options.bin", &options, 1);
}

static void load_font(void)
{
    if (!font) {
        char err[128];
        font = font_load("GTADATA/F_MTEXT.FON", 0x21, true, err, sizeof err);
    }
}

static void open_map(void)
{
    opened = true;
    dragging_map = drag_moved = drag_view = false;
    stick_x = stick_y = 0;
    map_notice[0] = 0;
    cx = cy = 128;
    if (show_player) hud_map_position(0, &cx, &cy, NULL);
    zoom = 2;
    sample_terrain();
    plan_route(true);
    load_font();
}

static int panel_pitch(int count) { return count > 8 ? 27 : 38; }

static int clicked_panel_row(int count)
{
    int x = (int)(mouse_input.x*W), y = (int)(mouse_input.y*H) - 72;
    int pitch = panel_pitch(count);
    if (x < 44 || x >= W-44 || y < 0 || y/pitch >= count || y%pitch >= 26) return -1;
    return y/pitch;
}

static void present_panel(void)
{
    app_draw_ui_pointer(pixels,W,H);
    plat_present(pixels,W,H);
}

static void draw_panel(const char *title, const char *const *items, int count, const char *hint)
{
    box(0, 0, W, H, 0x101a20);
    box(0, 0, W, 60, 0x182832);
    label(54, 23, title);
    int pitch = panel_pitch(count);
    for (int i = 0; i < count; i++) {
        int y = 75 + pitch*i;
        if (i == row) box(44, y-3, W-88, 26, 0x345466);
        label(55, y, items[i]);
    }
    small_label(54, 389, hint);
    box(0, 422, W, H-422, 0x182832);
    small_label(54, 436, app_using_controller() ? "D-pad: choose     A: select     B: back" :
                                                 "Arrows: choose     Enter / click: select     Esc: back");
    present_panel();
}

static void draw_dialogue(void)
{
    int count = hud_dialogue_count();
    box(0, 0, W, H, 0x101a20);
    box(0, 0, W, 60, 0x182832);
    label(32, 23, "Dialogue and pager");
    if (count && font) {
        if (row < dialogue_first) dialogue_first = row;
        if (row >= dialogue_first+DIALOGUE_VISIBLE) dialogue_first = row-DIALOGUE_VISIBLE+1;
        for (int i = dialogue_first; i < count && i < dialogue_first+DIALOGUE_VISIBLE; i++) {
            int y = DIALOGUE_Y+(i-dialogue_first)*DIALOGUE_PITCH;
            if (i == row) box(24,y-3,DIALOGUE_LIST_W,38,0x345466);
            char caption[64];
            snprintf(caption,sizeof caption,"%02d    %s",count-i,hud_dialogue_is_pager(i) ? "Pager" : "Dialogue");
            small_label(35,y-2,caption);
            const char *message = hud_dialogue_text(i);
            char preview[64] = "";
            size_t len = 0;
            while (message[len] && message[len] != '\n' && len < sizeof preview-4) {
                preview[len] = message[len];
                if (font_string_width(font, preview)*3/4 > DIALOGUE_LIST_W-44) {
                    preview[len] = 0;
                    break;
                }
                len++;
            }
            if (message[len]) memcpy(preview+len,"...",4);
            small_label(35,y+15,preview);
        }
        box(303,73,525,318,0x182832);
        char heading[64];
        snprintf(heading,sizeof heading,"%s     %d / %d",hud_dialogue_is_pager(row) ? "Pager" : "Dialogue",count-row,count);
        small_label(320,88,heading);
        Surface screen = {pixels, W, 387, W};
        font_draw_wrapped(&screen,font,320,125,488,hud_dialogue_text(row));
    } else {
        label(32, 100, "No messages yet.");
    }
    box(0,422,W,H-422,0x182832);
    small_label(32,436,app_using_controller() ? "D-pad: browse     B: back" : "Arrows / wheel: browse     Esc: back");
    present_panel();
}

static void resume_play(void)
{
    opened = from_pause = false;
    panel = PLAY;
    mute_until_release = true;
}

static const char *on_off(bool state) { return state ? "On" : "Off"; }

static int panel_rows(void)
{
    switch (panel) {
    case PAUSE: return 7;
    case OPTIONS: return 5;
    case AUDIO: return 3;
    case CONTROLS: return 4;
    case DISPLAY: case GAMEPLAY: case RESTORE_SAVE: return 3;
    case BINDINGS: return INPUT_ACTIONS + 1;
    case DIALOGUE: return hud_dialogue_count() ? hud_dialogue_count() : 1;
    case CONFIRM_LEAVE: return 2;
    default: return 0;
    }
}

static void paint_panel(void)
{
    char buf[4][100];
    const char *items[INPUT_ACTIONS+1] = {0};
    const char *title = "", *hint = "";
    static const char *const cameras[] = {"Classic", "Smooth driving", "Fixed wide"};
    static const char *const layouts[] = {"Modern", "Classic", "Custom"};
    switch (panel) {
    case PAUSE:
        title = "Paused";
        items[PAUSE_RESUME] = "Resume";
        items[PAUSE_MAP] = "City map";
        items[PAUSE_DIALOGUE] = "Dialogue and pager";
        items[PAUSE_RESTORE] = "Restore a save";
        items[PAUSE_SAVE] = "Save and exit";
        items[PAUSE_SETTINGS] = "Settings";
        items[PAUSE_LEAVE] = "Leave chapter";
        hint = save_failed ? "Could not save. Your game is still paused."
             : row == PAUSE_SAVE ? "Continue from this point next time."
             : "F10: fullscreen / window";
        break;
    case OPTIONS:
        title = "Settings";
        items[0] = "Audio"; items[1] = "Controls"; items[2] = "Display";
        items[3] = "Gameplay"; items[4] = "Back";
        break;
    case DISPLAY:
        title = "Settings / Display";
        snprintf(buf[0], sizeof buf[0], "Camera    %s", cameras[settings.camera]);
        snprintf(buf[1], sizeof buf[1], "HUD minimap    %s", on_off(minimap));
        items[0] = buf[0]; items[1] = buf[1]; items[2] = "Back";
        hint = "Left/Right: change option.";
        break;
    case GAMEPLAY:
        title = "Settings / Gameplay";
        snprintf(buf[0], sizeof buf[0], "Mission autosaves    %s", on_off(settings.autosave));
        snprintf(buf[1], sizeof buf[1], "Subtitles    %s", settings.extended_subtitles ? "Extended" : "Original");
        items[0] = buf[0]; items[1] = buf[1]; items[2] = "Back";
        hint = row == 0 ? "Save after each completed job." : row == 1 ? "Extended keeps each line on screen longer." : "";
        break;
    case AUDIO:
        title = "Settings / Audio";
        snprintf(buf[0], sizeof buf[0], "Effects    %d / 7", settings.effects);
        snprintf(buf[1], sizeof buf[1], "Music and radio    %d / 7", settings.music);
        items[0] = buf[0]; items[1] = buf[1]; items[2] = "Back";
        hint = "Left/Right: adjust volume. 0 mutes the channel.";
        break;
    case CONTROLS:
        title = "Settings / Controls";
        snprintf(buf[0], sizeof buf[0], "Keyboard layout    %s", layouts[settings.layout]);
        snprintf(buf[1],sizeof buf[1],"Mouse sensitivity    %d%%",settings.mouse_sensitivity);
        items[0] = buf[0]; items[1] = buf[1]; items[2] = "Edit key bindings"; items[3] = "Back";
        hint = row == 1 ? "Left/Right: adjust aiming speed in Modern or Custom." : settings.layout == INPUT_CLASSIC ? "Arrows: tank controls. Enter: fire. Ctrl: vehicle."
              : settings.layout == INPUT_CUSTOM ? "Custom keys and left click to aim and fire on foot."
              : "WASD or arrows: move. Left click: fire. F: vehicle.";
        break;
    case BINDINGS: {
        char labels[INPUT_ACTIONS][80], name[16];
        for (int i = 0; i < INPUT_ACTIONS; i++) {
            const char *key = binding && i == row ? "Press a key" : settings_key_name(settings.keys[i], name);
            snprintf(labels[i], sizeof labels[i], "%s    %s", settings_action_name(i), key);
            items[i] = labels[i];
        }
        items[INPUT_ACTIONS] = "Back";
        draw_panel("Controls / Key bindings", items, panel_rows(),
                   binding ? "Press the new key. Esc cancels." : "Enter/A to bind. Left click also fires in Custom.");
        return;
    }
    case DIALOGUE:
        draw_dialogue();
        return;
    case CONFIRM_LEAVE:
        title = "Leave this chapter?";
        items[0] = "Keep playing"; items[1] = "Leave chapter";
        hint = "Choose Save and exit from Pause to pick up here later.";
        break;
    case RESTORE_SAVE:
        title = "Restore a save";
        for (int i = 0; i < 2; i++) {
            const char *slot_name = i == 0 ? "Manual save" : "Mission autosave";
            if (restore_info[i].section)
                snprintf(buf[i],sizeof buf[i],"%s    Chapter %d",slot_name,restore_info[i].section);
            else
                snprintf(buf[i],sizeof buf[i],"%s    Unavailable",slot_name);
            items[i] = buf[i];
        }
        items[2] = "Back";
        hint = row < 2 && restore_info[row].section ? "Loading replaces unsaved progress." : "";
        break;
    default: return;
    }
    draw_panel(title, items, panel_rows(), hint);
}

static void switch_panel(enum Panel next, int next_row)
{
    panel = next;
    row = next_row;
    binding = false;
}

static void panel_frame(const uint8_t *edge, uint32_t press, bool click, bool hover)
{
    bool select = edge[0x1c] || (press & PAD_B);
    bool back = edge[1] || (press & PAD_A);
    if (binding) {
        if (back) { binding = false; return; }
        for (int k = 1; k < KEY_COUNT; k++) {
            if (edge[k] && settings_bind(row, k)) {
                settings.layout = INPUT_CUSTOM;
                settings_write();
                binding = false;
                return;
            }
        }
        return;
    }
    int direction = !!(edge[0x14d] || (press & PAD_RIGHT)) - !!(edge[0x14b] || (press & PAD_LEFT));
    int count = panel_rows();
    int old_row = row;
    if (edge[0x148] || (press & PAD_UP)) row = (row + count - 1) % count;
    if (edge[0x150] || (press & PAD_DOWN)) row = (row + 1) % count;
    if (panel == DIALOGUE && mouse_input.inside && mouse_input.wheel != 0) {
        int next = row + (mouse_input.wheel > 0 ? 1 : -1);
        if (next >= 0 && next < count) row = next;
    }
    if (click || hover) {
        int mx = (int)(mouse_input.x*W), my = (int)(mouse_input.y*H);
        if (panel == DIALOGUE && mx >= 24 && mx < 24+DIALOGUE_LIST_W && my >= DIALOGUE_Y-3) {
            int next = dialogue_first + (my-DIALOGUE_Y+3)/DIALOGUE_PITCH;
            if (next < count && next < dialogue_first+DIALOGUE_VISIBLE) row = next;
        } else if (panel != DIALOGUE) {
            int next = clicked_panel_row(count);
            if (next >= 0) { row = next; select |= click; }
        }
    }
    if (row != old_row) save_failed = false;
    switch (panel) {
    case PAUSE:
        if (back || edge[0x3b] || (press & PAD_START) || (select && row == PAUSE_RESUME)) resume_play();
        else if (select && row == PAUSE_MAP) { panel = PLAY; from_pause = true; open_map(); draw(); }
        else if (select && row == PAUSE_SETTINGS) switch_panel(OPTIONS, 0);
        else if (select && row == PAUSE_SAVE) {
            save_exit = checkpoint_save_manual();
            save_failed = !save_exit;
        } else if (select && row == PAUSE_DIALOGUE) {
            dialogue_first = 0;
            switch_panel(DIALOGUE, 0);
        } else if (select && row == PAUSE_RESTORE) {
            restore_info[0] = checkpoint_info(CHECKPOINT_MANUAL);
            restore_info[1] = checkpoint_info(CHECKPOINT_AUTO);
            switch_panel(RESTORE_SAVE, restore_info[0].section ? 0 : restore_info[1].section ? 1 : 2);
        } else if (select && row == PAUSE_LEAVE) switch_panel(CONFIRM_LEAVE, 0);
        break;
    case OPTIONS: {
        const enum Panel entries[] = {AUDIO, CONTROLS, DISPLAY, GAMEPLAY};
        if (back || (select && row == 4)) switch_panel(PAUSE, PAUSE_SETTINGS);
        else if (select) switch_panel(entries[row], 0);
        break;
    }
    case DISPLAY:
        if (back || (select && row == 2)) switch_panel(OPTIONS, 2);
        else if (row == 0 && (direction || select)) {
            settings.camera = (settings.camera + 3 + (direction ? direction : 1)) % 3;
            settings_camera();
            settings_write();
        } else if (row == 1 && (direction || select)) { minimap = !minimap; save_options(); }
        break;
    case GAMEPLAY:
        if (back || (select && row == 2)) switch_panel(OPTIONS, 3);
        else if (row < 2 && (direction || select)) {
            if (row == 0) settings.autosave = !settings.autosave;
            else {
                settings.extended_subtitles = !settings.extended_subtitles;
                hud_set_extended_subtitles(settings.extended_subtitles);
            }
            settings_write();
        }
        break;
    case AUDIO:
        if (back || (select && row == 2)) switch_panel(OPTIONS, 0);
        else if (direction && row < 2) {
            int *volume = row == 0 ? &settings.effects : &settings.music;
            int next = *volume + direction;
            if (next >= 0 && next <= 7) {
                *volume = next;
                settings_audio();
                settings_write();
            }
        }
        break;
    case CONTROLS:
        if (back || (select && row == 3)) switch_panel(OPTIONS, 1);
        else if (row == 0 && (direction || select)) {
            settings_layout((settings.layout + 3 + (direction ? direction : 1)) % 3);
            settings_write();
        } else if (direction && row == 1) {
            int next = settings.mouse_sensitivity + direction*MOUSE_SENS_STEP;
            if (next >= MOUSE_SENS_MIN && next <= MOUSE_SENS_MAX) {
                settings.mouse_sensitivity = next;
                settings_write();
            }
        } else if (select && row == 2) switch_panel(BINDINGS, 0);
        break;
    case BINDINGS:
        if (back || (select && row == INPUT_ACTIONS))
            switch_panel(CONTROLS, 2);
        else if (select) binding = true;
        break;
    case DIALOGUE:
        if (back) switch_panel(PAUSE, PAUSE_DIALOGUE);
        break;
    case CONFIRM_LEAVE:
        if (select && row == 1) { game_request_abandon(); resume_play(); }
        else if (back || select) switch_panel(PAUSE, PAUSE_LEAVE);
        break;
    case RESTORE_SAVE:
        if (back || (select && row == 2)) switch_panel(PAUSE, PAUSE_RESTORE);
        else if (select && restore_info[row].section) {
            restore = row == 0 ? CHECKPOINT_MANUAL : CHECKPOINT_AUTO;
            resume_play();
        }
        break;
    default: break;
    }
}

CheckpointSlot atlas_take_restore(void)
{
    CheckpointSlot result = restore;
    restore = CHECKPOINT_NONE;
    return result;
}

bool atlas_saved_for_exit(void) { return save_exit; }

void atlas_prompt_begin(const uint8_t keys[KEY_COUNT], uint32_t pad)
{
    memcpy(previous, keys, sizeof previous);
    previous_pad = pad;
    previous_mouse = mouse_input.left;
    row = 0;
}

int atlas_checkpoint_prompt(const uint8_t keys[KEY_COUNT], uint32_t pad, bool error, CheckpointSlot alternate)
{
    load_font();
    bool offer_alternate = alternate != CHECKPOINT_NONE;
    uint32_t press = pad & ~previous_pad;
    bool confirm = (keys[0x1c] && !previous[0x1c]) || (press & PAD_B);
    bool back = (keys[1] && !previous[1]) || (press & PAD_A);
    if (offer_alternate && ((keys[0x148] && !previous[0x148]) || (keys[0x150] && !previous[0x150]) ||
                   (press & (PAD_UP | PAD_DOWN)))) row = 1-row;
    memcpy(previous, keys, sizeof previous);
    previous_pad = pad;
    bool click = mouse_input.inside && mouse_input.left && !previous_mouse;
    if (pointer_moved() || click) {
        int hit = clicked_panel_row(offer_alternate ? 2 : 1);
        if (hit >= 0) { row = hit; confirm |= click; }
    }
    previous_mouse = mouse_input.left;
    const char *items[] = {error ? "Return to title" : "Restore autosave",
                           error ? (alternate == CHECKPOINT_MANUAL ? "Try manual save" : "Try mission autosave") :
                                   "Continue to results"};
    draw_panel(error ? "Save could not be restored" : "Out of lives", items, offer_alternate ? 2 : 1, "");
    if (back) return 0;
    if (!confirm) return -1;
    return error ? row : 1-row;
}

void atlas_checkpoint_progress(int percent)
{
    load_font();
    char message[48];
    snprintf(message, sizeof message, "Restoring game    %d%%", percent);
    box(0, 0, W, H, 0x101a20);
    label(54, 190, message);
    box(54, 227, 500, 12, 0x263a48);
    box(54, 227, 5*percent, 12, 0x55aaaf);
    plat_present(pixels, W, H);
}

void atlas_minimap(uint32_t *px, int w, int h)
{
    int cx, cy;
    if (!g_game.map || !hud_map_position(0, &cx, &cy, NULL)) return;
    if (!minimap && waypoint_x < 0) return;
    sample_terrain();
    plan_route(false);
    if (!minimap) return;
    int unit = h / 240;
    if (unit < 1) unit = 1;
    int r = 23 * unit, left = 8 * unit;
    int hud_scale = h / 480;
    if (hud_scale < 1) hud_scale = 1;
    int top = h - 8*unit - 2*r - 1 - hud_bottom_margin()*hud_scale;
    if (top < 0 || left + 2*r >= w) return;
    uint32_t palette[sizeof colors / sizeof *colors];
    for (unsigned i = 0; i < sizeof colors / sizeof *colors; i++) palette[i] = surface_from_xrgb(colors[i]);
    int tx[3] = {waypoint_x, -1, -1}, ty[3] = {waypoint_y, 0, 0};
    for (int i = 1; i <= 2 && show_target; i++)
        if (!hud_map_position(i, &tx[i], &ty[i], NULL)) tx[i] = -1;
    for (int y = 0; y <= 2*r; y++) for (int x = 0; x <= 2*r; x++) {
        int mx = cx + x/unit - 23, my = cy + y/unit - 23;
        uint32_t color = (unsigned)mx < 256 && (unsigned)my < 256 ? palette[terrain[my][mx]] : palette[0];
        if (x == 0 || y == 0 || x == 2*r || y == 2*r) color = surface_from_xrgb(0xb4c5ca);
        px[(top+y)*w + left+x] = color;
    }
    const RouteView view = {px, w, left + 1, top + 1, left + 2*r, top + 2*r,
                            left + r, top + r, cx, cy, unit, 1};
    draw_routes(&view);
    draw_shop_markers(&view,true);
    for (int i = 0; i < places.notes.count; i++) {
        MapNote note = places.notes.points[i];
        note_logo(&view,left+r+(note.x-cx)*unit,top+r+(note.y-cy)*unit,true);
    }
    for (int i = 0; i < 3; i++) {
        if (tx[i] < 0) continue;
        int mx = left + r + (tx[i] - cx)*unit, my = top + r + (ty[i] - cy)*unit;
        for (int j = -unit; j <= unit; j++)
            for (int k = -unit; k <= unit; k++)
                if (abs(j) + abs(k) <= unit)
                    overlay_pixel(&view, mx + j, my + k, surface_from_xrgb(i ? 0xff5555 : 0xffbe38), false);
    }
    for (int j = -unit; j <= unit; j++)
        for (int k = -unit; k <= unit; k++)
            if (abs(j) + abs(k) <= unit)
                overlay_pixel(&view, left + r + j, top + r + k, surface_from_xrgb(0x38e8da), false);

}

void atlas_level_end(void)
{
    memset(&places, 0, sizeof places);
    if (!plat_save_user_file(places_file, &places, sizeof places))
        plat_log("OpenGTA: could not clear the level's place markers");
}

void atlas_level_begin(int section, bool resume)
{
    if (!resume) {
        atlas_level_end();
        places.section = (uint16_t)section;
        return;
    }

    memset(&places, 0, sizeof places);
    places.section = (uint16_t)section;
    size_t size = 0;
    uint8_t *data = plat_load_user_file(places_file, &size);
    if (data && size == sizeof places) {
        LevelPlaces stored;
        memcpy(&stored, data, sizeof stored);
        if (stored.section == places.section && stored.notes.count <= NOTE_LIMIT)
            places.notes = stored.notes;
    }
    free(data);
}

void atlas_reset(void)
{
    if (!prefs_loaded) {
        size_t size = 0;
        uint8_t *saved = plat_load_user_file("atlas-options.bin", &size);
        if (saved && size == 1 && *saved < 32) {
            show_player = (*saved & 1) != 0;
            show_target = (*saved & 2) != 0;
            route_on = (*saved & 4) != 0;
            minimap = (*saved & 8) != 0;
        }
        free(saved);
        prefs_loaded = true;
    }
    restore = CHECKPOINT_NONE;
    binding = previous_mouse = previous_right = save_exit = save_failed = false;
    dragging_map = drag_moved = drag_view = false;
    opened = mute_until_release = terrain_ready = from_pause = false;
    panel = PLAY;
    waypoint_x = -1;
    start_anchor.valid = false;
    memset(goal_anchors, 0, sizeof goal_anchors);
    clear_district_labels();
    for (int i = 0; i < ROUTE_COUNT; i++) {
        routes[i].start = routes[i].end = -1;
        routes[i].length = 0;
    }
    previous_pad = 0;
    memset(previous, 0, sizeof previous);
}

static void set_map_mode(int mode)
{
    show_player = mode > 0;
    show_target = route_on = mode == 2;
    if (mode == 0) waypoint_x = -1;
    save_options();
}

static void toggle_waypoint(int x, int y)
{
    if (waypoint_x == x && waypoint_y == y) waypoint_x = -1;
    else {
        waypoint_x = x;
        waypoint_y = y;
        if (!route_on) {
            route_on = true;
            save_options();
        }
    }
}

static void map_pointer_tile(int zoom_level, int *x, int *y)
{
    int vx = map_view_center(cx,W,zoom_level), vy = map_view_center(cy,BOTTOM-TOP,zoom_level);
    *x = clamp(vx + (int)lroundf((mouse_input.x*W-CX)*8/(zoom_level*11) + (vx == cx ? stick_x : 0)));
    *y = clamp(vy + (int)lroundf((mouse_input.y*H-CY)*8/(zoom_level*11) + (vy == cy ? stick_y : 0)));
}

static void pan_map(const uint8_t *keys, uint32_t pad)
{
    if (analog_active()) {
        pad &= ~(PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT);
        pad |= (uint32_t)analog_pad.dpad << 8;
    }
    int x = !!(keys[0x14d] || (pad & PAD_RIGHT)) - !!(keys[0x14b] || (pad & PAD_LEFT));
    int y = !!(keys[0x150] || (pad & PAD_DOWN)) - !!(keys[0x148] || (pad & PAD_UP));
    cx = clamp(cx+x);
    cy = clamp(cy+y);
    if (x || y) {
        stick_x = stick_y = 0;
        return;
    }
    if (!analog_walking()) return;
    float ax = analog_pad.x/32768.0f, ay = -analog_pad.y/32768.0f;
    float strength = sqrtf(ax*ax + ay*ay);
    float fraction = (fminf(strength,1.0f) - 0.24f)/0.76f;
    float speed = 3.0f*fraction*fraction*2/zoom;
    stick_x += speed*ax/strength;
    stick_y += speed*ay/strength;
    cx = clamp(cx + (int)stick_x);
    cy = clamp(cy + (int)stick_y);
    stick_x -= (int)stick_x;
    stick_y -= (int)stick_y;
    if ((cx == 0 && stick_x < 0) || (cx == 255 && stick_x > 0)) stick_x = 0;
    if ((cy == 0 && stick_y < 0) || (cy == 255 && stick_y > 0)) stick_y = 0;
}

static void map_drawer_frame(const uint8_t *edge, uint32_t press, bool click, bool hover)
{
    if (edge[0x148] || (press & PAD_UP)) row = (row+MAP_ROWS-1)%MAP_ROWS;
    if (edge[0x150] || (press & PAD_DOWN)) row = (row+1)%MAP_ROWS;
    int mx = (int)(mouse_input.x*W), my = (int)(mouse_input.y*H);
    bool select = edge[0x1c] || (press & PAD_B);
    if ((click || hover) && mx < DRAWER_W && my >= MAP_ROW_TOP && my < MAP_ROW_TOP+MAP_ROWS*MAP_ROW_H) {
        row = (my-MAP_ROW_TOP)/MAP_ROW_H;
        select |= click;
    }
    if (!select) return;
    if (row < 3) set_map_mode(row);
    else {
        bool *flags[] = {&show_player, &show_target, &route_on, &minimap};
        *flags[row-3] = !*flags[row-3];
        save_options();
    }
    plan_route(true);
}

bool atlas_frame(uint8_t keys[KEY_COUNT], uint32_t pad)
{
    bool click = mouse_input.inside && mouse_input.left && !previous_mouse;
    bool hover = pointer_moved();
    bool mouse_up = previous_mouse && !mouse_input.left;
    bool right_click = mouse_input.inside && mouse_input.right && !previous_right;
    previous_mouse = mouse_input.left;
    previous_right = mouse_input.right;
    uint8_t edge[KEY_COUNT];
    for (int i = 0; i < KEY_COUNT; i++)
        edge[i] = keys[i] && !previous[i];
    memcpy(previous, keys, sizeof previous);
    uint32_t press = pad & ~previous_pad;
    previous_pad = pad;
    if (mute_until_release) {
        /* Let the resume/close buttons go without blocking on held movement. */
        if (keys[1] || keys[0x1c] || keys[0x32] || keys[0x3b] ||
            (pad & (PAD_A | PAD_B | PAD_START | PAD_SELECT)) || mouse_input.left) return true;
        mute_until_release = false;
    }
    if (panel != PLAY && panel != MAP_OPTIONS) { panel_frame(edge, press, click, hover); paint_panel(); return true; }
    if (!g_game.map) return false;
    if (!opened && (edge[1] || edge[0x3b] || (press & PAD_START))) {
        load_font();
        save_failed = false;
        switch_panel(PAUSE, 0);
        paint_panel();
        return true;
    }
    bool map_key = (edge[0x32] && !hud_wants_key(0x32)) || (press & PAD_SELECT);
    if (opened && (map_key || (edge[1] && panel == PLAY))) {
        if (from_pause) {
            opened = from_pause = false;
            switch_panel(PAUSE, 1);
            paint_panel();
        } else resume_play();
        return true;
    }
    if (!opened && map_key) { open_map(); draw(); return true; }
    if (!opened) return false;
    int mx = (int)(mouse_input.x*W), my = (int)(mouse_input.y*H);
    bool options_button = click && mx >= W-163 && my >= 0 && my < TOP;
    if (edge[0x23] || (press & PAD_Y) || options_button ||
        (panel == MAP_OPTIONS && (edge[1] || (press & PAD_A)))) {
        panel = panel == MAP_OPTIONS ? PLAY : MAP_OPTIONS;
        row = 0;
        dragging_map = false;
        draw();
        return true;
    }
    if (panel == MAP_OPTIONS) {
        map_drawer_frame(edge,press,click,hover);
        draw();
        return true;
    }
    bool in_map = mouse_input.inside && my >= TOP && my < BOTTOM;
    if (click && in_map) {
        dragging_map = true;
        drag_moved = false;
        drag_begin_x = mouse_input.x*W;
        drag_begin_y = mouse_input.y*H;
        drag_x = view_x + (view_x == cx ? stick_x : 0);
        drag_y = view_y + (view_y == cy ? stick_y : 0);
    }
    if (dragging_map && mouse_input.left) {
        float dx = mouse_input.x*W-drag_begin_x, dy = mouse_input.y*H-drag_begin_y;
        drag_moved |= dx*dx + dy*dy >= 16;
        if (drag_moved) {
            drag_view = true;
            float x = fmaxf(0,fminf(255,drag_x-dx*8/(zoom*11)));
            float y = fmaxf(0,fminf(255,drag_y-dy*8/(zoom*11)));
            cx = (int)lroundf(x);
            cy = (int)lroundf(y);
            stick_x = x-cx;
            stick_y = y-cy;
        }
    } else if (!dragging_map) {
        pan_map(keys,pad);
    }
    bool wheel = in_map && mouse_input.wheel != 0 && !dragging_map;
    int zoom_before = zoom;
    if ((edge[0x0d] || (press & PAD_R) || (wheel && mouse_input.wheel < 0)) && zoom < 8) zoom *= 2;
    else if ((edge[0x0c] || (press & PAD_L) || (wheel && mouse_input.wheel > 0)) && zoom > 1) zoom /= 2;
    if (wheel && zoom != zoom_before) {
        int before_x, before_y, after_x, after_y;
        map_pointer_tile(zoom_before,&before_x,&before_y);
        map_pointer_tile(zoom,&after_x,&after_y);
        cx = clamp(cx + before_x - after_x);
        cy = clamp(cy + before_y - after_y);
    }
    for (int i = 0; i < 3; i++)
        if (edge[2+i]) set_map_mode(i);
    if (edge[0x2e] || (press & PAD_B)) {
        hud_map_position(0, &cx, &cy, NULL);
        drag_view = false;
        stick_x = stick_y = 0;
    }
    if (edge[0x19] || edge[0x14] || edge[0x13]) {
        if (edge[0x19]) show_player = !show_player;
        if (edge[0x14]) show_target = !show_target;
        if (edge[0x13]) route_on = !route_on;
        save_options();
    }
    if (edge[0x1c] || (press & PAD_A)) toggle_waypoint(cx,cy);
    if (edge[0x22] || (press & PAD_X)) toggle_note(cx,cy);
    if (in_map && (right_click || (dragging_map && mouse_up && !drag_moved))) {
        int x,y;
        map_pointer_tile(zoom,&x,&y);
        if (right_click) toggle_note(x,y);
        else toggle_waypoint(x,y);
    }
    if (mouse_up) dragging_map = false;
    plan_route(false);
    draw();
    return true;
}

bool atlas_is_open(void) { return panel != PLAY || opened || mute_until_release; }

void atlas_shutdown(void)
{
    clear_district_labels();
    font_free(font);
    font = NULL;
}
