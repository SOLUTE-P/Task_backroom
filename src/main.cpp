// 后室 Backrooms —— 计算机图形图像处理上机作业
// 技术栈: C++ / OpenGL 3.3 Core / GLFW / GLAD / GLM
// 说明: 顶点/片元着色器为独立 .vert/.frag 文件, 运行时从磁盘读取编译;
//       所有几何与纹理均由代码运行时生成, 无外部图片/模型/音频。
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include "Shader.h"
#include "Camera.h"

#include <vector>
#include <array>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cmath>
#include <algorithm>
#include <random>
#include <iostream>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

// ---------------- 全局常量 ----------------
static const int GRID = 25;          // 布局网格 25x25
static const float CELL = 2.2f;      // 每格边长(米)
static const float WALL_H = 2.7f;    // 墙高(米)
static const float EYE = 1.6f;       // 视高
static const float RADIUS = 0.32f;   // 碰撞半径
static const int MAX_LIGHTS = 16;

// ---------------- 随机布局数据 ----------------
static std::mt19937 rng((unsigned)time(nullptr));
static int openCell[GRID][GRID];             // 1=可行走
static float floorH[GRID][GRID];             // 每格地面高度(坡道)
static float cellHash[GRID][GRID];           // 每格随机哈希(灯光/氛围用)
static std::vector<glm::vec3> lightPos;      // 荧光灯点光源位置
static std::vector<int> lightCellI, lightCellJ;
static std::vector<float> lightBase;         // 每盏灯亮度(远处灯更暗)
static std::vector<float> lightPhase;        // 远处灯缓慢熄灭相位
static int specialLight = -1;                // "坏灯"索引(低恐慢闪)
static int darkZoneI = -1, darkZoneJ = -1;   // 无灯暗区中心
static int portalI = -1, portalJ = -1, portalSide = 0;   // 黑洞门洞
static std::vector<std::array<int, 3>> stainWalls;       // 人形阴影渍墙
static glm::vec3 entityPos(0);                           // 远处人影实体
static float entityFade = 1.f;                           // 走近淡出
static float ghostX = 0, ghostZ = 0;                     // 小地图幽灵红点(格坐标)
static int ghostTI = 0, ghostTJ = 0;                     // 幽灵目标格
static float ghostTimer = 0;

struct Vertex { glm::vec3 pos; glm::vec3 nrm; glm::vec2 uv; float kind; };
// kind: 0 墙纸 1 地毯 2 天花板 3 荧光灯面板
static std::vector<Vertex> sceneVerts;

static GLFWwindow* g_window = nullptr;
static int g_winW = 1280, g_winH = 720;
static float g_delta = 0.0f, g_last = 0.0f;
static Camera g_camera(glm::vec3(0, EYE, 0));
static bool g_firstMouse = true;
static double g_lastX = 0, g_lastY = 0;

// ---------------- 小工具 ----------------
static float frand() { return std::uniform_real_distribution<float>(0.f, 1.f)(rng); }
static int irand(int n) { return std::uniform_int_distribution<int>(0, n - 1)(rng); }
static float hash2(int i, int j) {
    unsigned h = (unsigned)(i * 374761393 + j * 668265263) ^ 0x5bf03635u;
    h = (h ^ (h >> 13)) * 1274126177u; h ^= h >> 16;
    return (h & 0xffff) / 65535.f;
}
static bool inGrid(int i, int j) { return i >= 0 && j >= 0 && i < GRID && j < GRID; }
// 由 Yaw/Pitch 重算相机朝向向量(截图摆机位用)
static void refreshCamVectors() {
    glm::vec3 front;
    front.x = cos(glm::radians(g_camera.Yaw)) * cos(glm::radians(g_camera.Pitch));
    front.y = sin(glm::radians(g_camera.Pitch));
    front.z = sin(glm::radians(g_camera.Yaw)) * cos(glm::radians(g_camera.Pitch));
    g_camera.Front = glm::normalize(front);
    g_camera.Right = glm::normalize(glm::cross(g_camera.Front, g_camera.WorldUp));
    g_camera.Up = glm::normalize(glm::cross(g_camera.Right, g_camera.Front));
}
static float cellX(int i) { return (i - GRID / 2) * CELL; }
static float cellZ(int j) { return (j - GRID / 2) * CELL; }

// 坡道线段: 高度沿轴向线性变化, 解析求值保证连续平滑
struct Ramp { float ax, az, bx, bz, h0, h1; };
static std::vector<Ramp> g_ramps;
static float heightAt(float x, float z) {
    float h = 0.f;
    for (const Ramp& r : g_ramps) {
        float dx = r.bx - r.ax, dz = r.bz - r.az;
        float len2 = dx * dx + dz * dz;
        if (len2 < 1e-6f) continue;
        float t = ((x - r.ax) * dx + (z - r.az) * dz) / len2;
        t = std::min(std::max(t, 0.f), 1.f);
        float px = r.ax + dx * t, pz = r.az + dz * t;
        float d2 = (x - px) * (x - px) + (z - pz) * (z - pz);
        float half = CELL * 0.75f;
        // 平滑衰减到 0, 保证任意位置地面高度连续(分支接坡道处无悬崖)
        float w = 1.f - std::min(std::max((sqrtf(d2) - half * 0.55f) / (half * 0.45f), 0.f), 1.f);
        w = w * w * (3.f - 2.f * w);
        h += (r.h0 + (r.h1 - r.h0) * t) * w;
    }
    return h;
}
static int cellOf(float x, float z, int& i, int& j) {
    i = (int)floorf(x / CELL + GRID / 2.0f);
    j = (int)floorf(z / CELL + GRID / 2.0f);
    return inGrid(i, j) && openCell[i][j];
}
// 碰撞: 玩家圆与"实心格" AABB 检测
static bool collides(float x, float z) {
    float fi = x / CELL + GRID / 2.0f, fj = z / CELL + GRID / 2.0f;
    int i0 = (int)floorf(fi - RADIUS / CELL), i1 = (int)floorf(fi + RADIUS / CELL);
    int j0 = (int)floorf(fj - RADIUS / CELL), j1 = (int)floorf(fj + RADIUS / CELL);
    for (int i = i0; i <= i1; ++i) for (int j = j0; j <= j1; ++j) {
        if (inGrid(i, j) && openCell[i][j]) continue;
        float minX = cellX(i) - CELL / 2, maxX = minX + CELL;
        float minZ = cellZ(j) - CELL / 2, maxZ = minZ + CELL;
        float nx = std::min(std::max(x, minX), maxX);
        float nz = std::min(std::max(z, minZ), maxZ);
        float dx = x - nx, dz = z - nz;
        if (dx * dx + dz * dz < RADIUS * RADIUS) return true;
    }
    return false;
}

