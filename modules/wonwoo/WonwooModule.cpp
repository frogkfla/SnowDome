#include "WonwooModule.h"
#include "harim/HarimModule.h"
#include "Geometry.h"
#include <iostream>
#include <GL/glm/gtc/type_ptr.hpp>
#include <cmath>
#include <GL/glfw3.h>
#include <cstddef>
#include <random>
#include <vector>
#include <string>

namespace {
    // 2:    +   .  : y-up,   5.
    constexpr std::size_t SnowCount = 2000;
    constexpr float DepositScale = 900.0f / static_cast<float>(SnowCount);
    constexpr float SnowRadius = 4.8f;
    constexpr float SpawnDiskRadius = 4.4f;
    bool accumulation = true;
    constexpr float GroundY = 0.06f;  //   
    constexpr float SnowPointSize = 5.0f;
    constexpr unsigned int SnowSeed = 2026;

    struct SnowParticle {
        glm::vec3 position;
        float fallSpeed;
        glm::vec3 drift{ 0.0f }; //    
        float phase=0.0f, drag=2.0f, size=1.0f, liftThreshold=.25f, liftHeight=.7f;
        bool settled=false;
    };

    std::vector<SnowParticle> particles;
    std::vector<Vertex> snowVertices; //  3 + 3 + UV2 
    std::mt19937 randomEngine(SnowSeed);
    GLuint snowVAO = 0;
    GLuint snowVBO = 0;

    //     GLFW     .
    bool snowWasEnabled = false;
    float snowWakeBudget=0.0f, snowTurbulence=0.0f, snowSwirl=0.0f, snowUpdraft=0.0f;
    bool rightWasDown = false;
    double previousMouseX = 0.0, previousMouseY = 0.0;
    glm::vec3 screenRight(1.f, 0.f, 0.f), screenUp(0.f, 1.f, 0.f);
    glm::vec3 shakeWind(0.f);
    glm::mat4 cursorInvVP(1.f);
    bool cursorCameraReady = false;
    glm::vec3 cursorTarget(0.f, 2.f, 0.f);
    bool cursorTargetValid = false;
    // V23: shared, slowly varying ambient wind (world coordinates).
    glm::vec3 ambientWind(float t) {
        float gust = .08f + .19f * (.5f + .5f * std::sin(t * .31f));
        return gust * glm::vec3(std::cos(t * .19f), 0.f, std::sin(t * .19f));
    }
    constexpr int FrostBrushCount = 32;
    glm::vec4 frostBrush[FrostBrushCount] = {};
    int frostBrushNext = 0;
    float frostAmount = 0.f;
    void updateFrost(const SceneState& state, float dt) {
        frostAmount = glm::clamp(frostAmount + dt * (state.snowEnabled ? .018f : -.004f), 0.f, 1.f);
        for (auto& b : frostBrush) b.w = glm::max(0.f, b.w - dt * .025f);
        auto* w = glfwGetCurrentContext();
        if (!w || !state.domeVisible || !cursorCameraReady || !glfwGetWindowAttrib(w, GLFW_FOCUSED) || glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_MIDDLE) != GLFW_PRESS) return;
        int width = 0, height = 0; double x = 0, y = 0; glfwGetWindowSize(w, &width, &height);glfwGetCursorPos(w, &x, &y);
        if (width <= 0 || height <= 0)return;
        float nx = 2.f * float(x) / width - 1.f, ny = 1.f - 2.f * float(y) / height;
        glm::vec4 a = cursorInvVP * glm::vec4(nx, ny, -1.f, 1.f), b = cursorInvVP * glm::vec4(nx, ny, 1.f, 1.f);
        if (std::abs(a.w) < 1e-7f || std::abs(b.w) < 1e-7f)return;
        glm::vec3 o = glm::vec3(a) / a.w, d = glm::normalize(glm::vec3(b) / b.w - o);
        float k = glm::dot(o, d), disc = k * k - glm::dot(o, o) + 25.f;
        if (disc < 0.f)return;
        float t = -k - std::sqrt(disc);if (t < 0.f)t = -k + std::sqrt(disc);if (t < 0.f)return;
        glm::vec3 hit = o + t * d;if (hit.y < 0.f)return;
        glm::vec3 n = glm::normalize(hit);
        int last = (frostBrushNext + FrostBrushCount - 1) % FrostBrushCount;
        if (frostBrush[last].w > 0.f && glm::length(n - glm::vec3(frostBrush[last])) < .035f) frostBrush[last].w = 1.f;
        else { frostBrush[frostBrushNext] = glm::vec4(n, 1.f);frostBrushNext = (frostBrushNext + 1) % FrostBrushCount; }
    }

    bool cursorToDome(GLFWwindow* w, double x, double y, glm::vec3& result) {
        int width = 0, height = 0;
        glfwGetWindowSize(w, &width, &height);
        if (!cursorCameraReady || width <= 0 || height <= 0) return false;
        const float nx = 2.f * float(x) / float(width) - 1.f;
        const float ny = 1.f - 2.f * float(y) / float(height);
        glm::vec4 a = cursorInvVP * glm::vec4(nx, ny, -1.f, 1.f);
        glm::vec4 b = cursorInvVP * glm::vec4(nx, ny, 1.f, 1.f);
        if (std::abs(a.w) < 1e-7f || std::abs(b.w) < 1e-7f) return false;
        glm::vec3 o = glm::vec3(a) / a.w;
        glm::vec3 d = glm::normalize(glm::vec3(b) / b.w - o);
        // Closest point on the cursor ray to the dome interior.
        const glm::vec3 center(0.f, 1.8f, 0.f);
        result = o + d * glm::max(0.f, glm::dot(center - o, d));
        result.y = glm::max(.65f, result.y);
        float r = glm::length(result);
        if (r > 3.65f) result *= 3.65f / r;
        return std::isfinite(result.x) && std::isfinite(result.y) && std::isfinite(result.z);
    }
    bool shakeWasActive = false;
    float shakeStrength = 0.0f;
    float shakeDirection = 0.0f;

    GLFWcursorposfun upstreamCursor = nullptr;
    GLFWmousebuttonfun upstreamMouse = nullptr;
    bool cameraSuspended = false;
    void gatedCursor(GLFWwindow* w, double x, double y) {
        const bool right = glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
        if (right) return;
        if (cameraSuspended) {
            cameraSuspended = false;
            if (upstreamMouse && glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS)
                upstreamMouse(w, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0);
        }
        if (upstreamCursor) upstreamCursor(w, x, y);
    }
    void gatedMouse(GLFWwindow* w, int button, int action, int mods) {
        const bool right = glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
        if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS) {
            if (glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS && upstreamMouse)
                upstreamMouse(w, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, mods);
            cameraSuspended = true;
        }
        if (button == GLFW_MOUSE_BUTTON_LEFT && right) {
            cameraSuspended = true;
            return;
        }
        if (upstreamMouse) upstreamMouse(w, button, action, mods);
        if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_RELEASE) {
            if (upstreamMouse && glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS)
                upstreamMouse(w, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, mods);
            cameraSuspended = false;
        }
    }
    void installInputGate() {
        if (auto* w = glfwGetCurrentContext()) {
            auto c = glfwSetCursorPosCallback(w, gatedCursor);
            if (c != gatedCursor) upstreamCursor = c;
            auto m = glfwSetMouseButtonCallback(w, gatedMouse);
            if (m != gatedMouse) upstreamMouse = m;
        }
    }

    void resetShake() {
        rightWasDown = false;
        previousMouseX = previousMouseY = 0.0;
        shakeWasActive = false;
        cursorTargetValid = false;
        shakeWind = glm::vec3(0.f);
        shakeStrength = 0.0f;
        shakeDirection = 0.0f;
    }

    void updateShakeInput(float elapsed, float dt, bool enabled) {
        GLFWwindow* window = glfwGetCurrentContext();
        if (!window || !enabled || !glfwGetWindowAttrib(window, GLFW_FOCUSED)) {
            resetShake();
            return;
        }
        double x = 0.0, y = 0.0;
        glfwGetCursorPos(window, &x, &y);
        const bool down = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
        const bool active = down && glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
        cursorTargetValid = active && cursorToDome(window, x, y, cursorTarget);
        float target = cursorTargetValid ? .72f : 0.f;
        glm::vec3 desiredWind(0.f);
        if (active && shakeWasActive) {
            const float dx = static_cast<float>((x - previousMouseX) / elapsed);
            const float dy = static_cast<float>((previousMouseY - y) / elapsed);
            const float speed = std::sqrt(dx * dx + dy * dy);
            target = glm::max(target, glm::clamp((speed - 30.f) / 650.f, 0.f, 1.f));
            if (speed > 1.f) {
                desiredWind = (screenRight * dx + screenUp * dy) * (target / speed);
                shakeDirection = dx / speed;
            }
        }
        previousMouseX = x;
        previousMouseY = y;
        shakeWasActive = active;
        rightWasDown = active;
        const float rate = target > shakeStrength ? 12.f : 5.f;
        const float response = 1.f - std::exp(-rate * dt);
        shakeStrength += (target - shakeStrength) * response;
        shakeWind += (desiredWind - shakeWind) * (1.f - std::exp(-12.f * dt));
    }


    float randomFloat(float low, float high) {
        return std::uniform_real_distribution<float>(low, high)(randomEngine);
    }

    //      .
    SnowParticle initialParticle() {
        glm::vec3 p;
        do {
            p = glm::vec3(randomFloat(-SnowRadius, SnowRadius),
                randomFloat(GroundY, SnowRadius),
                randomFloat(-SnowRadius, SnowRadius));
        } while (glm::dot(p, p) > SnowRadius * SnowRadius);
        SnowParticle result{p,randomFloat(.10f,.32f)};
        result.phase=randomFloat(0.0f,6.2831853f);
        result.drag=randomFloat(1.4f,3.1f);
        result.size=randomFloat(.55f,1.2f);
        result.liftThreshold=randomFloat(.08f,.72f);
        result.liftHeight=randomFloat(.24f,.94f);
        return result;
    }

    //         .
    void respawn(SnowParticle& particle) {
        float x, z;
        do {
            x = randomFloat(-SpawnDiskRadius, SpawnDiskRadius);
            z = randomFloat(-SpawnDiskRadius, SpawnDiskRadius);
        } while (x * x + z * z > SpawnDiskRadius * SpawnDiskRadius);
        float y = std::sqrt(SnowRadius * SnowRadius - x * x - z * z) - 0.05f;
        particle.position = glm::vec3(x, y, z);
        particle.fallSpeed = randomFloat(.10f,.32f);
        particle.drift = glm::vec3(0.0f);
        particle.settled=false;
    }


    // 3:     /  .
    // main.cpp      .
    float snowDepth = 0.0f; // retained for existing lighting interface
    constexpr int Grid = 81;
    constexpr float FloorHalf = 4.7f;
    constexpr float FloorY = -.045f;
    constexpr float Cell = 2 * FloorHalf / (Grid - 1);
    float heights[Grid][Grid] = {};
    float roofSnow = 0.0f;
    float nightBlend = 0.f;
    struct Shed { glm::vec3 p, v; float size; };
    std::vector<Shed> shed;
    float shedBudget = 0.f;
    float slideTimer = 0.f, iceGrowth = 0.f;
    constexpr std::size_t ShedMax = 180;
    float treeSnow = 0.0f;
    constexpr float TreeX = 1.55f, TreeZ = -.5f;
    constexpr float TreeY[3] = { 1.05f, 1.65f, 2.15f };
    constexpr float TreeR[3] = { 1.15f, .9f, .62f };
    constexpr float TreeH[3] = { 1.4f, 1.25f, 1.05f };
    float treeHeight(float x, float z) {
        float r = std::sqrt((x - TreeX) * (x - TreeX) + (z - TreeZ) * (z - TreeZ));
        float h = -100.f;
        for (int k = 0;k < 3;++k) if (r <= TreeR[k])
            h = glm::max(h, TreeY[k] + TreeH[k] * (.5f - r / TreeR[k]));
        return h;
    }
    bool snowMeshDirty = true;
    GLuint flakeProgram = 0;
    float liftBudget = 0.0f;
    float titleTimer = 1.0f;
    constexpr float VisibleMaxDepth = .42f;
    constexpr float VisibleRoofDepth = .38f;
    // A broad, uneven snow bank, in addition to individual landing deposits.
    void growVisibleSnow(float dt) {
        for (int z = 0; z < Grid; ++z) for (int x = 0; x < Grid; ++x) {
            float wx = x * Cell - FloorHalf, wz = z * Cell - FloorHalf;
            if (wx * wx + wz * wz > 4.55f * 4.55f || (std::abs(wx + .8f) < .95f && std::abs(wz) < .85f)) continue;
            float mound = .5f + .5f * std::sin(wx * 2.4f) * std::cos(wz * 2.1f);
            float cap = .08f + .30f * mound * mound;
            float& h = heights[z][x];
            if (h < cap) h = glm::min(cap, h + dt * (.002f + .006f * mound));
        }
        roofSnow = glm::min(VisibleRoofDepth, roofSnow + .006f * dt);
        treeSnow = glm::min(1.f, treeSnow + .035f * dt);
        snowMeshDirty = true;
    }
    // Slow melt: most apparent when snowfall is disabled, with faster melt near windows.
    void meltSnow(const SceneState& state, float dt) {
        float daylight = 1.f - nightBlend;
        float rate = (.00015f + .0015f * daylight) * (state.snowEnabled ? .16f : 1.f);
        bool changed = false;
        for (int z = 0;z < Grid;++z)for (int x = 0;x < Grid;++x) {
            float& h = heights[z][x];if (h <= 0.f)continue;
            float wx = x * Cell - FloorHalf, wz = z * Cell - FloorHalf;
            float heat = 0.f;
            if (state.houseLight && wz > .77f) {
                for (float lx : {-1.28f, -.3f}) { float dx = wx - lx, dz = wz - .77f;heat += std::exp(-1.7f * (dx * dx + dz * dz)); }
            }
            h = glm::max(0.f, h - dt * (rate + .0017f * heat * (state.snowEnabled ? .22f : 1.f)));changed = true;
        }
        roofSnow = glm::max(0.f, roofSnow - dt * (rate + .0003f * float(state.houseLight)));
        treeSnow = glm::max(0.f, treeSnow - dt * rate * 2.f);
        iceGrowth = glm::max(0.f, iceGrowth - dt * rate);
        if (changed)snowMeshDirty = true;
    }
    void previewSnow() {
        for (auto& row : heights) for (auto& h : row) h = 0.f;
        roofSnow = 0.f;
        growVisibleSnow(100.f);
        roofSnow = VisibleRoofDepth;
        treeSnow = 1.f;
        iceGrowth = .7f;
    }
    void updateWindowTitle(const SceneState& state, bool enabled, float dt) {
        titleTimer += dt;
        if (titleTimer < .25f) return;
        titleTimer = 0.f;
        if (auto* w = glfwGetCurrentContext()) {
            std::string title = "SnowDome | SNOW V23 | N: ";
            title += state.snowEnabled ? "ON" : "OFF";
            title += enabled ? " | G: ON" : " | G: OFF";
            title += " | Roof: " + std::to_string(int(100 * roofSnow / VisibleRoofDepth)) + "%";
            title += " | Tree: " + std::to_string(int(100 * treeSnow)) + "% | Falling: " + std::to_string(shed.size());
            title += " | F6: Preview";
            glfwSetWindowTitle(w, title.c_str());
        }
    }
    int gridIndex(float x) { return glm::clamp(int(std::floor((x + FloorHalf) / Cell + .5f)), 0, Grid - 1); }
    float groundHeight(float x, float z) { return heights[gridIndex(z)][gridIndex(x)]; }
    void deposit(float x, float z, float amount = 1.f) {
        if (std::abs(x + .8f) < .85f && std::abs(z) < .725f) return;
        int ix = gridIndex(x), iz = gridIndex(z);
        for (int j = -5;j <= 5;++j) for (int i = -5;i <= 5;++i) {
            int a = ix + i, b = iz + j;
            if (a < 0 || a >= Grid || b < 0 || b >= Grid) continue;
            float wx = a * Cell - FloorHalf, wz = b * Cell - FloorHalf;
            if (wx * wx + wz * wz > FloorHalf * FloorHalf) continue;
            if (std::abs(wx + .8f) < .85f && std::abs(wz) < .725f) continue;
            heights[b][a] = glm::min(VisibleMaxDepth, heights[b][a] + .003f * DepositScale * amount * std::exp(-.13f * (i * i + j * j)));
        }
        snowMeshDirty = true;
    }
    float roofHeight(float x, float z) {
        const float thickness = glm::max(0.f, roofSnow - .16f) * VisibleRoofDepth / (VisibleRoofDepth - .16f);
        const float rx = 1.35f + thickness * .65f, rz = 1.3f + thickness * .65f;
        const float q = std::sqrt((x + .8f) * (x + .8f) / (rx * rx) + z * z / (rz * rz));
        return q <= 1.f ? 1.875f - .85f * q + thickness * (1.f - q) : -100.f;
    }

    void updateShed(float dt) {
        // No automatic avalanche or large clumps. Only fine flakes detach when shaken.
        if (roofSnow > .19f) iceGrowth = glm::min(1.f, iceGrowth + dt * .045f);
        if (shakeStrength > .3f && rightWasDown) iceGrowth = glm::max(0.f, iceGrowth - dt * .7f);
        if (rightWasDown && shakeStrength > .18f && (roofSnow > .001f || treeSnow > .001f)) {
            shedBudget += dt * 18.f * shakeStrength;
            while (shedBudget >= 1.f && shed.size() < ShedMax) {
                shedBudget -= 1.f;
                bool tree = treeSnow > .001f && (roofSnow <= .001f || randomFloat(0.f, 1.f) < .5f);
                float a = randomFloat(0.f, 6.2831853f), r = randomFloat(.65f, .96f);
                float x, z, y;
                if (tree) {
                    int k = glm::min(2, int(randomFloat(0.f, 3.f)));
                    x = TreeX + TreeR[k] * r * std::cos(a); z = TreeZ + TreeR[k] * r * std::sin(a);
                    y = TreeY[k] + TreeH[k] * (.5f - r) + .04f;
                    treeSnow = glm::max(0.f, treeSnow - .006f);
                }
                else {
                    float thickness = glm::max(0.f, roofSnow - .16f) * VisibleRoofDepth / (VisibleRoofDepth - .16f);
                    x = -.8f + (1.35f + thickness * .65f) * r * std::cos(a);
                    z = (1.3f + thickness * .65f) * r * std::sin(a);
                    y = roofHeight(x, z) + .04f;
                    roofSnow = glm::max(0.f, roofSnow - .003f);
                }
                if (y > 0.f) shed.push_back({ glm::vec3(x,y + .10f,z),glm::vec3(std::cos(a) * randomFloat(.25f,.8f),randomFloat(.05f,.30f),std::sin(a) * randomFloat(.25f,.8f)) + shakeWind * .75f,randomFloat(2.5f,5.0f) });
            }
            shedBudget = glm::min(shedBudget, 1.f);
        }
        else shedBudget = 0.f;
        for (std::size_t i = 0;i < shed.size();) {
            auto& q = shed[i];
            q.v.y += (-.65f - q.v.y) * (1.f - std::exp(-2.f * dt));
            q.v.x *= std::exp(-.8f * dt); q.v.z *= std::exp(-.8f * dt);
            q.p += q.v * dt;
            float radius = glm::length(q.p); if (radius > SnowRadius - .03f) { glm::vec3 n = q.p / radius;q.p = n * (SnowRadius - .03f);q.v -= 1.5f * glm::max(0.f, glm::dot(q.v, n)) * n; }
            if (q.p.y <= glm::max(GroundY, FloorY + groundHeight(q.p.x, q.p.z) + .02f)) {
                if (accumulation) deposit(q.p.x, q.p.z, .8f);
                q = shed.back();shed.pop_back();
            }
            else ++i;
        }
    }

    GLuint lightVAO = 0, lightVBO = 0;
    constexpr int GlowRings = 24;
    constexpr int GlowSegments = 48;
    constexpr int RingVertices = GlowSegments * 6;

    void initializeHouseLight() {
        if (lightVAO) return;
        std::vector<Vertex> vertices;
        auto add = [&](glm::vec3 p, glm::vec3 n) {
            vertices.push_back(Vertex{ p, n, glm::vec2(0.0f) });
            };
        //    z=0.77    z-fighting .
        for (float x : {-1.28f, -0.3f}) {
            const glm::vec3 a(x - .15f, .53f, .772f), b(x + .15f, .53f, .772f);
            const glm::vec3 c(x + .15f, .83f, .772f), d(x - .15f, .83f, .772f);
            const glm::vec3 n(0, 0, 1);
            for (auto p : { a,b,c,a,c,d }) add(p, n);
        }
        //   y=-0.045.      .
        auto point = [](float r, float a) {
            return glm::vec3(-.79f + 1.25f * r * std::cos(a), -.042f,
                1.45f + .70f * r * std::sin(a));
            };
        for (int i = 0; i < GlowRings; ++i) {
            float r0 = float(i) / GlowRings, r1 = float(i + 1) / GlowRings;
            for (int j = 0; j < GlowSegments; ++j) {
                float a = 6.2831853f * j / GlowSegments, b = 6.2831853f * (j + 1) / GlowSegments;
                auto p0 = point(r0, a), p1 = point(r0, b), p2 = point(r1, b), p3 = point(r1, a);
                for (auto p : { p0,p1,p2,p0,p2,p3 }) add(p, glm::vec3(0, 1, 0));
            }
        }
        GLint oldVAO = 0, oldVBO = 0;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &oldVAO);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &oldVBO);
        glGenVertexArrays(1, &lightVAO); glGenBuffers(1, &lightVBO);
        glBindVertexArray(lightVAO); glBindBuffer(GL_ARRAY_BUFFER, lightVBO);
        glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(Vertex), vertices.data(), GL_STATIC_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, position)));
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, normal)));
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, uv)));
        glEnableVertexAttribArray(0); glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
        glBindVertexArray(static_cast<GLuint>(oldVAO)); glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(oldVBO));
    }

    void renderHouseLight(const RenderContext& ctx, const SceneState& state) {
        if (!ctx.program || !lightVAO) return;
        GLint oldProgram = 0, oldVAO = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &oldProgram);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &oldVAO);
        const GLint model = glGetUniformLocation(ctx.program, "uModel"), color = glGetUniformLocation(ctx.program, "uColor"),
            alpha = glGetUniformLocation(ctx.program, "uAlpha"), ambient = glGetUniformLocation(ctx.program, "uAmbient");
        if (model < 0 || color < 0 || alpha < 0 || ambient < 0) return;
        GLfloat oldModel[16], oldColor[3], oldAlpha, oldAmbient;
        glGetUniformfv(ctx.program, model, oldModel); glGetUniformfv(ctx.program, color, oldColor);
        glGetUniformfv(ctx.program, alpha, &oldAlpha); glGetUniformfv(ctx.program, ambient, &oldAmbient);
        GLboolean depthWrite; glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrite);
        const GLboolean blend = glIsEnabled(GL_BLEND);
        GLint sr, dr, sa, da, er, ea;
        glGetIntegerv(GL_BLEND_SRC_RGB, &sr); glGetIntegerv(GL_BLEND_DST_RGB, &dr);
        glGetIntegerv(GL_BLEND_SRC_ALPHA, &sa); glGetIntegerv(GL_BLEND_DST_ALPHA, &da);
        glGetIntegerv(GL_BLEND_EQUATION_RGB, &er); glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &ea);
        glUseProgram(ctx.program); glBindVertexArray(lightVAO);
        const glm::mat4 identity(1.0f);
        glUniformMatrix4fv(model, 1, GL_FALSE, glm::value_ptr(identity));
        //     L   .
        glDisable(GL_BLEND); glDepthMask(GL_TRUE); glUniform1f(alpha, 1.0f);
        glUniform1f(ambient, state.houseLight ? 1.0f : .12f);
        if (state.houseLight) glUniform3f(color, 1.0f, .66f, .22f);
        else glUniform3f(color, .15f, .23f, .32f);
        glDrawArrays(GL_TRIANGLES, 0, 12);
        //          .
        glDepthMask(depthWrite); glBlendFuncSeparate(sr, dr, sa, da); glBlendEquationSeparate(er, ea);
        if (blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
        glUniformMatrix4fv(model, 1, GL_FALSE, oldModel); glUniform3fv(color, 1, oldColor);
        glUniform1f(alpha, oldAlpha); glUniform1f(ambient, oldAmbient);
        glBindVertexArray(static_cast<GLuint>(oldVAO)); glUseProgram(static_cast<GLuint>(oldProgram));
    }

    // Module-local textured surfaces: no changes to shared GLSL or Vertex.
    GLuint surfaceProgram = 0, surfaceVAO[3] = {}, surfaceVBO[3] = {}, surfaceTex[3] = {}, trailVBO = 0;
    GLsizei surfaceCount[3] = {};

    constexpr int GroundGrid = 200;
    std::vector<Vertex> groundVertices;

    constexpr float MaxSnowDepth = .30f;
    GLuint compileSurface(GLenum type, const char* source) {
        GLuint s = glCreateShader(type); glShaderSource(s, 1, &source, nullptr); glCompileShader(s);
        GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) { char log[2048] = {};glGetShaderInfoLog(s, 2048, nullptr, log);std::cerr << log << '\n';glDeleteShader(s);return 0; } return s;
    }

    GLuint transitionProgram = 0, transitionVAO = 0;
    void initializeTransition() {
        const char* vs = R"GLSL(#version 330 core
void main(){vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));gl_Position=vec4(p*2.0-1.0,1.0,1.0);}
)GLSL";
        const char* fs = R"GLSL(#version 330 core