// ---------------- 布局生成 ----------------
static void carveRect(int x0, int j0, int x1, int j1) {
    for (int i = std::min(x0, x1); i <= std::max(x0, x1); ++i)
        for (int j = std::min(j0, j1); j <= std::max(j0, j1); ++j)
            if (inGrid(i, j)) openCell[i][j] = 1;
}
struct Seg { int x0, j0, x1, j1; };
static std::vector<Seg> g_segs;

static void genLayout() {
    memset(openCell, 0, sizeof(openCell));
    g_segs.clear();
    int cx = GRID / 2, cz = GRID / 2;
    // 主走廊(保底 >= 4 段)
    int len = 7 + irand(4);
    carveRect(cx, cz, cx + len, cz); g_segs.push_back({ cx, cz, cx + len, cz });
    int ex = cx + len, ez = cz;
    // 随机游走延伸, 带转角
    int dirI = 1, dirJ = 0;
    for (int s = 0; s < 5; ++s) {
        // 转弯: 垂直方向
        int ni = -dirJ, nj = dirI;
        if (frand() < 0.5f) { ni = dirJ; nj = -dirI; }
        dirI = ni; dirJ = nj;
        len = 4 + irand(5);
        int nx = std::min(std::max(ex + dirI * len, 2), GRID - 3);
        int nz = std::min(std::max(ez + dirJ * len, 2), GRID - 3);
        carveRect(ex, ez, nx, nz); g_segs.push_back({ ex, ez, nx, nz });
        ex = nx; ez = nz;
        if (frand() < 0.6f) { // 再转一次形成 L/Z 形
            int ti = -dirJ, tj = dirI;
            if (frand() < 0.5f) { ti = dirJ; tj = -dirI; }
            len = 3 + irand(4);
            int tx = std::min(std::max(ex + ti * len, 2), GRID - 3);
            int tz = std::min(std::max(ez + tj * len, 2), GRID - 3);
            carveRect(ex, ez, tx, tz); g_segs.push_back({ ex, ez, tx, tz });
            ex = tx; ez = tz; dirI = ti; dirJ = tj;
        }
    }
    // 分支(>=2): 从已有走廊中段垂直伸出, 末端小房间
    int branches = 2 + irand(2);
    for (int b = 0; b < branches; ++b) {
        const Seg& sg = g_segs[irand((int)g_segs.size())];
        int bi = sg.x0 + irand(abs(sg.x1 - sg.x0) + 1);
        int bj = sg.j0 + irand(abs(sg.j1 - sg.j0) + 1);
        int di = 0, dj = 0;
        if (sg.x0 == sg.x1) { di = frand() < 0.5f ? 1 : -1; }
        else { dj = frand() < 0.5f ? 1 : -1; }
        len = 3 + irand(4);
        int nx = std::min(std::max(bi + di * len, 2), GRID - 3);
        int nz = std::min(std::max(bj + dj * len, 2), GRID - 3);
        carveRect(bi, bj, nx, nz); g_segs.push_back({ bi, bj, nx, nz });
        carveRect(nx - 1, nz - 1, nx + 1, nz + 1); // 小房间
    }
    // 统计走廊段数, 不足 6 则补
    while ((int)g_segs.size() < 6) {
        const Seg& sg = g_segs[irand((int)g_segs.size())];
        int bi = sg.x0, bj = sg.j0;
        int di = sg.x0 == sg.x1 ? 1 : 0, dj = 1 - di;
        if (frand() < 0.5f) di = -di, dj = -dj;
        int nx = std::min(std::max(bi + di * 4, 2), GRID - 3);
        int nz = std::min(std::max(bj + dj * 4, 2), GRID - 3);
        carveRect(bi, bj, nx, nz); g_segs.push_back({ bi, bj, nx, nz });
    }
    // 每格随机哈希
    for (int i = 0; i < GRID; ++i) for (int j = 0; j < GRID; ++j)
        cellHash[i][j] = hash2(i, j);
    // 坡道: 连续平滑斜面: 记录坡道线段, heightAt 解析求值
    g_ramps.clear();
    // 第一条坡道固定主走廊(长度保底>=7), 确保"必有坡道"硬性约束
    auto addRamp = [&](const Seg& sg, float sign) {
        Ramp rp;
        rp.ax = cellX(sg.x0); rp.az = cellZ(sg.j0);
        rp.bx = cellX(sg.x1); rp.bz = cellZ(sg.j1);
        rp.h0 = 0.f;
        rp.h1 = sign * (0.7f + frand() * 0.7f);
        g_ramps.push_back(rp);
    };
    addRamp(g_segs[0], 1.f);
    for (int tries = 0; tries < 40 && g_ramps.size() < 2; ++tries) {
        int k = irand((int)g_segs.size());
        if (k == 0) continue;
        const Seg& sg = g_segs[k];
        int L = std::max(abs(sg.x1 - sg.x0), abs(sg.j1 - sg.j0));
        if (L >= 3) { addRamp(sg, -1.f); break; }
    }
    for (int i = 0; i < GRID; ++i) for (int j = 0; j < GRID; ++j)
        floorH[i][j] = heightAt(cellX(i), cellZ(j));
    // 灯位: 出生点保底 + 每条走廊段中点一盏
    lightPos.clear(); lightCellI.clear(); lightCellJ.clear();
    lightBase.clear(); lightPhase.clear();
    auto addLight = [&](int i, int j) {
        if ((int)lightPos.size() >= MAX_LIGHTS) return;
        lightPos.push_back(glm::vec3(cellX(i), floorH[i][j] + WALL_H - 0.15f, cellZ(j)));
        lightCellI.push_back(i); lightCellJ.push_back(j);
        float d = glm::length(glm::vec2(cellX(i) - cellX(cx), cellZ(j) - cellZ(cz)));
        lightBase.push_back(d < 10.f ? 1.f : 0.6f);
        lightPhase.push_back(frand() * 6.283f);
    };
    addLight(cx, cz);
    for (const Seg& sg : g_segs) {
        int mi = (sg.x0 + sg.x1) / 2, mj = (sg.j0 + sg.j1) / 2;
        if (inGrid(mi, mj) && openCell[mi][mj]) addLight(mi, mj);
    }
    // 黑洞门洞: 分支小房间里挑一面实墙
    portalI = portalJ = -1;
    {
        const Seg& sg = g_segs.back();
        int ri = sg.x1, rj = sg.j1;
        const int dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        // 房间中心四邻皆通, 沿 3x3 外圈找带实墙的格
        for (int di = -1; di <= 1 && portalI < 0; ++di)
            for (int dj = -1; dj <= 1 && portalI < 0; ++dj) {
                int ci = ri + di, cj = rj + dj;
                if (!inGrid(ci, cj) || !openCell[ci][cj]) continue;
                for (int k = 0; k < 4; ++k) {
                    int ni = ci + dirs[k][0], nj = cj + dirs[k][1];
                    if (!inGrid(ni, nj) || !openCell[ni][nj]) { portalI = ci; portalJ = cj; portalSide = k; break; }
                }
            }
    }
    // 人形阴影渍: 随机挑几面走廊实墙
    stainWalls.clear();
    for (int i = 1; i < GRID - 1 && (int)stainWalls.size() < 5; ++i)
        for (int j = 1; j < GRID - 1 && (int)stainWalls.size() < 5; ++j) {
            if (!openCell[i][j] || cellHash[i][j] > 0.10f) continue;
            const int dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            for (int k = 0; k < 4; ++k) {
                int ni = i + dirs[k][0], nj = j + dirs[k][1];
                if (inGrid(ni, nj) && openCell[ni][nj]) continue;
                // 墙两侧须通畅, 保证是走廊整面墙而非转角窄墙
                int ti = dirs[k][1], tj = dirs[k][0];
                if (!inGrid(i + ti, j + tj) || !openCell[i + ti][j + tj]) continue;
                if (!inGrid(i - ti, j - tj) || !openCell[i - ti][j - tj]) continue;
                stainWalls.push_back({ i, j, k }); break;
            }
        }
    // 人影实体: 主走廊远端, 出生点一眼能望到
    {
        const Seg& m = g_segs[0];
        int ei2 = std::max(m.x0 + 2, m.x1 - 2); // 离尽头墙至少两格, 避免深度冲突
        entityPos = glm::vec3(cellX(ei2), heightAt(cellX(ei2), cellZ(m.j0)), cellZ(m.j0));
    }
    // 保底: 极端布局下门洞/阴影渍仍须存在(截图7/8依赖)
    if (portalI < 0) {
        const int dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        for (int i = 1; i < GRID - 1 && portalI < 0; ++i)
            for (int j = 1; j < GRID - 1 && portalI < 0; ++j) {
                if (!openCell[i][j]) continue;
                for (int k = 0; k < 4; ++k) {
                    int ni = i + dirs[k][0], nj = j + dirs[k][1];
                    if (!inGrid(ni, nj) || !openCell[ni][nj]) { portalI = i; portalJ = j; portalSide = k; break; }
                }
            }
    }
    if (stainWalls.empty()) {
        const int dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        for (int i = 1; i < GRID - 1 && stainWalls.empty(); ++i)
            for (int j = 1; j < GRID - 1 && stainWalls.empty(); ++j) {
                if (!openCell[i][j]) continue;
                for (int k = 0; k < 4; ++k) {
                    int ni = i + dirs[k][0], nj = j + dirs[k][1];
                    if (!inGrid(ni, nj) || !openCell[ni][nj]) { stainWalls.push_back({ i, j, k }); break; }
                }
            }
    }
    // 小地图幽灵: 随机开放格起步
    for (int tries = 0; tries < 200; ++tries) {
        int gi = irand(GRID), gj = irand(GRID);
        if (openCell[gi][gj]) { ghostX = (float)gi; ghostZ = (float)gj; ghostTI = gi; ghostTJ = gj; break; }
    }
    // 坏灯(缓慢不规则暗闪)与无灯暗区
    specialLight = irand((int)lightPos.size());
    // 暗区: 离所有灯最远的可行走格
    float best = -1;
    for (int i = 1; i < GRID - 1; ++i) for (int j = 1; j < GRID - 1; ++j) {
        if (!openCell[i][j]) continue;
        float d = 1e9f;
        for (auto& p : lightPos) d = std::min(d, glm::length(glm::vec2(cellX(i) - p.x, cellZ(j) - p.z)));
        if (d > best) { best = d; darkZoneI = i; darkZoneJ = j; }
    }
}

// ---------------- 几何生成 ----------------
static void pushQuad(glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d,
                     glm::vec3 n, float u0, float v0, float u1, float v1, float kind) {
    Vertex va{ a, n, {u0, v0}, kind }, vb{ b, n, {u1, v0}, kind },
           vc{ c, n, {u1, v1}, kind }, vd{ d, n, {u0, v1}, kind };
    sceneVerts.insert(sceneVerts.end(), { va, vb, vc, va, vc, vd });
}
static void buildGeometry() {
    sceneVerts.clear();
    const float T = 0.12f; // 墙厚
    for (int i = 0; i < GRID; ++i) for (int j = 0; j < GRID; ++j) {
        if (!openCell[i][j]) continue;
        float x = cellX(i), z = cellZ(j);
        float x0 = x - CELL / 2, x1 = x + CELL / 2, z0 = z - CELL / 2, z1 = z + CELL / 2;
        // 四角精确取坡面高度, 相邻格共享角点 -> 无缝连续斜面
        float h00 = heightAt(x0, z0), h10 = heightAt(x1, z0), h11 = heightAt(x1, z1), h01 = heightAt(x0, z1);
        float u0 = x / CELL, u1 = u0 + 1, v0 = z / CELL, v1 = v0 + 1;
        // 地毯(地面)与天花板
        pushQuad({ x0, h00, z0 }, { x1, h10, z0 }, { x1, h11, z1 }, { x0, h01, z1 },
                 { 0, 1, 0 }, u0, v0, u1, v1, 1);
        pushQuad({ x0, h01 + WALL_H, z1 }, { x1, h11 + WALL_H, z1 }, { x1, h10 + WALL_H, z0 }, { x0, h00 + WALL_H, z0 },
                 { 0, -1, 0 }, u0, v0, u1, v1, 2);
        // 四面: 邻格实心则建墙
        auto wall = [&](int ni, int nj, int side) {
            if (inGrid(ni, nj) && openCell[ni][nj]) return;
            float wu0 = (side < 2 ? z : x) / CELL, wu1 = wu0 + 1;
            float wv0 = 0.f, wv1 = WALL_H / CELL;
            // 墙顶取本格最高角点, 确保与天花板完全闭合, 不留黑缝
            float top = std::max(std::max(h00, h10), std::max(h11, h01)) + WALL_H;
            // 墙面置于格边界上, 与地面/天花板边缘完全重合, 杜绝缝隙
            if (side == 0) {      // -X 墙, 法向 +X
                pushQuad({ x0, h01, z1 }, { x0, h00, z0 }, { x0, top, z0 }, { x0, top, z1 }, { 1, 0, 0 }, wu0, wv0, wu1, wv1, 0);
            } else if (side == 1) { // +X 墙, 法向 -X
                pushQuad({ x1, h10, z0 }, { x1, h11, z1 }, { x1, top, z1 }, { x1, top, z0 }, { -1, 0, 0 }, wu0, wv0, wu1, wv1, 0);
            } else if (side == 2) { // -Z 墙, 法向 +Z
                pushQuad({ x0, h00, z0 }, { x1, h10, z0 }, { x1, top, z0 }, { x0, top, z0 }, { 0, 0, 1 }, wu0, wv0, wu1, wv1, 0);
            } else {                // +Z 墙, 法向 -Z
                pushQuad({ x1, h11, z1 }, { x0, h01, z1 }, { x0, top, z1 }, { x1, top, z1 }, { 0, 0, -1 }, wu0, wv0, wu1, wv1, 0);
            }
            (void)T;
        };
        wall(i - 1, j, 0); wall(i + 1, j, 1); wall(i, j - 1, 2); wall(i, j + 1, 3);
    }
    // 荧光灯面板(发光几何, 与点光源位置对应)
    for (size_t k = 0; k < lightPos.size(); ++k) {
        glm::vec3 p = lightPos[k];
        float lw = 0.9f, ld = 0.35f, y = p.y + 0.10f;
        // UV.x 编码灯索引, 片元里让灯板亮度跟随该灯光强(闪烁可见)
        pushQuad({ p.x - lw, y, p.z - ld }, { p.x + lw, y, p.z - ld },
                 { p.x + lw, y, p.z + ld }, { p.x - lw, y, p.z + ld },
                 { 0, -1, 0 }, (float)k, 0, (float)k + 1.f, 1, 3);
    }
    // 黑洞门洞几何: 贴在实墙内侧的吸光开口
    if (portalI >= 0) {
        float x = cellX(portalI), z = cellZ(portalJ);
        float hb = heightAt(x, z), y0 = hb + 0.02f, y1 = hb + 2.15f, hw = 0.45f, e = 0.03f;
        if (portalSide == 0)      pushQuad({ x + CELL / 2 - e, y0, z - hw }, { x + CELL / 2 - e, y0, z + hw }, { x + CELL / 2 - e, y1, z + hw }, { x + CELL / 2 - e, y1, z - hw }, { -1, 0, 0 }, 0, 0, 1, 1, 4);
        else if (portalSide == 1) pushQuad({ x - CELL / 2 + e, y0, z + hw }, { x - CELL / 2 + e, y0, z - hw }, { x - CELL / 2 + e, y1, z - hw }, { x - CELL / 2 + e, y1, z + hw }, { 1, 0, 0 }, 0, 0, 1, 1, 4);
        else if (portalSide == 2) pushQuad({ x + hw, y0, z + CELL / 2 - e }, { x - hw, y0, z + CELL / 2 - e }, { x - hw, y1, z + CELL / 2 - e }, { x + hw, y1, z + CELL / 2 - e }, { 0, 0, -1 }, 0, 0, 1, 1, 4);
        else                      pushQuad({ x - hw, y0, z - CELL / 2 + e }, { x + hw, y0, z - CELL / 2 + e }, { x + hw, y1, z - CELL / 2 + e }, { x - hw, y1, z - CELL / 2 + e }, { 0, 0, 1 }, 0, 0, 1, 1, 4);
    }
    // 人形阴影渍几何: 整面墙叠加痕渍(kind 5)
    for (const auto& sw : stainWalls) {
        int i = sw[0], j = sw[1], s = sw[2];
        float x = cellX(i), z = cellZ(j);
        float x0 = x - CELL / 2, x1 = x + CELL / 2, z0 = z - CELL / 2, z1 = z + CELL / 2;
        float h00 = heightAt(x0, z0), h10 = heightAt(x1, z0), h11 = heightAt(x1, z1), h01 = heightAt(x0, z1);
        float top = std::max(std::max(h00, h10), std::max(h11, h01)) + WALL_H, e = 0.02f;
        // 墙面 UV: u 沿墙水平方向, v 从地面向上(0~墙高), 人形渍才能立起来
        float u0 = (s < 2 ? z : x) / CELL, v0 = 0.f, v1 = WALL_H / CELL;
        if (s == 0)      pushQuad({ x1 - e, h10, z0 }, { x1 - e, h11, z1 }, { x1 - e, top, z1 }, { x1 - e, top, z0 }, { -1, 0, 0 }, u0, v0, u0 + 1, v1, 5);
        else if (s == 1) pushQuad({ x0 + e, h01, z1 }, { x0 + e, h00, z0 }, { x0 + e, top, z0 }, { x0 + e, top, z1 }, { 1, 0, 0 }, u0, v0, u0 + 1, v1, 5);
        else if (s == 2) pushQuad({ x1, h11, z1 - e }, { x0, h01, z1 - e }, { x0, top, z1 - e }, { x1, top, z1 - e }, { 0, 0, -1 }, u0, v0, u0 + 1, v1, 5);
        else             pushQuad({ x0, h00, z0 + e }, { x1, h10, z0 + e }, { x1, top, z0 + e }, { x0, top, z0 + e }, { 0, 0, 1 }, u0, v0, u0 + 1, v1, 5);
    }
}
// 人影实体: 独立动态缓冲, 透明剪影在不透明几何之后单独绘制
static std::vector<Vertex> entityVerts;
static GLuint entityVAO = 0, entityVBO = 0;
static void buildEntityGeometry() {
    entityVerts.clear();
    glm::vec3 toCam = glm::normalize(glm::vec3(-entityPos.x, 0.f, -entityPos.z));
    glm::vec3 side = glm::normalize(glm::cross(toCam, glm::vec3(0, 1, 0)));
    // 向相机方向偏移 0.4m, 脱离尽头墙避免深度冲突
    glm::vec3 base = entityPos + toCam * 0.6f;
    float w = 0.50f, y0 = base.y, y1 = y0 + 1.85f;
    glm::vec3 a = base - side * w, b = base + side * w;
    Vertex va{ { a.x, y0, a.z }, toCam, { 0, 0 }, 6 }, vb{ { b.x, y0, b.z }, toCam, { 1, 0 }, 6 },
           vc{ { b.x, y1, b.z }, toCam, { 1, 1 }, 6 }, vd{ { a.x, y1, a.z }, toCam, { 0, 1 }, 6 };
    entityVerts.insert(entityVerts.end(), { va, vb, vc, va, vc, vd });
    if (!entityVAO) { glGenVertexArrays(1, &entityVAO); glGenBuffers(1, &entityVBO); }
    glBindVertexArray(entityVAO);
    glBindBuffer(GL_ARRAY_BUFFER, entityVBO);
    glBufferData(GL_ARRAY_BUFFER, entityVerts.size() * sizeof(Vertex), entityVerts.data(), GL_DYNAMIC_DRAW);
    GLsizei st = sizeof(Vertex);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, (void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, st, (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, st, (void*)(6 * sizeof(float)));
    glEnableVertexAttribArray(3); glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, st, (void*)(8 * sizeof(float)));
}