uniform vec4 tint;out vec4 color;
void main(){color=tint;}
)GLSL";
        GLuint v = compileSurface(GL_VERTEX_SHADER, vs), f = compileSurface(GL_FRAGMENT_SHADER, fs);
        if (!v || !f) { if (v)glDeleteShader(v);if (f)glDeleteShader(f);return; }
        GLuint p = glCreateProgram();glAttachShader(p, v);glAttachShader(p, f);glLinkProgram(p);glDeleteShader(v);glDeleteShader(f);
        GLint ok = 0;glGetProgramiv(p, GL_LINK_STATUS, &ok);if (!ok) { glDeleteProgram(p);return; }
        transitionProgram = p;glGenVertexArrays(1, &transitionVAO);
    }
    void renderTransition(const SceneState& state) {
        if (!transitionProgram)return;
        float t = nightBlend * nightBlend * (3.f - 2.f * nightBlend);
        // Muted daylight, warm grey twilight, blue hour, then deep night.
        const glm::vec3 daySky(.42f, .62f, .82f);
        const glm::vec3 duskSky(.48f, .49f, .52f);
        const glm::vec3 blueHour(.16f, .23f, .34f);
        const glm::vec3 nightSky(.025f, .04f, .1f);
        glm::vec3 sky;
        if (t < .40f) sky = glm::mix(daySky, duskSky, glm::smoothstep(0.f, .40f, t));
        else if (t < .76f) sky = glm::mix(duskSky, blueHour, glm::smoothstep(.40f, .76f, t));
        else sky = glm::mix(blueHour, nightSky, glm::smoothstep(.76f, 1.f, t));
        GLint prog, vao, func, sr, dr, sa, da, er, ea;
        GLboolean write;glGetBooleanv(GL_DEPTH_WRITEMASK, &write);
        GLboolean depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND), cull = glIsEnabled(GL_CULL_FACE);
        glGetIntegerv(GL_CURRENT_PROGRAM, &prog);glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);glGetIntegerv(GL_DEPTH_FUNC, &func);
        glGetIntegerv(GL_BLEND_SRC_RGB, &sr);glGetIntegerv(GL_BLEND_DST_RGB, &dr);glGetIntegerv(GL_BLEND_SRC_ALPHA, &sa);glGetIntegerv(GL_BLEND_DST_ALPHA, &da);glGetIntegerv(GL_BLEND_EQUATION_RGB, &er);glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &ea);
        glUseProgram(transitionProgram);glBindVertexArray(transitionVAO);glEnable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);glDisable(GL_CULL_FACE);glDisable(GL_BLEND);
        GLint loc = glGetUniformLocation(transitionProgram, "tint");
        glDepthFunc(GL_EQUAL);glUniform4f(loc, sky.r, sky.g, sky.b, 1.f);glDrawArrays(GL_TRIANGLES, 0, 3);
        // Approximate correction of already-rendered shared objects during the transition.
        glDepthFunc(GL_GREATER);glEnable(GL_BLEND);glBlendEquation(GL_FUNC_ADD);glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        if (state.night) {
            // Small neutral lift; avoid a milky white or coloured screen wash.
            glUniform4f(loc, .48f, .48f, .48f, .09f * (1.f - t));
        }
        else {
            // Neutral multiplicative dimming preserves material colours.
            glBlendFunc(GL_DST_COLOR, GL_ZERO);
            const float gain = 1.f - .25f * t;
            glUniform4f(loc, gain, gain, gain, 1.f);
        }
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDepthFunc(func);glDepthMask(write);glBlendFuncSeparate(sr, dr, sa, da);glBlendEquationSeparate(er, ea);
        if (!depth)glDisable(GL_DEPTH_TEST);if (!blend)glDisable(GL_BLEND);if (cull)glEnable(GL_CULL_FACE);
        glBindVertexArray(vao);glUseProgram(prog);
    }

    GLuint glassProgram = 0, glassVAO = 0, glassVBO = 0, glassSceneTex = 0;
    int glassTexW = 0, glassTexH = 0;
    GLsizei glassCount = 0;
    void initializeGlass() {
        if (glassProgram) return;
        const char* vs = R"GLSL(#version 330 core
layout(location=0) in vec3 p;
uniform mat4 view,projection;
out vec3 world;
void main(){world=p*5.0;gl_Position=projection*view*vec4(world,1.0);}
)GLSL";
        const char* fs = R"GLSL(#version 330 core