// ---------------- 小地图 ----------------
static GLuint mapTex = 0; static int mapW = GRID * 6, mapH = GRID * 6;
static std::vector<unsigned char> mapPixels;
static GLuint mapVAO = 0, mapVBO = 0;
static void buildMapBase() {
    mapPixels.assign(mapW * mapH * 4, 0);
    for (int j = 0; j < GRID; ++j) for (int i = 0; i < GRID; ++i) {
        unsigned char r = 18, g = 17, b = 14, a = 235;
        if (openCell[i][j]) {
            float t = std::min(std::max((floorH[i][j] + 1.5f) / 3.f, 0.f), 1.f);
            r = (unsigned char)(150 + 60 * t); g = (unsigned char)(135 + 45 * t); b = (unsigned char)(80 + 30 * t);
        }
        for (int py = 0; py < 6; ++py) for (int px = 0; px < 6; ++px) {
            // 纹理 v 向上, 地图 j 向下 -> 翻转
            int X = i * 6 + px, Y = (GRID - 1 - j) * 6 + (5 - py);
            unsigned char* p = &mapPixels[(Y * mapW + X) * 4];
            p[0] = r; p[1] = g; p[2] = b; p[3] = a;
        }
    }
    if (!mapTex) glGenTextures(1, &mapTex);
    glBindTexture(GL_TEXTURE_2D, mapTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, mapW, mapH, 0, GL_RGBA, GL_UNSIGNED_BYTE, mapPixels.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}
static void drawMapOverlay() {
    // 玩家像素 + 朝向像素, 直接改纹理
    auto put = [&](int X, int Y, unsigned char r, unsigned char g, unsigned char b) {
        if (X < 0 || Y < 0 || X >= mapW || Y >= mapH) return;
        unsigned char* p = &mapPixels[(Y * mapW + X) * 4];
        p[0] = r; p[1] = g; p[2] = b; p[3] = 255;
    };
    buildMapBase();
    float fi = g_camera.Position.x / CELL + GRID / 2.0f, fj = g_camera.Position.z / CELL + GRID / 2.0f;
    int X = (int)(fi * 6), Y = (int)((GRID - 1 - fj) * 6);
    for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) put(X + dx, Y + dy, 255, 80, 60);
    glm::vec3 f = g_camera.Front;
    for (int t = 2; t <= 5; ++t) put(X + (int)(f.x * t), Y - (int)(f.z * t), 255, 220, 120);
    // 幽灵红点: 比玩家暗、略小, 地图坚持"那里有东西"
    int GX = (int)((ghostX + 0.5f) * 6), GY = (int)((GRID - 1 - ghostZ + 0.5f) * 6);
    put(GX, GY, 190, 45, 45); put(GX + 1, GY, 150, 35, 35); put(GX, GY + 1, 150, 35, 35);
    glBindTexture(GL_TEXTURE_2D, mapTex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, mapW, mapH, GL_RGBA, GL_UNSIGNED_BYTE, mapPixels.data());
}