in vec3 world;out vec4 color;
uniform vec3 eye;uniform float opacity;uniform float night;
uniform sampler2D sceneCopy;uniform vec4 viewport;uniform mat4 view;
uniform float frost;uniform vec4 brush[32];uniform int canRefract;
float hash(vec3 p){return fract(sin(dot(p,vec3(127.1,311.7,74.7)))*43758.5453);}
float noise3(vec3 p){vec3 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);
return mix(mix(mix(hash(i),hash(i+vec3(1,0,0)),f.x),mix(hash(i+vec3(0,1,0)),hash(i+vec3(1,1,0)),f.x),f.y),mix(mix(hash(i+vec3(0,0,1)),hash(i+vec3(1,0,1)),f.x),mix(hash(i+vec3(0,1,1)),hash(i+vec3(1,1,1)),f.x),f.y),f.z);}
void main(){
 vec3 N=normalize(world), V=normalize(eye-world);
 float nv=dot(N,V);if(nv<=0.0)discard;
 float F=.04+.96*pow(1.0-clamp(nv,0.0,1.0),5.0);
 vec3 R=reflect(-V,N);
 float highlight=pow(max(dot(R,normalize(vec3(-.65,.85,.45))),0.0),48.0);
 float soft=pow(max(dot(R,normalize(vec3(.75,.65,-.35))),0.0),18.0);
 float strip=exp(-pow((R.x+.53+R.y*.18)*13.0,2.0))*smoothstep(.05,.35,R.y)*(1.0-smoothstep(.84,1.0,R.y));
 float a=clamp((.58*F+.34*highlight+.09*soft+.22*strip)*clamp(opacity/.22,0.0,1.6),0.0,.75);
 vec3 reflection=mix(vec3(.91,.97,1.0),vec3(.76,.84,.95),night);
 vec2 uv=(gl_FragCoord.xy-viewport.xy)/max(viewport.zw,vec2(1.0));
 vec3 transmitted=refract(-V,N,1.0/1.46);
 vec2 distortion=(mat3(view)*(transmitted+V)).xy;
 float edge=smoothstep(.15,.95,1.0-nv);
 vec2 shift=distortion*.027*edge*clamp(opacity/.22,0.0,1.0);
 vec3 refracted=texture(sceneCopy,clamp(uv+shift,vec2(.002),vec2(.998))).rgb;
 float crystal=noise3(N*76.0), branches=noise3(N*23.0+vec3(crystal*1.8));
 float rim=pow(1.0-clamp(nv,0.0,1.0),.7);
 float ice=frost*smoothstep(.31,.79,rim+.19*(branches-.5))*smoothstep(.28,.82,crystal*.65+branches*.35);
 float wiped=0.0;for(int i=0;i<32;i++) wiped=max(wiped,brush[i].w*(1.0-smoothstep(.045,.15,distance(N,brush[i].xyz))));
 ice*=1.0-wiped;ice*=clamp(opacity/.22,0.0,1.0);
 vec3 iceColor=mix(vec3(.82,.9,.96),vec3(.40,.52,.64),night);
 if(canRefract!=0){
   vec3 c=mix(refracted,reflection,a);c=mix(c,iceColor,ice*.64);
   color=vec4(c,1.0);
 }else{float alpha=clamp(a+ice*.45,0.0,.85);color=vec4(mix(reflection,iceColor,ice),alpha);}
}
)GLSL";
        GLuint v = compileSurface(GL_VERTEX_SHADER, vs), f = compileSurface(GL_FRAGMENT_SHADER, fs);
        if (!v || !f) { if (v)glDeleteShader(v);if (f)glDeleteShader(f);return; }
        GLuint p = glCreateProgram();glAttachShader(p, v);glAttachShader(p, f);glLinkProgram(p);glDeleteShader(v);glDeleteShader(f);
        GLint ok = 0;glGetProgramiv(p, GL_LINK_STATUS, &ok);if (!ok) { char log[2048] = {};glGetProgramInfoLog(p, 2048, nullptr, log);std::cerr << log << std::endl;glDeleteProgram(p);return; }
        glassProgram = p;
        auto mesh = Geometry::makeHemisphere(96, 48);glassCount = static_cast<GLsizei>(mesh.size());
        GLint vao = 0, vbo = 0;glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &vbo);
        glGenVertexArrays(1, &glassVAO);glGenBuffers(1, &glassVBO);glBindVertexArray(glassVAO);glBindBuffer(GL_ARRAY_BUFFER, glassVBO);
        glBufferData(GL_ARRAY_BUFFER, mesh.size() * sizeof(Vertex), mesh.data(), GL_STATIC_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, position)));glEnableVertexAttribArray(0);
        glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER, vbo);
    }
    void renderGlass(const RenderContext& ctx, const SceneState& state) {
        if (!state.domeVisible || !glassProgram || !ctx.view || !ctx.projection)return;
        GLint prog = 0, vao = 0, sr, dr, sa, da, er, ea;GLboolean write;
        glGetIntegerv(GL_CURRENT_PROGRAM, &prog);glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);glGetBooleanv(GL_DEPTH_WRITEMASK, &write);
        glGetIntegerv(GL_BLEND_SRC_RGB, &sr);glGetIntegerv(GL_BLEND_DST_RGB, &dr);glGetIntegerv(GL_BLEND_SRC_ALPHA, &sa);glGetIntegerv(GL_BLEND_DST_ALPHA, &da);glGetIntegerv(GL_BLEND_EQUATION_RGB, &er);glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &ea);
        GLboolean blend = glIsEnabled(GL_BLEND), cull = glIsEnabled(GL_CULL_FACE);
        glEnable(GL_BLEND);glBlendEquation(GL_FUNC_ADD);glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);glDepthMask(GL_FALSE);glDisable(GL_CULL_FACE);
        // Copy the current scene before drawing the local glass layer.
        GLint active = 0, oldTexture = 0, vp[4], samples = 0;
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active);glActiveTexture(GL_TEXTURE0);glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture);
        glGetIntegerv(GL_VIEWPORT, vp);glGetIntegerv(GL_SAMPLES, &samples);
        bool canRefract = vp[2] > 0 && vp[3] > 0 && samples <= 1;
        if (canRefract) {
            if (!glassSceneTex)glGenTextures(1, &glassSceneTex);
            glBindTexture(GL_TEXTURE_2D, glassSceneTex);
            if (glassTexW != vp[2] || glassTexH != vp[3]) {
                glassTexW = vp[2];glassTexH = vp[3];
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, glassTexW, glassTexH, 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            }
            glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vp[0], vp[1], vp[2], vp[3]);
        }
        glUseProgram(glassProgram);glBindVertexArray(glassVAO);
        glUniform1i(glGetUniformLocation(glassProgram, "sceneCopy"), 0);glUniform1i(glGetUniformLocation(glassProgram, "canRefract"), canRefract ? 1 : 0);
        glUniform4f(glGetUniformLocation(glassProgram, "viewport"), float(vp[0]), float(vp[1]), float(vp[2]), float(vp[3]));
        glUniform1f(glGetUniformLocation(glassProgram, "frost"), frostAmount);
        glUniform4fv(glGetUniformLocation(glassProgram, "brush[0]"), FrostBrushCount, glm::value_ptr(frostBrush[0]));
        glUniformMatrix4fv(glGetUniformLocation(glassProgram, "view"), 1, GL_FALSE, glm::value_ptr(*ctx.view));
        glUniformMatrix4fv(glGetUniformLocation(glassProgram, "projection"), 1, GL_FALSE, glm::value_ptr(*ctx.projection));
        glUniform3fv(glGetUniformLocation(glassProgram, "eye"), 1, glm::value_ptr(ctx.cameraPosition));
        glUniform1f(glGetUniformLocation(glassProgram, "opacity"), state.domeAlpha);glUniform1f(glGetUniformLocation(glassProgram, "night"), nightBlend);
        glDrawArrays(GL_TRIANGLES, 0, glassCount);
        glBindTexture(GL_TEXTURE_2D, oldTexture);glActiveTexture(active);
        glDepthMask(write);glBlendFuncSeparate(sr, dr, sa, da);glBlendEquationSeparate(er, ea);if (!blend)glDisable(GL_BLEND);if (cull)glEnable(GL_CULL_FACE);
        glBindVertexArray(vao);glUseProgram(prog);
    }

    void initializeSurfaces() {
        if (surfaceProgram) return;
        const char* vs = R"GLSL(#version 330 core
layout(location=0) in vec3 p; layout(location=1) in vec3 n; layout(location=2) in vec2 uv; layout(location=3) in float trail;
uniform mat4 model,view,projection; out vec3 world,N; out vec2 texUV; out float trailAmount;
void main(){vec4 w=model*vec4(p,1);world=w.xyz;N=mat3(transpose(inverse(model)))*n;texUV=uv;trailAmount=trail;gl_Position=projection*view*w;}
)GLSL";
        const char* fs = R"GLSL(#version 330 core

in vec3 world,N; in vec2 texUV; in float trailAmount; out vec4 color;
uniform sampler2D tex; uniform int lamp, kind; uniform float night; uniform vec3 eye; uniform float depth, roofCover, treeCover;
uniform vec2 plazaCenter; uniform float plazaRadius;
void main(){
 if(kind==2 && length(world.xz-plazaCenter)<plazaRadius) discard;
 if(kind==2){
  vec2 rel=(world.xz-plazaCenter)/(plazaRadius/6.18);
  for(int i=0;i<6;i++){
   float a=6.2831853*float(i)/6.0;
   vec2 forward=vec2(sin(a),cos(a));
   float along=dot(rel,forward);
   float across=dot(rel,vec2(forward.y,-forward.x));
   if(along>=6.08 && along<=8.30 && abs(across)<.55) discard;
  }
 }
 vec3 normal=normalize(N); vec3 base=texture(tex,texUV).rgb; float snowMask=0.0;

 if(kind==1 || kind==3) {
  float pattern=.50+.22*sin(world.x*17.0+sin(world.z*13.0))+.20*cos(world.z*19.0+world.x*5.0);
  float cover=smoothstep(pattern-.24,pattern+.24,roofCover*1.5-.25);
  base=mix(base,vec3(1.0),cover); snowMask=cover;
 }
 if(kind==4) {
  float a=atan(world.z+.5,world.x-1.55);
  float edge=.48+.16*sin(a*7.0+world.y*4.0)+.10*cos(a*13.0-world.y*7.0);
  float grain=.06*sin(world.x*39.0+world.y*23.0)*cos(world.z*35.0);
  float threshold=clamp(edge+grain-.20*texUV.y,.12,.85);
  float cover=smoothstep(threshold-.08,threshold+.08,treeCover*.54);
  if(cover<.015) discard;
  base=mix(vec3(.10,.36,.20),vec3(.96,.98,1.0),cover); snowMask=cover;
 }
 if(kind==2) {
  float h=max(world.y+0.025,0.0);
  float cover=smoothstep(.005,.09,h);
  base=mix(base*vec3(.49,.62,.77),vec3(1.0),cover); snowMask=cover;
 }
 if(kind==2 && trailAmount>0.0) base=mix(base,vec3(.56,.70,.79),clamp(trailAmount*.78,0,.72));
 // Fine procedural micro-normal detail, scaled by the actual snow cover.
 vec3 grainP=world*59.0;
 vec3 micro=vec3(sin(grainP.x+sin(grainP.z)),cos(grainP.y+grainP.x*.7),sin(grainP.z+cos(grainP.x)));
 normal=normalize(normal+micro*.065*snowMask);
 base*=1.0-.035*snowMask*(.5+.5*sin(grainP.x)*cos(grainP.z));
 vec3 light=mix(vec3(.40,.43,.46),vec3(.23,.27,.34),night);
 light+=(mix(vec3(.85,.81,.72),vec3(.18,.21,.28),night))*max(dot(normal,normalize(mix(vec3(.4,1,.3),vec3(-.65,1,.45),night))),0.0);
 if(lamp!=0){for(int i=0;i<2;i++){
  vec3 d=vec3(i==0?-1.28:-.3,.68,.82)-world;
  float r=length(d);vec3 L=d/max(r,.001);
  float facing=max(dot(normal,L),0.0);
  float outward=smoothstep(0.0,.35,world.z-.77);
  float attenuation=1.0/(1.0+.65*r+1.15*r*r);
  float beam=smoothstep(.38,.88, dot(-L,normalize(vec3(0.0,-.34,1.0))));
  light+=vec3(1.0,.58,.22)*facing*outward*attenuation*mix(.48,2.8,night)*(.65+beam*.9);
 }}
 // Soft projected silhouettes on the dynamic snow surface.
 if(kind==2){
  vec2 p=world.xz; vec2 dir=normalize(mix(vec2(-.4,-.3),vec2(.65,-.45),night));
  vec2 h=p-vec2(-.8,0)-dir*.65; vec2 tr=p-vec2(1.55,-.5)-dir*1.1;
  float house=1.0-smoothstep(.55,1.15,length(h/vec2(1.25,.85)));
  float tree=1.0-smoothstep(.25,.85,length(vec2(dot(tr,dir)*.52,dot(tr,vec2(-dir.y,dir.x)))));
  light*=1.0-max(house,tree)*mix(.33,.17,night);
 }
 vec3 cell=floor(world*48.0);
 float seed=fract(sin(dot(cell,vec3(12.9898,78.233,37.719)))*43758.5453);
 vec3 V=normalize(eye-world), H=normalize(V+normalize(mix(vec3(.4,1,.3),vec3(-.65,1,.45),night)));
 vec3 crystal=normalize(normal+.45*vec3(sin(seed*91.0),cos(seed*57.0),sin(seed*123.0)));
 float glint=step(.965,seed)*pow(max(dot(crystal,H),0.0),48.0)*snowMask;
 color=vec4(base*light+vec3(.85,.93,1.0)*glint*mix(.65,.25,night),1);

 
}
)GLSL";
        GLuint v = compileSurface(GL_VERTEX_SHADER, vs), f = compileSurface(GL_FRAGMENT_SHADER, fs);
        if (!v || !f) { if (v)glDeleteShader(v);if (f)glDeleteShader(f);return; }
        GLuint prog = glCreateProgram();glAttachShader(prog, v);glAttachShader(prog, f);glLinkProgram(prog);glDeleteShader(v);glDeleteShader(f);
        GLint ok = 0;glGetProgramiv(prog, GL_LINK_STATUS, &ok);if (!ok) { char log[2048] = {};glGetProgramInfoLog(prog, 2048, nullptr, log);std::cerr << log << '\n';glDeleteProgram(prog);return; }surfaceProgram = prog;
        GLint vao = 0, vbo = 0, active = 0, tex = 0, unpack = 0;glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &vbo);glGetIntegerv(GL_ACTIVE_TEXTURE, &active);glActiveTexture(GL_TEXTURE0);glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);glGetIntegerv(GL_UNPACK_ALIGNMENT, &unpack);glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        std::vector<Vertex> meshes[3] = { Geometry::makeBox(),Geometry::makeCone(),{} };
        // Build a radial disk instead of a square grid so the snowy town has a clean round edge.
        constexpr int RadialSteps = GroundGrid / 2;
        constexpr int AngularSteps = GroundGrid * 2;
        auto groundPoint = [](int ring, int segment) {
            const float angle = 6.2831853f * segment / AngularSteps;
            const float radius = .5f * ring / RadialSteps;
            const float x = radius * std::cos(angle), z = radius * std::sin(angle);
            return Vertex{{x,0,z},{0,1,0},{x+.5f,z+.5f}};
        };
        const Vertex diskCenter{{0,0,0},{0,1,0},{.5f,.5f}};
        for (int i=0;i<AngularSteps;++i)
            meshes[2].insert(meshes[2].end(), {diskCenter,groundPoint(1,i+1),groundPoint(1,i)});
        for (int ring=1;ring<RadialSteps;++ring) for (int i=0;i<AngularSteps;++i) {
            const Vertex a=groundPoint(ring,i), b=groundPoint(ring,i+1);
            const Vertex c=groundPoint(ring+1,i+1), d=groundPoint(ring+1,i);
            meshes[2].insert(meshes[2].end(), {a,b,c,a,c,d});
        }
        groundVertices = meshes[2];
        glGenVertexArrays(3, surfaceVAO);glGenBuffers(3, surfaceVBO);glGenTextures(3, surfaceTex);
        glGenBuffers(1, &trailVBO);
        glBindVertexArray(surfaceVAO[2]);
        glBindBuffer(GL_ARRAY_BUFFER, trailVBO);
        glBufferData(GL_ARRAY_BUFFER, groundVertices.size() * sizeof(float), nullptr, GL_DYNAMIC_DRAW);
        glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(float), nullptr);
        glEnableVertexAttribArray(3);
        std::mt19937 rng(781);std::uniform_int_distribution<int> noise(-12, 12);
        constexpr int S = 128;
        for (int k = 0;k < 3;++k) {
            surfaceCount[k] = static_cast<GLsizei>(meshes[k].size());glBindVertexArray(surfaceVAO[k]);glBindBuffer(GL_ARRAY_BUFFER, surfaceVBO[k]);glBufferData(GL_ARRAY_BUFFER, meshes[k].size() * sizeof(Vertex), meshes[k].data(), GL_STATIC_DRAW);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, position)));glEnableVertexAttribArray(0);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, normal)));glEnableVertexAttribArray(1);
            glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, uv)));glEnableVertexAttribArray(2);
            std::vector<unsigned char> pixels(S * S * 3);
            for (int y = 0;y < S;++y)for (int x = 0;x < S;++x) {
                int r, g, bv;int q = noise(rng);
                if (k == 0) { bool seam = x % 16 < 2;r = seam ? 85 : 160;g = seam ? 42 : 91;bv = seam ? 24 : 53;q += int(8 * std::sin(y * .35 + x * .7)); }
                else if (k == 1) { bool seam = y % 16 < 2 || (x + (y / 16 % 2) * 8) % 16 < 2;r = seam ? 57 : 104;g = seam ? 31 : 54;bv = seam ? 27 : 43; }
                else { r = 224;g = 235;bv = 245;q /= 2; }
                int idx = (y * S + x) * 3;pixels[idx] = static_cast<unsigned char>(glm::clamp(r + q, 0, 255));pixels[idx + 1] = static_cast<unsigned char>(glm::clamp(g + q, 0, 255));pixels[idx + 2] = static_cast<unsigned char>(glm::clamp(bv + q, 0, 255));
            }
            glBindTexture(GL_TEXTURE_2D, surfaceTex[k]);glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, S, S, 0, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);glGenerateMipmap(GL_TEXTURE_2D);
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, unpack);glBindTexture(GL_TEXTURE_2D, tex);glActiveTexture(active);glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER, vbo);
    }
    void rebuildGround() {
        if (!snowMeshDirty || !surfaceVBO[2]) return;
        std::vector<Vertex> mesh;
        mesh.reserve((Grid - 1) * (Grid - 1) * 6);
        auto v = [](int x, int z) {
            float h = heights[z][x];
            float dx = (heights[z][glm::min(x + 1, Grid - 1)] - heights[z][glm::max(x - 1, 0)]) / (2 * Cell);
            float dz = (heights[glm::min(z + 1, Grid - 1)][x] - heights[glm::max(z - 1, 0)][x]) / (2 * Cell);
            return Vertex{ glm::vec3(float(x) / (Grid - 1) - .5f,h + .022f,float(z) / (Grid - 1) - .5f),
                glm::normalize(glm::vec3(-dx * 9.4f,1,-dz * 9.4f)),glm::vec2(float(x) / (Grid - 1),float(z) / (Grid - 1)) };
            };
        for (int z = 0;z < Grid - 1;++z) for (int x = 0;x < Grid - 1;++x) {
            auto a = v(x, z), b = v(x, z + 1), c = v(x + 1, z + 1), d = v(x + 1, z);
            for (auto q : { a,b,c,a,c,d }) mesh.push_back(q);
        }
        GLint old = 0; glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &old);
        glBindBuffer(GL_ARRAY_BUFFER, surfaceVBO[2]);
        glBufferData(GL_ARRAY_BUFFER, mesh.size() * sizeof(Vertex), mesh.data(), GL_DYNAMIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, old); surfaceCount[2] = static_cast<GLsizei>(mesh.size());
        snowMeshDirty = false;
    }
    void initializeFlakes() {
        if (flakeProgram) return;
        const char* vs = R"GLSL(#version 330 core
layout(location=0) in vec3 p; layout(location=2) in vec2 data;
uniform mat4 view,projection; uniform int lamp;uniform float night;out float angle; out float opacity;out float warmth;
void main(){vec4 q=view*vec4(p,1);gl_Position=projection*q;gl_PointSize=clamp(data.x*48.0/max(1.2,-q.z),2.2,11.5);angle=data.y;opacity=.84;
 warmth=0.0;if(lamp!=0){for(int i=0;i<2;i++){vec3 d=p-vec3(i==0?-1.28:-.3,.68,.82);float r=length(d);float cone=smoothstep(.38,.88,dot(d/max(r,.001),normalize(vec3(0.0,-.34,1.0))));warmth+=cone*exp(-1.25*r*r)*mix(.17,.83,night);}}warmth=clamp(warmth,0.0,.85);}
)GLSL";
        const char* fs = R"GLSL(#version 330 core