// ---------------- 截图 ----------------
static void saveScreenshot(const char* path) {
    int w = g_winW, h = g_winH;
    std::vector<unsigned char> px(w * h * 3);
    glFinish(); // 确保本帧渲染完成再读像素
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    // 上下翻转
    std::vector<unsigned char> row(w * 3);
    for (int y = 0; y < h / 2; ++y) {
        memcpy(row.data(), &px[y * w * 3], w * 3);
        memcpy(&px[y * w * 3], &px[(h - 1 - y) * w * 3], w * 3);
        memcpy(&px[(h - 1 - y) * w * 3], row.data(), w * 3);
    }
    FILE* fp = nullptr;
    fopen_s(&fp, path, "wb");
    if (!fp) { std::cout << "screenshot open failed: " << path << std::endl; return; }
    fprintf(fp, "P6\n%d %d\n255\n", w, h);
    fwrite(px.data(), 1, px.size(), fp);
    fclose(fp);
    std::cout << "screenshot saved: " << path << std::endl;
}

// ---------------- 回调 ----------------
static void framebuffer_size_callback(GLFWwindow*, int width, int height) {
    g_winW = width; g_winH = height;
    glViewport(0, 0, width, height);
}
static void mouse_callback(GLFWwindow*, double xpos, double ypos) {
    if (g_firstMouse) { g_lastX = xpos; g_lastY = ypos; g_firstMouse = false; }
    g_camera.ProcessMouseMovement((float)(xpos - g_lastX), (float)(g_lastY - ypos));
    g_lastX = xpos; g_lastY = ypos;
}
static void key_callback(GLFWwindow* w, int key, int, int action, int) {
    if (action != GLFW_PRESS) return;
    if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(w, true);
    if (key == GLFW_KEY_F12) saveScreenshot("shot.ppm");
}