in float angle; in float opacity;in float warmth; out vec4 color;
float segmentDistance(vec2 p,vec2 a,vec2 b){vec2 v=b-a;return length(p-a-v*clamp(dot(p-a,v)/dot(v,v),0.0,1.0));}
void main(){
    vec2 p=gl_PointCoord*2.0-1.0;
    float ca=cos(angle), sa=sin(angle);
    vec2 rp=vec2(ca*p.x-sa*p.y,sa*p.x+ca*p.y);
    rp.y*=1.0+.25*sin(angle*1.7);
    float r=length(rp), a=atan(rp.y,rp.x);
    float radius=.74+.14*sin(a*3.0+angle)+.09*cos(a*5.0-angle);
    float alpha=(1.0-smoothstep(radius*.48,radius,r))*opacity;
    if(alpha<.03)discard;
    color=vec4(mix(vec3(.95,.98,1.0),vec3(1.0,.66,.32),warmth),alpha);
}
)GLSL";
        GLuint v = compileSurface(GL_VERTEX_SHADER, vs), f = compileSurface(GL_FRAGMENT_SHADER, fs);
        if (!v || !f) { if (v)glDeleteShader(v);if (f)glDeleteShader(f);return; }
        GLuint p = glCreateProgram();glAttachShader(p, v);glAttachShader(p, f);glLinkProgram(p);glDeleteShader(v);glDeleteShader(f);
        GLint ok = 0;glGetProgramiv(p, GL_LINK_STATUS, &ok);if (ok)flakeProgram = p;else { char log[2048] = {}; glGetProgramInfoLog(p, 2048, nullptr, log); std::cerr << "[Snow V2] flake link: " << log << std::endl; glDeleteProgram(p); }
    }
    void renderSurfaces(const RenderContext& ctx, const SceneState& state) {
        if (!surfaceProgram || !ctx.view || !ctx.projection)return;
        GLint prog = 0, vao = 0, active = 0, tex = 0;glGetIntegerv(GL_CURRENT_PROGRAM, &prog);glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);glGetIntegerv(GL_ACTIVE_TEXTURE, &active);glActiveTexture(GL_TEXTURE0);glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
        GLboolean offset = glIsEnabled(GL_POLYGON_OFFSET_FILL);GLfloat factor = 0, units = 0;glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &factor);glGetFloatv(GL_POLYGON_OFFSET_UNITS, &units);glEnable(GL_POLYGON_OFFSET_FILL);glPolygonOffset(-1, -2);
        glUseProgram(surfaceProgram);auto loc = [](const char* n) {return glGetUniformLocation(surfaceProgram, n);};

        glUniformMatrix4fv(loc("view"), 1, GL_FALSE, glm::value_ptr(*ctx.view));glUniformMatrix4fv(loc("projection"), 1, GL_FALSE, glm::value_ptr(*ctx.projection));glUniform1i(loc("tex"), 0);glUniform1f(loc("night"), nightBlend * nightBlend * (3.f - 2.f * nightBlend));glUniform3fv(loc("eye"), 1, glm::value_ptr(ctx.cameraPosition));glUniform1i(loc("lamp"), state.houseLight);glUniform1f(loc("depth"), snowDepth);
        glUniform1f(loc("roofCover"), glm::clamp(roofSnow / VisibleRoofDepth, 0.f, 1.f));
        glUniform2f(loc("plazaCenter"),0.0f,state.firstPerson?Village::PlazaCenterZ:0.0f);
        glUniform1f(loc("plazaRadius"),6.18f*(state.firstPerson?1.0f:Village::ExteriorScale));
        // Compute each grid point once, then share heights and normals between triangles.
        constexpr int side = GroundGrid + 1;
        const float groundWidth = state.firstPerson ? 34.0f : 9.4f;
        const float cell = groundWidth / GroundGrid;
        std::vector<float> heights(side * side);
        std::vector<float> trailGrid(side * side);
        for (int z = 0; z < side; ++z) for (int x = 0; x < side; ++x) {
            const glm::vec2 point(-groundWidth * .5f + x * cell, -groundWidth * .5f + z * cell);
            const float accumulated = std::abs(point.x) <= FloorHalf && std::abs(point.y) <= FloorHalf
                ? groundHeight(point.x, point.y) : 0.0f;
            heights[z * side + x] = Harim::snowIndentation(point, snowDepth) - accumulated;
            trailGrid[z * side + x] = Harim::snowTrailAmount(point);
        }
        std::vector<float> trailVertices(groundVertices.size());
        for (auto& vertex : groundVertices) {
            const int x = glm::clamp(int(vertex.uv.x * GroundGrid + .5f), 0, GroundGrid);
            const int z = glm::clamp(int(vertex.uv.y * GroundGrid + .5f), 0, GroundGrid);
            const int xl = glm::max(0, x-1), xr = glm::min(GroundGrid, x+1);
            const int zl = glm::max(0, z-1), zr = glm::min(GroundGrid, z+1);
            const float dx = (heights[z * side + xr] - heights[z * side + xl]) / ((xr-xl) * cell);
            const float dz = (heights[zr * side + x] - heights[zl * side + x]) / ((zr-zl) * cell);
            vertex.position.y = -heights[z * side + x];
            vertex.normal = glm::normalize(glm::vec3(dx * groundWidth, 1.0f, dz * groundWidth));
        }
        for (size_t i = 0; i < groundVertices.size(); ++i) {
            const int x = glm::clamp(int(groundVertices[i].uv.x * GroundGrid + .5f), 0, GroundGrid);
            const int z = glm::clamp(int(groundVertices[i].uv.y * GroundGrid + .5f), 0, GroundGrid);
            trailVertices[i] = trailGrid[z * side + x];
        }
        GLint oldBuffer = 0; glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &oldBuffer);
        glBindBuffer(GL_ARRAY_BUFFER, surfaceVBO[2]);
        glBufferSubData(GL_ARRAY_BUFFER, 0, groundVertices.size() * sizeof(Vertex), groundVertices.data());
        glBindBuffer(GL_ARRAY_BUFFER, trailVBO);
        glBufferSubData(GL_ARRAY_BUFFER, 0, trailVertices.size() * sizeof(float), trailVertices.data());
        glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(oldBuffer));

        const glm::vec3 positions[3] = { { -.8f,.55f,0 },{ -.8f,1.45f,0 },{ 0,-.045f,0 } };
        const glm::vec3 scales[3] = { { 1.7f,1.1f,1.45f },{ 1.35f,.85f,1.3f },{ groundWidth,1,groundWidth } };
        for (int k = 0;k < 3;++k) {
            if (k < 2) continue;
            glm::mat4 m = glm::scale(glm::translate(glm::mat4(1), positions[k]), scales[k]);glUniformMatrix4fv(loc("model"), 1, GL_FALSE, glm::value_ptr(m));glUniform1i(loc("kind"), k);glBindTexture(GL_TEXTURE_2D, surfaceTex[k]);glBindVertexArray(surfaceVAO[k]);glDrawArrays(GL_TRIANGLES, 0, surfaceCount[k]);
        }
        glPolygonOffset(factor, units);if (!offset)glDisable(GL_POLYGON_OFFSET_FILL);glBindTexture(GL_TEXTURE_2D, tex);glActiveTexture(active);glBindVertexArray(vao);glUseProgram(prog);
    }


    GLuint decorProgram = 0, decorVAO = 0, decorVBO = 0;
    void initializeDecor() {
        const char* vs = R"GLSL(#version 330 core
layout(location=0) in vec3 p; layout(location=1) in vec3 rgb; layout(location=2) in vec2 data;
uniform mat4 view,projection; uniform int sprite; out vec3 tint; out float alpha;
void main(){vec4 q=view*vec4(p,1);gl_Position=projection*q;gl_PointSize=clamp(data.x/max(1.0,-q.z),1.0,80.0); tint=rgb;alpha=data.y;}
)GLSL";
        const char* fs = R"GLSL(#version 330 core
in vec3 tint;in float alpha;uniform int sprite;out vec4 color;
void main(){
    float a=alpha; vec3 c=tint;
    if(sprite!=0){
        vec2 p=gl_PointCoord*2.0-1.0; float r=length(p);
        if(sprite==3){
            float core=1.0-smoothstep(.08,.62,r);
            float ray=exp(-12.0*min(abs(p.x),abs(p.y)))*(1.0-smoothstep(.15,1.0,r));
            a*=max(core,.65*ray);
        }else a*=1.0-smoothstep(.15,1.0,r);
    }
    if(a<.005)discard;color=vec4(c,a);
}
)GLSL";
        GLuint v = compileSurface(GL_VERTEX_SHADER, vs), f = compileSurface(GL_FRAGMENT_SHADER, fs);
        if (!v || !f) { if (v)glDeleteShader(v);if (f)glDeleteShader(f);return; }
        GLuint p = glCreateProgram();glAttachShader(p, v);glAttachShader(p, f);glLinkProgram(p);glDeleteShader(v);glDeleteShader(f);
        GLint ok = 0;glGetProgramiv(p, GL_LINK_STATUS, &ok);if (!ok) { glDeleteProgram(p);return; }decorProgram = p;
        GLint va, bu;glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &va);glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &bu);
        glGenVertexArrays(1, &decorVAO);glGenBuffers(1, &decorVBO);glBindVertexArray(decorVAO);glBindBuffer(GL_ARRAY_BUFFER, decorVBO);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, position)));glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, normal)));glEnableVertexAttribArray(1);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, uv)));glEnableVertexAttribArray(2);
        glBindVertexArray(va);glBindBuffer(GL_ARRAY_BUFFER, bu);
    }
    void renderDecor(const RenderContext& ctx, const SceneState& state) {
        if (!decorProgram || !ctx.view || !ctx.projection)return;
        std::vector<Vertex> solid, translucent, sky, smoke;
        auto add = [](std::vector<Vertex>& out, glm::vec3 p, glm::vec3 c, float a, float size = 1.f) {out.push_back(Vertex{ p,c,glm::vec2(size,a) });};
        // A small brick chimney added locally; the base has no chimney.
        static const auto box = Geometry::makeBox();
        for (const auto& v : box) { glm::vec3 c = glm::vec3(.32f, .20f, .15f) * (.65f + .35f * glm::max(0.f, v.normal.y));c *= 1.f - .43f * nightBlend;add(solid, glm::vec3(-1.12f, 1.84f, .15f) + v.position * glm::vec3(.24f, .66f, .24f), c, 1.f); }
        // Tapered icicles along the eaves, with varying lengths.
        for (int i = 0;i < 19;++i) {
            float a = float(i) * 6.2831853f / 19.f;float x = -.8f + 1.25f * std::cos(a), z = 1.20f * std::sin(a);float y = roofHeight(x, z);if (y < .1f)continue;float len = iceGrowth * (.09f + .22f * (.5f + .5f * std::sin(i * 7.13f)));if (len < .01f)continue;
            for (int j = 0;j < 7;++j) { float b = j * 6.2831853f / 7.f, c = (j + 1) * 6.2831853f / 7.f;glm::vec3 col = glm::mix(glm::vec3(.67f, .86f, .95f), glm::vec3(.35f, .51f, .68f), nightBlend);add(translucent, { x + .025f * std::cos(b),y,z + .025f * std::sin(b) }, col, .72f);add(translucent, { x + .025f * std::cos(c),y,z + .025f * std::sin(c) }, col, .72f);add(translucent, { x,y - len,z }, col, .65f); }
        }
        // Stars on the world-space sky dome.
        if (nightBlend > .05f) {
            constexpr int StarCount = 640;
            const float fade = glm::smoothstep(.05f, .9f, nightBlend);
            for (int i = 0;i < StarCount;++i) {
                float a = i * 2.399963f, h = .02f + .96f * (float(i) + .5f) / float(StarCount);
                float r = std::sqrt(1.f - h * h);
                float tw = .78f + .22f * std::sin(state.timeSeconds * 1.4f + i * 2.1f);
                add(sky, { 32.f * r * std::cos(a),32.f * h,32.f * r * std::sin(a) },
                    { .86f,.91f,1.f }, fade * tw, 115.f + float(i % 5) * 23.f);
            }

        }
        if (state.houseLight) { for (int i = 0;i < 24;++i) { float t = std::fmod(state.timeSeconds * .36f + float(i) / 24.f, 1.f);float x = -1.12f + .27f * t * std::sin(t * 8.f + state.timeSeconds * .8f) + shakeDirection * shakeStrength * t * .55f + ambientWind(state.timeSeconds).x * t * 2.f;float z = .15f + .18f * t * std::cos(t * 6.f + state.timeSeconds * .6f) + ambientWind(state.timeSeconds).z * t * 2.f;add(smoke, { x,2.19f + t * 1.45f,z }, glm::mix(glm::mix(glm::vec3(.76f, .78f, .80f), glm::vec3(.49f, .55f, .63f), nightBlend), glm::vec3(.80f, .66f, .49f), .15f * nightBlend * (1.f - t)), .24f * (1.f - t) * glm::smoothstep(0.f, .08f, t), 90.f + 230.f * t); } }
        GLint prog, vao, vbo, sr, dr, sa, da, er, ea; GLboolean write;
        glGetIntegerv(GL_CURRENT_PROGRAM, &prog);glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &vbo);glGetBooleanv(GL_DEPTH_WRITEMASK, &write);
        glGetIntegerv(GL_BLEND_SRC_RGB, &sr);glGetIntegerv(GL_BLEND_DST_RGB, &dr);glGetIntegerv(GL_BLEND_SRC_ALPHA, &sa);glGetIntegerv(GL_BLEND_DST_ALPHA, &da);glGetIntegerv(GL_BLEND_EQUATION_RGB, &er);glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &ea);
        GLboolean blend = glIsEnabled(GL_BLEND), cull = glIsEnabled(GL_CULL_FACE), point = glIsEnabled(GL_PROGRAM_POINT_SIZE);
        glUseProgram(decorProgram);glBindVertexArray(decorVAO);glBindBuffer(GL_ARRAY_BUFFER, decorVBO);glDisable(GL_CULL_FACE);glEnable(GL_PROGRAM_POINT_SIZE);
        glUniformMatrix4fv(glGetUniformLocation(decorProgram, "view"), 1, GL_FALSE, glm::value_ptr(*ctx.view));glUniformMatrix4fv(glGetUniformLocation(decorProgram, "projection"), 1, GL_FALSE, glm::value_ptr(*ctx.projection));
        auto draw = [&](const std::vector<Vertex>& v, GLenum mode, int sprite) {if (v.empty())return;glUniform1i(glGetUniformLocation(decorProgram, "sprite"), sprite);glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(Vertex), v.data(), GL_DYNAMIC_DRAW);glDrawArrays(mode, 0, static_cast<GLsizei>(v.size()));};
        glDisable(GL_BLEND);glDepthMask(GL_TRUE);
        glEnable(GL_BLEND);glBlendEquation(GL_FUNC_ADD);glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);glDepthMask(GL_FALSE);draw(sky, GL_POINTS, 3);
        glDepthMask(write);glBlendFuncSeparate(sr, dr, sa, da);glBlendEquationSeparate(er, ea);if (!blend)glDisable(GL_BLEND);if (cull)glEnable(GL_CULL_FACE);if (!point)glDisable(GL_PROGRAM_POINT_SIZE);glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER, vbo);glUseProgram(prog);
    }

    void resetParticles() {
        snowWasEnabled = false;
        resetShake();
        randomEngine.seed(SnowSeed);
        particles.resize(SnowCount);
        snowVertices.resize(SnowCount);
        shed.clear();shedBudget = 0.f;
        snowWakeBudget=snowTurbulence=snowSwirl=snowUpdraft=0.0f;
        for (auto& p : particles) {
            p = initialParticle();
            p.position.y=glm::max(GroundY,FloorY+groundHeight(p.position.x,p.position.z)+.02f);
            p.settled=true;
        }
    }
}

namespace Wonwoo {
    float snowSurfaceDepth() { return snowDepth; }