// ---------------- 主函数 ----------------
int main(int argc, char** argv) {
    // 截图模式: backrooms.exe --shots outDir [seed]
    bool shotMode = argc >= 3 && std::string(argv[1]) == "--shots";
    std::string outDir = shotMode ? argv[2] : ".";
    if (shotMode) CreateDirectoryA(outDir.c_str(), nullptr); // 输出目录不存在时自动创建
    if (argc >= 4 && shotMode) rng.seed((unsigned)atoi(argv[3]));

    if (!glfwInit()) { std::cout << "glfw init failed\n"; return -1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    g_window = glfwCreateWindow(g_winW, g_winH, "Backrooms", nullptr, nullptr);
    if (!g_window) { std::cout << "window failed\n"; glfwTerminate(); return -1; }
    glfwMakeContextCurrent(g_window);
    glfwSetFramebufferSizeCallback(g_window, framebuffer_size_callback);
    glfwSetCursorPosCallback(g_window, mouse_callback);
    glfwSetKeyCallback(g_window, key_callback);
    glfwSetInputMode(g_window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) { std::cout << "glad failed\n"; return -1; }
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glfwSwapInterval(1);

    genLayout();
    buildGeometry();
    buildEntityGeometry();
    buildMapBase();

    // 出生点: 主走廊起点, 面向走廊
    int si = GRID / 2, sj = GRID / 2;
    g_camera = Camera(glm::vec3(cellX(si) + 0.3f, floorH[si][sj] + EYE, cellZ(sj)), glm::vec3(0, 1, 0), 0.f, 0.f);
    g_camera.MovementSpeed = 3.2f;

    Shader sceneShader("shaders/scene.vert", "shaders/scene.frag");
    Shader mapShader("shaders/map.vert", "shaders/map.frag");

    GLuint VAO, VBO;
    glGenVertexArrays(1, &VAO); glGenBuffers(1, &VBO);
    glBindVertexArray(VAO);
    glBindBuffer(GL_ARRAY_BUFFER, VBO);
    glBufferData(GL_ARRAY_BUFFER, sceneVerts.size() * sizeof(Vertex), sceneVerts.data(), GL_STATIC_DRAW);
    GLsizei stride = sizeof(Vertex);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void*)(6 * sizeof(float)));
    glEnableVertexAttribArray(3); glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, stride, (void*)(8 * sizeof(float)));

    // 小地图四边形 (NDC 右上角)
    float ms = 0.30f, mx = 1.f - ms - 0.03f, my = 1.f - ms - 0.03f;
    float mapQuad[] = {
        mx, my, 0, 0,   mx + ms, my, 1, 0,   mx + ms, my + ms, 1, 1,
        mx, my, 0, 0,   mx + ms, my + ms, 1, 1,   mx, my + ms, 0, 1
    };
    glGenVertexArrays(1, &mapVAO); glGenBuffers(1, &mapVBO);
    glBindVertexArray(mapVAO);
    glBindBuffer(GL_ARRAY_BUFFER, mapVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(mapQuad), mapQuad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));

    // 截图机位: 出生点/坡道/转角/分支房间/暗区/坏灯下
    struct Shot { glm::vec3 pos; float yaw; const char* name; };
    std::vector<Shot> shots;
    shots.push_back({ glm::vec3(cellX(si) + 0.3f, floorH[si][sj] + EYE, cellZ(sj)), 0.f, "shot01" });
    { // 坡道中段
        const Seg& sg = g_segs[0];
        int mi = (sg.x0 + sg.x1) / 2, mj = (sg.j0 + sg.j1) / 2;
        shots.push_back({ glm::vec3(cellX(mi), floorH[mi][mj] + EYE, cellZ(mj)), 0.f, "shot02" });
    }
    { // 转角
        const Seg& sg = g_segs[1];
        shots.push_back({ glm::vec3(cellX(sg.x1), floorH[sg.x1][sg.j1] + EYE, cellZ(sg.j1)), 90.f, "shot03" });
    }
    { // 分支小房间: 面向来路, 展示房间与入口走廊
        const Seg& sg = g_segs.back();
        float yaw4 = glm::degrees(atan2f((float)(sg.j0 - sg.j1), (float)(sg.x0 - sg.x1)));
        shots.push_back({ glm::vec3(cellX(sg.x1), floorH[sg.x1][sg.j1] + EYE, cellZ(sg.j1)), yaw4, "shot04" });
    }
    if (darkZoneI >= 0) {
        // 面向最近的灯, 保证画面有走廊纵深
        float by = 0.f; int bk = 0;
        for (int k = 0; k < (int)lightPos.size(); ++k) {
            float d = glm::length(glm::vec2(lightPos[k].x - cellX(darkZoneI), lightPos[k].z - cellZ(darkZoneJ)));
            if (k == 0 || d < by) { by = d; bk = k; }
        }
        float dyaw = glm::degrees(atan2f(lightPos[bk].z - cellZ(darkZoneJ), lightPos[bk].x - cellX(darkZoneI)));
        shots.push_back({ glm::vec3(cellX(darkZoneI), floorH[darkZoneI][darkZoneJ] + EYE, cellZ(darkZoneJ)), dyaw, "shot05" });
    }
    if (specialLight >= 0) {
        int li = lightCellI[specialLight], lj = lightCellJ[specialLight];
        // 沿走廊朝向: 选有开放邻格的方向
        float yaw6 = 0.f;
        if (inGrid(li + 1, lj) && openCell[li + 1][lj]) yaw6 = 0.f;
        else if (inGrid(li - 1, lj) && openCell[li - 1][lj]) yaw6 = 180.f;
        else if (inGrid(li, lj + 1) && openCell[li][lj + 1]) yaw6 = 90.f;
        else yaw6 = -90.f;
        shots.push_back({ glm::vec3(cellX(li), floorH[li][lj] + EYE, cellZ(lj)), yaw6, "shot06" });
    }
    const int sdirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    if (portalI >= 0) {
        float yaw7 = portalSide == 0 ? 0.f : portalSide == 1 ? 180.f : portalSide == 2 ? 90.f : -90.f;
        // 退到房间内更远一格, 让门洞带墙面环境入镜
        int bi = portalI, bj = portalJ;
        for (int step = 1; step <= 2; ++step) {
            int ti = portalI - sdirs[portalSide][0] * step, tj = portalJ - sdirs[portalSide][1] * step;
            if (inGrid(ti, tj) && openCell[ti][tj]) { bi = ti; bj = tj; } else break;
        }
        shots.push_back({ glm::vec3(cellX(bi), floorH[bi][bj] + EYE, cellZ(bj)), yaw7, "shot07" });
    }
    if (!stainWalls.empty()) {
        const auto& sw = stainWalls[0];
        // 墙前 45° 方向 2.5 米取景: 既不贴墙也不掠射
        float wx = cellX(sw[0]) + sdirs[sw[2]][0] * (CELL / 2);
        float wz = cellZ(sw[1]) + sdirs[sw[2]][1] * (CELL / 2);
        float inx = -(float)sdirs[sw[2]][0], inz = -(float)sdirs[sw[2]][1];
        float tax = (float)sdirs[sw[2]][1], taz = (float)sdirs[sw[2]][0];
        float px = 0, pz = 0; bool found = false;
        for (int sgn = 1; sgn >= -1 && !found; sgn -= 2) {
            float cx = wx + (inx + tax * sgn) * 1.77f;
            float cz = wz + (inz + taz * sgn) * 1.77f;
            int ci, cj;
            if (cellOf(cx, cz, ci, cj)) { px = cx; pz = cz; found = true; }
        }
        if (!found) { px = cellX(sw[0]); pz = cellZ(sw[1]); }
        float yaw8 = glm::degrees(atan2f(wz - pz, wx - px));
        shots.push_back({ glm::vec3(px, heightAt(px, pz) + EYE, pz), yaw8, "shot08" });
    }
    { // 人影实体: 出生点望向主走廊远端
        const Seg& m = g_segs[0];
        float yaw9 = glm::degrees(atan2f(entityPos.z - cellZ(m.j0), entityPos.x - cellX(m.x0)));
        shots.push_back({ glm::vec3(cellX(m.x0) + 0.3f, floorH[m.x0][m.j0] + EYE, cellZ(m.j0)), yaw9, "shot09" });
    }

    int frame = 0, shotIdx = 0;
    double fpsTimer = 0; int fpsCount = 0; float fps = 0;
    g_last = (float)glfwGetTime();

    while (!glfwWindowShouldClose(g_window)) {
        float now = (float)glfwGetTime();
        g_delta = now - g_last; g_last = now;
        glfwPollEvents();

        // WASD 移动 + 碰撞(分轴滑动)
        float v = g_camera.MovementSpeed * g_delta;
        glm::vec3 f2 = glm::normalize(glm::vec3(g_camera.Front.x, 0, g_camera.Front.z));
        glm::vec3 r2 = glm::normalize(glm::cross(f2, glm::vec3(0, 1, 0)));
        glm::vec3 move(0);
        if (glfwGetKey(g_window, GLFW_KEY_W) == GLFW_PRESS) move += f2;
        if (glfwGetKey(g_window, GLFW_KEY_S) == GLFW_PRESS) move -= f2;
        if (glfwGetKey(g_window, GLFW_KEY_D) == GLFW_PRESS) move += r2;
        if (glfwGetKey(g_window, GLFW_KEY_A) == GLFW_PRESS) move -= r2;
        if (glm::length(move) > 0) move = glm::normalize(move) * v;
        float nx = g_camera.Position.x + move.x, nz = g_camera.Position.z + move.z;
        if (!collides(nx, g_camera.Position.z)) g_camera.Position.x = nx;
        if (!collides(g_camera.Position.x, nz)) g_camera.Position.z = nz;
        g_camera.Position.y = heightAt(g_camera.Position.x, g_camera.Position.z) + EYE;

        // ---- 人影实体: 远观存在, 走近(<7m)平滑淡去并换位到远处, 永不接触/无跳吓 ----
        float ed = glm::length(glm::vec2(entityPos.x - g_camera.Position.x, entityPos.z - g_camera.Position.z));
        float ft = std::min(std::max((ed - 4.f) / 3.f, 0.f), 1.f);
        entityFade += (ft - entityFade) * std::min(g_delta * 2.5f, 1.f);
        if (entityFade < 0.05f) {
            for (int tries = 0; tries < 60; ++tries) {
                int ei = irand(GRID), ej = irand(GRID);
                if (!openCell[ei][ej]) continue;
                float d = glm::length(glm::vec2(cellX(ei) - g_camera.Position.x, cellZ(ej) - g_camera.Position.z));
                if (d > 14.f) {
                    entityPos = glm::vec3(cellX(ei), heightAt(cellX(ei), cellZ(ej)), cellZ(ej));
                    entityFade = 0.05f;
                    buildEntityGeometry();
                    break;
                }
            }
        }
        // ---- 小地图幽灵: 画面里不存在, 但地图上缓慢游走 ----
        ghostTimer -= g_delta;
        if (ghostTimer <= 0) {
            ghostTimer = 5.f + frand() * 4.f;
            const int gd[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            int k = irand(4), ni = ghostTI + gd[k][0], nj = ghostTJ + gd[k][1];
            if (inGrid(ni, nj) && openCell[ni][nj]) { ghostTI = ni; ghostTJ = nj; }
        }
        ghostX += (ghostTI - ghostX) * std::min(g_delta * 0.8f, 1.f);
        ghostZ += (ghostTJ - ghostZ) * std::min(g_delta * 0.8f, 1.f);

        // 截图模式: 直接摆机位渲染
        if (shotMode && shotIdx < (int)shots.size()) {
            g_camera.Position = shots[shotIdx].pos;
            g_camera.Yaw = shots[shotIdx].yaw; g_camera.Pitch = 0;
            refreshCamVectors();
            // 截图机位按距离直接定淡出系数, 近机位不出现巨大人影
            float ed2 = glm::length(glm::vec2(entityPos.x - g_camera.Position.x, entityPos.z - g_camera.Position.z));
            entityFade = std::min(std::max((ed2 - 4.f) / 3.f, 0.f), 1.f);
        }

        // ---- 渲染 ----
        glClearColor(0.055f, 0.05f, 0.035f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glm::mat4 proj = glm::perspective(glm::radians(g_camera.Zoom), (float)g_winW / g_winH, 0.05f, 120.f);
        sceneShader.use();
        sceneShader.setMat4("view", g_camera.GetViewMatrix());
        sceneShader.setMat4("proj", proj);
        sceneShader.setVec3("viewPos", g_camera.Position);
        sceneShader.setVec2("res", (float)g_winW, (float)g_winH);
        sceneShader.setFloat("time", now);
        sceneShader.setVec3("entityPos", entityPos);
        sceneShader.setFloat("entityFade", entityFade);
        sceneShader.setInt("numLights", (int)lightPos.size());
        for (int k = 0; k < (int)lightPos.size(); ++k) {
            char name[64];
            sprintf_s(name, "lightPos[%d]", k); sceneShader.setVec3(name, lightPos[k]);
            float inten = lightBase[k];
            if (k == specialLight) {
                // 恐怖片式快抽闪: 每 4 秒爆发约 1.5 秒, 爆发内 12~19Hz 局部快抽
                // 仅此一盏灯及其照亮区域, 环境光不变, 非全屏强闪
                float tS = shotMode ? 0.9f : now; // 截图定格在爆发中
                float cyc = fmodf(tS, 4.0f);
                float env = std::min(std::max(cyc / 0.1f, 0.f), 1.f)
                          * std::min(std::max((1.5f - cyc) / 0.15f, 0.f), 1.f);
                float fl = 0.5f + 0.5f * sinf(tS * 120.0f) * sinf(tS * 73.0f + 2.0f);
                inten *= 1.0f - 0.85f * env * fl;
            } else if (lightBase[k] < 0.9f) {
                // 远处灯缓慢明灭
                float s = 0.5f + 0.5f * sinf(now * 0.11f + lightPhase[k]);
                inten *= 0.35f + 0.65f * s;
                // "熄灭波": 每 45 秒按离出生点距离依次平滑暗下去再恢复
                float d = glm::length(glm::vec2(lightPos[k].x, lightPos[k].z));
                float wt = fmodf(now, 45.0f), onset = d * 0.35f;
                float w = std::min(std::max((wt - onset) / 0.8f, 0.f), 1.f)
                        * std::min(std::max((onset + 6.0f - wt) / 2.0f, 0.f), 1.f);
                inten *= 1.0f - 0.8f * w;
            }
            sprintf_s(name, "lightInt[%d]", k); sceneShader.setFloat(name, inten);
        }
        glBindVertexArray(VAO);
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)sceneVerts.size());
        // 透明人影: 不透明几何之后, 深度只读不写, 混合开启
        glDepthMask(GL_FALSE);
        glBindVertexArray(entityVAO);
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)entityVerts.size());
        glDepthMask(GL_TRUE);


        // 小地图
        drawMapOverlay();
        glDisable(GL_DEPTH_TEST);
        mapShader.use();
        mapShader.setInt("mapTex", 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, mapTex);
        glBindVertexArray(mapVAO);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glEnable(GL_DEPTH_TEST);

        glfwSwapBuffers(g_window);

        // 截图: 每机位渲染两帧后读取
        if (shotMode) {
            ++frame;
            if (frame % 2 == 0) {
                std::string path = outDir + "/" + shots[shotIdx].name + ".ppm";
                saveScreenshot(path.c_str());
                ++shotIdx;
                if (shotIdx >= (int)shots.size()) break;
            }
        }

        // FPS 与坐标 -> 标题栏, 周期刷新
        ++fpsCount; fpsTimer += g_delta;
        if (fpsTimer >= 0.25) {
            fps = fpsCount / (float)fpsTimer; fpsCount = 0; fpsTimer = 0;
            char title[256];
            // 每 37 秒有 3 秒"坐标丢失": 测量仪器失灵式元恐怖
            if (fmodf(now, 37.0f) > 34.0f)
                sprintf_s(title, "Backrooms  FPS: %.0f  pos(--.--, --.--, --.--)", fps);
            else
                sprintf_s(title, "Backrooms  FPS: %.0f  pos(%.2f, %.2f, %.2f)", fps,
                          g_camera.Position.x, g_camera.Position.y, g_camera.Position.z);
            glfwSetWindowTitle(g_window, title);
        }
    }
    glfwTerminate();
    return 0;
}