    void initialize(SceneState& state) {
        updateWindowTitle(state, accumulation, 1.f);
        std::cout << "[Wonwoo Snow V23] 500 flakes / accumulation ON / F6 preview\n";
        initializeHouseLight();
        initializeSurfaces();
        initializeFlakes();
        initializeGlass();
        initializeTransition();
        initializeDecor();
        installInputGate();
        if (!surfaceProgram || !flakeProgram) {
            std::cerr << "[Snow V5] shader setup failed: surface=" << surfaceProgram << " flakes=" << flakeProgram << std::endl;
        }
        resetParticles();
        if (snowVAO != 0) return;

        //   VAO/VBO  .
        GLint oldVAO = 0, oldVBO = 0;
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &oldVAO);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &oldVBO);

        glGenVertexArrays(1, &snowVAO);
        glGenBuffers(1, &snowVBO);
        glBindVertexArray(snowVAO);
        glBindBuffer(GL_ARRAY_BUFFER, snowVBO);
        //      GL_DYNAMIC_DRAW .
        glBufferData(GL_ARRAY_BUFFER, (SnowCount + ShedMax) * sizeof(Vertex), nullptr, GL_DYNAMIC_DRAW);

        //  scene.vert layout(location=0/1/2) .
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
            reinterpret_cast<void*>(offsetof(Vertex, position)));
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
            reinterpret_cast<void*>(offsetof(Vertex, normal)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
            reinterpret_cast<void*>(offsetof(Vertex, uv)));
        glEnableVertexAttribArray(2);

        glBindVertexArray(static_cast<GLuint>(oldVAO));
        glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(oldVBO));
    }

    void update(SceneState& state, float deltaTime) {
        if (deltaTime <= 0.0f || !std::isfinite(deltaTime)) return;
        const float dt = glm::min(deltaTime, 0.1f);
        nightBlend = glm::clamp(nightBlend + (state.night ? 1.f : -1.f) * deltaTime * .25f, 0.f, 1.f);
        updateShakeInput(deltaTime, dt, !state.firstPerson);
        updateShed(dt);
        updateFrost(state, dt);
        meltSnow(state, dt);
        updateWindowTitle(state, accumulation, dt);
        snowWasEnabled = state.snowEnabled;
        snowTurbulence = glm::max(snowTurbulence * std::exp(-.38f * dt), shakeStrength);
        snowUpdraft = glm::max(snowUpdraft * std::exp(-2.4f * dt), shakeStrength * .95f);
        const float desiredSwirl = shakeDirection * (1.2f + 2.2f * shakeStrength);
        snowSwirl += (desiredSwirl * shakeStrength - snowSwirl) * (1.0f - std::exp(-.46f * dt));
        if (state.snowEnabled) snowWakeBudget = glm::min(snowWakeBudget + dt * 260.0f, float(SnowCount));
        else snowWakeBudget = 0.0f;
        if (snowTurbulence > .35f) {
            const float erode=(snowTurbulence-.35f)*1.54f;
            for (auto& row : heights) for (auto& h : row) h=glm::max(0.0f,h-dt*.16f*erode);
            roofSnow=glm::max(0.0f,roofSnow-dt*.28f*erode);
            treeSnow=glm::max(0.0f,treeSnow-dt*.24f*erode);
        }
        snowDepth=0.0f;
        for (const auto& row : heights) for(float h : row) snowDepth=glm::max(snowDepth,h);
        const float t=state.timeSeconds;
        for (auto& p : particles) {
            const float floorY=glm::max(GroundY,FloorY+groundHeight(p.position.x,p.position.z)+.02f);
            if (p.settled) {
                p.position.y=floorY;
                if (snowTurbulence > p.liftThreshold && randomFloat(0.0f,1.0f)<glm::min(1.0f,dt*(2.2f+7.5f*snowTurbulence))) {
                    const float r=glm::length(glm::vec2(p.position.x,p.position.z));
                    const glm::vec2 radial=r>.05f ? glm::vec2(p.position.x,p.position.z)/r : glm::vec2(std::cos(p.phase),std::sin(p.phase));
                    const glm::vec2 tangent(-radial.y,radial.x);
                    p.liftHeight=randomFloat(.24f,.94f);
                    p.drift=glm::vec3(tangent.x*randomFloat(.5f,2.8f),randomFloat(1.4f,5.2f)*p.liftHeight,tangent.y*randomFloat(.5f,2.8f));
                    p.position.y+=.05f; p.settled=false;
                } else if (state.snowEnabled && snowWakeBudget>=1.0f) {
                    snowWakeBudget-=1.0f; respawn(p);
                }
                continue;
            }
            const float radialLength=glm::length(glm::vec2(p.position.x,p.position.z));
            const glm::vec2 radial=radialLength>.04f ? glm::vec2(p.position.x,p.position.z)/radialLength : glm::vec2(std::cos(p.phase),std::sin(p.phase));
            const glm::vec2 tangent(-radial.y,radial.x);
            const float swirl= snowSwirl * radialLength * (.55f+.45f*glm::clamp(radialLength/SnowRadius,0.0f,1.0f));
            const float inward=glm::smoothstep(2.4f,4.6f,radialLength)*(.55f*snowTurbulence+.35f*std::abs(snowSwirl));
            glm::vec3 target(tangent.x*swirl-radial.x*inward,0.0f,tangent.y*swirl-radial.y*inward);
            const float heightFade=glm::clamp((SnowRadius*p.liftHeight-p.position.y)/glm::max(SnowRadius*p.liftHeight,.6f),0.0f,1.0f);
            target.y+=snowUpdraft*1.85f*heightFade;
            target+=snowTurbulence*glm::vec3(.8f*std::sin(p.phase*1.13f+t*2.5f+p.position.y),.65f*std::cos(p.phase*.87f+t*2.0f+p.position.x),.8f*std::cos(p.phase*1.41f-t*2.3f+p.position.y));
            target.x+=.16f*std::sin(p.phase+1.15f*t+p.position.y*.8f);
            target.z+=.16f*std::cos(p.phase*.73f+.95f*t-p.position.y*.7f);
            p.drift+=(target-p.drift)*(1.0f-std::exp(-p.drag*dt));
            p.position+=(p.drift+glm::vec3(0,-p.fallSpeed,0))*dt;
            const float distance=glm::length(p.position), bound=SnowRadius-.02f;
            if(distance>bound) {
                const glm::vec3 normal=p.position/distance;
                p.position=normal*(bound-.03f);
                const float outward=glm::dot(p.drift,normal);
                if(outward>0.0f) p.drift-=1.35f*outward*normal;
            }
            const float landedY=glm::max(GroundY,FloorY+groundHeight(p.position.x,p.position.z)+.02f);
            if(p.position.y<=landedY) {
                if(snowUpdraft>=.42f) {p.position.y=landedY+.02f;p.drift.y=std::abs(p.drift.y)*.45f+1.2f*snowUpdraft;continue;}
                if(accumulation) deposit(p.position.x,p.position.z);
                if(state.snowEnabled) respawn(p);
                else {p.position.y=landedY;p.drift=glm::vec3(0);p.settled=true;p.liftThreshold=randomFloat(.08f,.72f);}
            }
        }
    }

    void onKey(SceneState& state, int key, int action) {
        if (action != GLFW_PRESS && action != GLFW_REPEAT) return;
        if (key == GLFW_KEY_SPACE && action == GLFW_PRESS && !state.firstPerson) {
            snowTurbulence=1.0f; snowUpdraft=.85f;
            shakeDirection=-shakeDirection;
            snowSwirl=shakeDirection*randomFloat(1.7f,2.4f);
            for (auto& p : particles) {
                if (p.settled) p.liftThreshold=randomFloat(.08f,.72f);
                else p.drift+=glm::vec3(randomFloat(-2.f,2.f),randomFloat(.6f,2.6f),randomFloat(-2.f,2.f));
            }
        }
        if (key == GLFW_KEY_LEFT_BRACKET) state.domeAlpha = glm::max(.05f, state.domeAlpha - .05f);
        if (key == GLFW_KEY_RIGHT_BRACKET) state.domeAlpha = glm::min(.65f, state.domeAlpha + .05f);
        if (key == GLFW_KEY_F6 && action == GLFW_PRESS) {
            previewSnow();
            titleTimer = 1.f;
        }
        if (key == GLFW_KEY_G && action == GLFW_PRESS) {
            accumulation = !accumulation;
            titleTimer = 1.f;
            std::cout << "[Snow V5] Accumulation " << (accumulation ? "ON" : "OFF") << std::endl;
        }
        // N main.cpp  .     .
        //   update()      .
    }

    static void renderContents(const RenderContext& context, const SceneState& state) {
        renderSurfaces(context, state);
        if (!snowVAO) return;
        if (!context.program && !flakeProgram) return;

        const std::size_t activeFlakes = particles.size();
        snowVertices.resize(activeFlakes + shed.size());
        //      .
        for (std::size_t i = 0; i < activeFlakes; ++i) {
            snowVertices[i] = Vertex{ particles[i].position,
                                    glm::vec3(0.0f, 1.0f, 0.0f),
                                    glm::vec2(particles[i].size * 1.6f, particles[i].phase + state.timeSeconds * (.4f + glm::length(particles[i].drift))) };
        }

        for (std::size_t i = 0;i < shed.size();++i) snowVertices[activeFlakes + i] = Vertex{ shed[i].p,glm::vec3(0,1,0),glm::vec2(shed[i].size,float(i) * 2.399963f + state.timeSeconds * .5f) };

        //    ,    .
        GLint oldProgram = 0, oldVAO = 0, oldVBO = 0;
        GLfloat oldPointSize = 1.0f;
        glGetIntegerv(GL_CURRENT_PROGRAM, &oldProgram);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &oldVAO);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &oldVBO);
        glGetFloatv(GL_POINT_SIZE, &oldPointSize);
        GLboolean oldProgramPointSize = glIsEnabled(GL_PROGRAM_POINT_SIZE);

        if (flakeProgram && context.view && context.projection) {
            GLboolean blend = glIsEnabled(GL_BLEND), depthWrite;glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrite);
            GLint sr, dr, sa, da, er, ea;glGetIntegerv(GL_BLEND_SRC_RGB, &sr);glGetIntegerv(GL_BLEND_DST_RGB, &dr);glGetIntegerv(GL_BLEND_SRC_ALPHA, &sa);glGetIntegerv(GL_BLEND_DST_ALPHA, &da);glGetIntegerv(GL_BLEND_EQUATION_RGB, &er);glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &ea);
            glUseProgram(flakeProgram);glUniformMatrix4fv(glGetUniformLocation(flakeProgram, "view"), 1, GL_FALSE, glm::value_ptr(*context.view));glUniformMatrix4fv(glGetUniformLocation(flakeProgram, "projection"), 1, GL_FALSE, glm::value_ptr(*context.projection));
            glUniform1i(glGetUniformLocation(flakeProgram, "lamp"), state.houseLight ? 1 : 0);glUniform1f(glGetUniformLocation(flakeProgram, "night"), nightBlend);
            glEnable(GL_BLEND);glBlendEquation(GL_FUNC_ADD);glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);glDepthMask(GL_FALSE);glEnable(GL_PROGRAM_POINT_SIZE);
            glBindVertexArray(snowVAO);glBindBuffer(GL_ARRAY_BUFFER, snowVBO);glBufferSubData(GL_ARRAY_BUFFER, 0, snowVertices.size() * sizeof(Vertex), snowVertices.data());glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(snowVertices.size()));
            glDepthMask(depthWrite);glBlendFuncSeparate(sr, dr, sa, da);glBlendEquationSeparate(er, ea);if (!blend)glDisable(GL_BLEND);if (!oldProgramPointSize)glDisable(GL_PROGRAM_POINT_SIZE);
            glBindVertexArray(oldVAO);glBindBuffer(GL_ARRAY_BUFFER, oldVBO);glUseProgram(oldProgram);return;
        }
        if (!context.program) return;
        glUseProgram(context.program);
        const GLint modelLoc = glGetUniformLocation(context.program, "uModel");
        const GLint colorLoc = glGetUniformLocation(context.program, "uColor");
        const GLint alphaLoc = glGetUniformLocation(context.program, "uAlpha");
        GLfloat oldModel[16], oldColor[3], oldAlpha;
        glGetUniformfv(context.program, modelLoc, oldModel);
        glGetUniformfv(context.program, colorLoc, oldColor);
        glGetUniformfv(context.program, alphaLoc, &oldAlpha);

        //      Model   .
        // View, Projection,  main.cpp    .
        const glm::mat4 model(1.0f);
        glUniformMatrix4fv(modelLoc, 1, GL_FALSE, glm::value_ptr(model));
        glUniform3f(colorLoc, 1.0f, 1.0f, 1.0f);
        glUniform1f(alphaLoc, 1.0f);

        glBindVertexArray(snowVAO);
        glBindBuffer(GL_ARRAY_BUFFER, snowVBO);
        glBufferSubData(GL_ARRAY_BUFFER, 0, snowVertices.size() * sizeof(Vertex), snowVertices.data());
        // GLSL         .
        glDisable(GL_PROGRAM_POINT_SIZE);
        glPointSize(SnowPointSize);
        glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(snowVertices.size()));

        //        .
        glPointSize(oldPointSize);
        if (oldProgramPointSize) glEnable(GL_PROGRAM_POINT_SIZE);
        glUniformMatrix4fv(modelLoc, 1, GL_FALSE, oldModel);
        glUniform3fv(colorLoc, 1, oldColor);
        glUniform1f(alphaLoc, oldAlpha);
        glBindVertexArray(static_cast<GLuint>(oldVAO));
        glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(oldVBO));
        glUseProgram(static_cast<GLuint>(oldProgram));
    }

    void render(const RenderContext& context, const SceneState& state) {
        if (context.view && context.projection) {
            cursorInvVP = glm::inverse((*context.projection) * (*context.view));
            cursorCameraReady = true;
        }
        if (context.view) {
            const glm::mat4& v = *context.view;
            screenRight = glm::normalize(glm::vec3(v[0][0], v[1][0], v[2][0]));
            screenUp = glm::normalize(glm::vec3(v[0][1], v[1][1], v[2][1]));
        }
        renderTransition(state);
        renderContents(context, state);
        renderDecor(context, state);
        if (!state.firstPerson) renderGlass(context, state);
    }

    void reset(SceneState& state) {
        state.snowEnabled = false;
        snowDepth = 0.0f;
        for (auto& row : heights)for (auto& h : row)h = 0.f;
        roofSnow = 0.f;treeSnow = 0.f;slideTimer = 0.f;iceGrowth = 0.f;liftBudget = 0.f;shed.clear();shedBudget = 0.f;nightBlend = 0.f;snowMeshDirty = true;titleTimer = 1.f;
        frostAmount = 0.f;frostBrushNext = 0;for (auto& b : frostBrush)b = glm::vec4(0.f);
        accumulation = true;
        state.domeAlpha = .22f;
        resetParticles();
        // R  . VAO/VBO   .
        //       GPU 
        //   OpenGL    .
    }

} // namespace Wonwoo
