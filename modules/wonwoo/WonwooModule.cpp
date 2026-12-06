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
#include <algorithm>

namespace {
    // 2:    +   .  : y-up,   5.
    constexpr std::size_t SnowCount = 1400;
    constexpr float DepositScale = 900.0f / static_cast<float>(SnowCount);
    constexpr float SnowRadius = 4.8f;
    constexpr float SpawnDiskRadius = 4.4f;
    bool accumulation = true;
    constexpr float GroundY = 0.06f;  //   
    constexpr float SnowPointSize = 5.75f;
    constexpr unsigned int SnowSeed = 2026;

    struct SnowParticle {
        glm::vec3 position;
        float fallSpeed;
        glm::vec3 drift{ 0.0f }; //    
        float phase = 0.0f, drag = 2.0f, size = 1.0f, liftThreshold = .25f, liftHeight = .7f;
        bool settled = false;
        bool onObject = false;
    };

    std::vector<SnowParticle> particles;
    std::vector<Vertex> snowVertices; //  3 + 3 + UV2 
    std::mt19937 randomEngine(SnowSeed);
    GLuint snowVAO = 0;
    GLuint snowVBO = 0;

    //     GLFW     .
    bool snowWasEnabled = false;
    float snowWakeBudget = 0.0f, snowTurbulence = 0.0f, snowSwirl = 0.0f, snowUpdraft = 0.0f;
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
        const bool keyboardShake = glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS;
        cursorTargetValid = active && cursorToDome(window, x, y, cursorTarget);
        float target = 0.f; // A stationary mouse is not a shake.
        glm::vec3 desiredWind(0.f);
        if (active && shakeWasActive) {
            const float dx = static_cast<float>((x - previousMouseX) / elapsed);
            const float dy = static_cast<float>((previousMouseY - y) / elapsed);
            const float speed = std::sqrt(dx * dx + dy * dy);
            target = glm::max(target, glm::clamp((speed - 8.f) / 260.f, 0.f, 1.f));
            if (speed > 1.f) {
                desiredWind = (screenRight * dx + screenUp * dy) * (target / speed);
                shakeDirection = dx / speed;
            }
        }
        if (keyboardShake) {
            const float sway = std::sin(static_cast<float>(glfwGetTime()) * 9.f);
            target = glm::max(target, .85f);
            desiredWind += screenRight * (sway * 2.f) + screenUp * .35f;
            shakeDirection = sway;
        }
        previousMouseX = x;
        previousMouseY = y;
        shakeWasActive = active;
        rightWasDown = active || keyboardShake;
        const float rate = target > shakeStrength ? 22.f : 2.2f;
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
        SnowParticle result{ p,randomFloat(.10f,.32f) };
        result.phase = randomFloat(0.0f, 6.2831853f);
        result.drag = randomFloat(1.4f, 3.1f);
        result.size = randomFloat(.55f, 1.2f);
        result.liftThreshold = randomFloat(.08f, .72f);
        result.liftHeight = randomFloat(.24f, .94f);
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
        particle.fallSpeed = randomFloat(.10f, .32f);
        particle.drift = glm::vec3(0.0f);
        particle.settled = false; particle.onObject = false;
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
    struct Shed { glm::vec3 p, v; float size; bool fromStructure = false; float age = 0.f; };
    std::vector<Shed> shed;
    float shedBudget = 0.f;
    float slideTimer = 0.f, iceGrowth = 0.f;
    constexpr std::size_t ShedMax = 850;
    constexpr std::size_t StructureShedMax = 580;
    constexpr std::size_t GroundShedMax = 270;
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
    // Village geometry uses local coordinates; simulation uses the exterior scale.
    // The exact transforms match renderScene/drawInteriorVillage in main.cpp.
    constexpr float VillageScale = Village::ExteriorScale;
    glm::vec3 villageToSnow(glm::vec3 p) { p.z -= Village::PlazaCenterZ; return p * VillageScale; }
    glm::vec3 snowToViewWorld(glm::vec3 p, bool firstPerson) {
        if (!firstPerson) return p;
        p /= VillageScale; p.z += Village::PlazaCenterZ; return p;
    }
    // Small star ornaments on the outer faces of the seven-layer center tree.
    glm::vec3 treeStarPosition(int i) {
        const float a = float(i) * 2.399963f;
        const int layer = i + 1;
        const float t = float(layer) / 6.f;
        const float cy = .85f + t * 4.9f;
        const float h = 1.55f - t * .48f;
        const float r = (2.35f - t * 1.72f) * .72f + .10f;
        return { std::cos(a) * r, cy - .22f * h, Village::PlazaCenterZ + std::sin(a) * r };
    }
    struct VillageLight { glm::vec4 posRadius, directionCone, colorPower; };
    constexpr int MaxVillageLights = 128;
    std::vector<VillageLight> villageLights(const SceneState& state) {
        std::vector<VillageLight> out;
        if (!state.houseLight) return out;
        const float scale = state.firstPerson ? 1.f : VillageScale;
        auto add = [&](glm::vec3 p, glm::vec3 d, float radius, float cone, glm::vec3 color, float power) {
            p = snowToViewWorld(villageToSnow(p), state.firstPerson);
            out.push_back({ glm::vec4(p,radius * scale),glm::vec4(glm::normalize(d),cone),glm::vec4(color,power) });
            };
        float a = state.timeSeconds * Village::TrainAngularSpeed;
        glm::vec3 forward(std::cos(a), 0, -std::sin(a));
        glm::vec3 head(std::sin(a) * Village::TrainRadius, .52f, Village::PlazaCenterZ + std::cos(a) * Village::TrainRadius);
        for (float side : {-.25f, .25f}) add(head + forward * (Village::TrainCarHalfLength + .14f) + glm::vec3(std::sin(a) * side, 0, std::cos(a) * side), forward + glm::vec3(0, -.16f, 0), 6.0f, .48f, { 1.f,.86f,.62f }, 4.5f);
        for (int i = 0;i < 6;++i) {
            float a = 6.2831853f * i / 6.f; glm::vec3 inward(-std::sin(a), 0, -std::cos(a));
            glm::vec3 p(std::sin(a) * Village::HomeRadius, .30f, Village::PlazaCenterZ + std::cos(a) * Village::HomeRadius);
            add(p + inward * .76f, inward + glm::vec3(0, -.36f, 0), 3.35f, .05f, { 1.f,.67f,.30f }, 2.55f);
        }
        for (int i = 0;i < 14;++i) {
            if (i == 0) continue;
            float a = i < 6 ? 6.2831853f * (i + .5f) / 6.f : 6.2831853f * (i - 6) / 8.f;float r = i < 6 ? Village::PlazaLampRadius : Village::OuterLampRadius;
            add({ std::sin(a) * r,.96f,Village::PlazaCenterZ + std::cos(a) * r }, { 0,-1,0 }, 3.35f, 0.f, { 1.f,.72f,.34f }, 7.2f);
        }
        for (float side : {-1.25f, 1.25f}) {
            const float a = Village::StationYaw, r = 8.5f;
            add({ std::sin(a) * r + std::cos(a) * side,.96f,Village::PlazaCenterZ + std::cos(a) * r - std::sin(a) * side },
                { 0,-1,0 }, 3.35f, 0.f, { 1.f,.72f,.34f }, 7.2f);
        }
        add({ 0,state.firstPerson ? 6.55f : 6.55f * 1.35f,Village::PlazaCenterZ }, { 0,-1,0 }, 3.8f, -1.f, { 1.f,.80f,.34f }, 2.2f);
        // Each cabin has two windows; keep these after the existing lights.
        for (int i = 0;i < 6;++i) {
            float a = 6.2831853f * i / 6.f;
            glm::vec3 inward(-std::sin(a), 0, -std::cos(a)), right(-std::cos(a), 0, std::sin(a));
            glm::vec3 center(std::sin(a) * Village::HomeRadius, 1.33f, Village::PlazaCenterZ + std::cos(a) * Village::HomeRadius);
            for (float side : {-.6222f, .6222f})
                add(center + inward * .91f + right * side, inward + glm::vec3(0, -.28f, 0), 3.5f, 0.f, { 1.f,.69f,.31f }, 3.75f);
        }
        const glm::vec3 bulbs[] = { { 1.f,.74f,.29f },{ .95f,.23f,.19f },{ .92f,.84f,.56f },{ .28f,.65f,.38f } };
        for (int side = 0;side < 6;++side) {
            const float a = 6.2831853f * side / 6.f, b = 6.2831853f * (side + 1) / 6.f;
            const glm::vec2 start(std::sin(a) * 8.05f, Village::PlazaCenterZ + std::cos(a) * 8.05f);
            const glm::vec2 end(std::sin(b) * 8.05f, Village::PlazaCenterZ + std::cos(b) * 8.05f);
            // Representative colored lights illuminate each string; all bulbs still glow.
            for (int i = 0;i <= 12;i += 4) {
                const float t = float(i) / 12.f; const glm::vec2 p = glm::mix(start, end, t);
                add({ p.x,2.65f - .38f * std::sin(3.1415926f * t),p.y }, { 0,-1,0 }, 2.3f, -1.f, bulbs[(i + side) % 4], 1.65f);
            }
        }
        return out;
    }
    void uploadVillageLights(GLuint program, const SceneState& state) {
        auto lights = villageLights(state); int count = static_cast<int>(glm::min(lights.size(), static_cast<std::size_t>(MaxVillageLights)));
        glUniform1i(glGetUniformLocation(program, "vLightCount"), count);
        glm::vec4 p[MaxVillageLights] = {}, d[MaxVillageLights] = {}, c[MaxVillageLights] = {};
        for (int i = 0;i < count;++i) { p[i] = lights[i].posRadius;d[i] = lights[i].directionCone;c[i] = lights[i].colorPower; }
        if (count) { glUniform4fv(glGetUniformLocation(program, "vLightPos[0]"), count, glm::value_ptr(p[0]));glUniform4fv(glGetUniformLocation(program, "vLightDir[0]"), count, glm::value_ptr(d[0]));glUniform4fv(glGetUniformLocation(program, "vLightColor[0]"), count, glm::value_ptr(c[0])); }
    }
    struct SnowSurface { glm::vec3 center, scale; float yaw; bool cone; int group; bool active = true; bool foliage = false; int roundedRoof = 0; int trainCar = -1; };
    // Stable per-car profiles: different exposure, maximum depth and footprint.
    float trainSnowCapacity(const SnowSurface& o) {
        constexpr float caps[] = { .76f, .96f, .48f, .82f, .61f };
        return o.trainCar >= 0 ? caps[o.trainCar % 5] : 1.f;
    }
    float trainSnowRate(const SnowSurface& o) {
        constexpr float rates[] = { .82f, 1.12f, .58f, .91f, .73f };
        return o.trainCar >= 0 ? rates[o.trainCar % 5] : 1.f;
    }
    // 1: station, 2: locomotive, 3: passenger carriage.
    bool roundedRoofSlabs = false;
    std::vector<SnowSurface> villageSurfaces;
    std::vector<float> surfaceSnow;
    std::vector<float> pendingSurfaceSnow;
    std::vector<float> shakeSurfaceLoss, shakeSurfaceCredit;
    float surfaceShakeRecovery = 0.f;
    float snowfallAge = 0.f;
    // Accelerated presentation timing, not an instant white coating.
    constexpr float SnowStartDelay = 2.5f;
    void refreshVillageSurfaces(float time, bool firstPerson) {
        villageSurfaces.clear();
        auto add = [](glm::vec3 p, glm::vec3 size, float yaw, bool cone, int group) {
            villageSurfaces.push_back({ villageToSnow(p),size * VillageScale,yaw,cone,group });
            };
        for (int i = 0;i < 6;++i) {
            float a = 6.2831853f * i / 6.f;
            float x = std::sin(a) * Village::HomeRadius, z = Village::PlazaCenterZ + std::cos(a) * Village::HomeRadius;
            add({ x,1.48f * 1.9f,z }, { 2.10f * 1.22f,.72f * 1.9f,1.79f * 1.22f }, a + 3.1415926f, false, 0);
        }
        for (int i = 0;i < 7;++i) {
            float t = i / 6.f;
            // harim/work: exterior tree has a separate nonuniform transform.
            const float horizontal = firstPerson ? 1.f : 1.20f;
            const float vertical = firstPerson ? 1.f : 1.35f;
            add({ 0,(.85f + t * 4.9f) * vertical,Village::PlazaCenterZ },
                { (2.35f - t * 1.72f) * horizontal,(1.55f - t * .48f) * vertical,(2.35f - t * 1.72f) * horizontal }, 0, true, 1);
            villageSurfaces.back().foliage = true;
        }
        for (int i = 0;i < 8;++i) {
            float a = 6.2831853f * i / 8.f, x = std::sin(a) * Village::OuterTreeRadius, z = Village::PlazaCenterZ + std::cos(a) * Village::OuterTreeRadius;
            const float k = .62f;
            add({ x,1.f * k,z }, { .85f * k,1.5f * k,.85f * k }, 0, true, 1); villageSurfaces.back().foliage = true;
            add({ x,1.65f * k,z }, { .62f * k,1.25f * k,.62f * k }, 0, true, 1); villageSurfaces.back().foliage = true;
            add({ x,2.12f * k,z }, { .40f * k,.95f * k,.40f * k }, 0, true, 1);
            add({ x,1.34f * k,z }, { .69f * k,.75f * k,.69f * k }, 0, true, 1); villageSurfaces.back().foliage = true;
            add({ x,1.83f * k,z }, { .48f * k,.57f * k,.48f * k }, 0, true, 1); villageSurfaces.back().foliage = true;
        }
        add({ Village::StationX - .02f * std::sin(Village::StationYaw),1.91f,
              Village::StationZ - .02f * std::cos(Village::StationYaw) },
            { 2.25f,.05f,1.02f }, Village::StationYaw, false, 2);
        villageSurfaces.back().roundedRoof = 1;
        for (int i = 0;i < Village::TrainCarCount;++i) {
            float a = time * Village::TrainAngularSpeed - i * Village::TrainCarSpacing;
            float x = std::sin(a) * Village::TrainRadius, z = Village::PlazaCenterZ + std::cos(a) * Village::TrainRadius;
            if (i == 0) add({ x - .43f * std::cos(a),1.18f,z + .43f * std::sin(a) }, { .62f,.10f,.90f }, a, false, 2);
            else add({ x,Village::TrainRoofHeight,z }, { 1.40f,.025f,.96f }, a, false, 2);
            villageSurfaces.back().roundedRoof = i == 0 ? 2 : 3;
            villageSurfaces.back().trainCar = i;
        }
        // Smaller horizontal surfaces use the same positions as the visible village.
        for (int i = 0;i < 6;++i) {
            const float a = 6.2831853f * i / 6.f, yaw = a + 3.1415926f, c = std::cos(yaw), s = std::sin(yaw);
            const glm::vec3 home(std::sin(a) * Village::HomeRadius, 0, Village::PlazaCenterZ + std::cos(a) * Village::HomeRadius);
            auto homePart = [&](glm::vec3 p, glm::vec3 size, int group) {
                add(home + glm::vec3(c * p.x + s * p.z, p.y, -s * p.x + c * p.z), size, yaw, false, group);
                };
            homePart({ -.58f * 1.22f,1.91f * 1.9f,-.32f * 1.22f }, { .31f * 1.22f,.08f * 1.9f,.31f * 1.22f }, 2);
            homePart({ 0,.95f * 1.9f,.84f * 1.22f }, { .74f * 1.22f,.28f * 1.9f,.46f * 1.22f }, 3);
            const float giftRadius = firstPerson ? Village::InnerGiftRadius : Village::ExteriorGiftRadius;
            for (float xoff : {-.125f, .125f}) for (float zoff : {-.125f, .125f})
                add({ std::sin(a) * giftRadius + xoff,.18f,Village::PlazaCenterZ + std::cos(a) * giftRadius + zoff }, { .15f,.36f,.15f }, 0, false, 2);
            if (i != 0) {
                const float b = 6.2831853f * (i + .5f) / 6.f, byaw = b + 3.1415926f;
                const glm::vec3 bench(std::sin(b) * Village::BenchRadius, 0, Village::PlazaCenterZ + std::cos(b) * Village::BenchRadius);
                for (float z : {-.14f, 0.f, .14f}) add(bench + glm::vec3(std::sin(byaw) * z, .23f, std::cos(byaw) * z), { 1.18f,.08f,.12f }, byaw, false, 2);
                add(bench + glm::vec3(-.19f * std::sin(byaw), .67f, -.19f * std::cos(byaw)), { 1.20f,.04f,.12f }, byaw, false, 2);
                for (float side : {-.48f, .48f}) add(bench + glm::vec3(side * std::cos(byaw), .36f, -side * std::sin(byaw)), { .07f,.05f,.42f }, byaw, false, 2);
                add({ std::sin(b) * Village::PlazaLampRadius,1.15f,Village::PlazaCenterZ + std::cos(b) * Village::PlazaLampRadius }, { .23f,.15f,.23f }, 0, true, 2);
            }
        }
        for (int i = 0;i < 8;++i) {
            const float a = 6.2831853f * i / 8.f;
            add({ std::sin(a) * Village::OuterLampRadius,1.15f,Village::PlazaCenterZ + std::cos(a) * Village::OuterLampRadius }, { .23f,.15f,.23f }, 0, true, 2);
        }
        for (float side : {-1.25f, 1.25f}) {
            const float a = Village::StationYaw, r = 8.5f;
            add({ std::sin(a) * r + std::cos(a) * side,1.15f,Village::PlazaCenterZ + std::cos(a) * r - std::sin(a) * side }, { .23f,.15f,.23f }, 0, true, 2);
        }
        // Keep indices stable across both camera modes; extra trees exist outside only.
        for (int i = 1;i < 6;++i) {
            const float a = 6.2831853f * i / 6.f + Village::ExtraTreeAngleOffset;
            const float x = std::sin(a) * Village::ExtraTreeRadius, z = Village::PlazaCenterZ + std::cos(a) * Village::ExtraTreeRadius, k = .80f;
            add({ x,1.f * k,z }, { .85f * k,1.5f * k,.85f * k }, 0, true, 1); villageSurfaces.back().foliage = true; villageSurfaces.back().active = !firstPerson;
            add({ x,1.65f * k,z }, { .62f * k,1.25f * k,.62f * k }, 0, true, 1); villageSurfaces.back().foliage = true; villageSurfaces.back().active = !firstPerson;
            add({ x,2.12f * k,z }, { .40f * k,.95f * k,.40f * k }, 0, true, 1); villageSurfaces.back().active = !firstPerson;
            add({ x,1.34f * k,z }, { .69f * k,.75f * k,.69f * k }, 0, true, 1); villageSurfaces.back().foliage = true; villageSurfaces.back().active = !firstPerson;
            add({ x,1.83f * k,z }, { .48f * k,.57f * k,.48f * k }, 0, true, 1); villageSurfaces.back().foliage = true; villageSurfaces.back().active = !firstPerson;
        }
        if (surfaceSnow.size() != villageSurfaces.size()) {
            surfaceSnow.assign(villageSurfaces.size(), 0.f);
            pendingSurfaceSnow.assign(villageSurfaces.size(), 0.f);
            shakeSurfaceLoss.assign(villageSurfaces.size(), 0.f);
            shakeSurfaceCredit.assign(villageSurfaces.size(), 0.f);
        }
    }
    glm::vec2 surfaceLocal(const SnowSurface& o, float x, float z) {
        float dx = x - o.center.x, dz = z - o.center.z, c = std::cos(o.yaw), q = std::sin(o.yaw);
        return { c * dx - q * dz,q * dx + c * dz };
    }
    constexpr int FoliageSegments = 48, FoliageRings = 12;
    const glm::vec3& foliageVertex(int j, int k) {
        static const auto mesh = [] {
            std::vector<glm::vec3> v;
            for (int a = 0;a <= FoliageSegments;++a) for (int b = 0;b <= FoliageRings;++b) {
                const float angle = 6.2831853f * a / FoliageSegments, t = float(b) / FoliageRings;
                const float r = (1.f - t) * (1.f + .055f * std::sin(angle * 7.f + b * .7f) + .025f * std::sin(angle * 13.f)) * (.92f + .08f * std::cos(t * 3.1415926f * 8.f));
                v.emplace_back(r * std::cos(angle), t - .5f, r * std::sin(angle));
            }
            return v;
            }();
        return mesh[j * (FoliageRings + 1) + k];
    }
    float crossXZ(glm::vec2 a, glm::vec2 b) { return a.x * b.y - a.y * b.x; }
    float foliageTop(glm::vec2 p) {
        if (glm::dot(p, p) > 1.08f * 1.08f) return -100.f;
        if (glm::dot(p, p) < 1e-12f) return .5f;
        float a = std::atan2(p.y, p.x); if (a < 0.f)a += 6.2831853f;
        const int j = glm::clamp(int(a * FoliageSegments / 6.2831853f), 0, FoliageSegments - 1);
        float best = -100.f;
        auto tri = [&](glm::vec3 A, glm::vec3 B, glm::vec3 C) {
            const glm::vec2 ab(B.x - A.x, B.z - A.z), ac(C.x - A.x, C.z - A.z), ap(p.x - A.x, p.y - A.z);
            const float det = crossXZ(ab, ac); if (std::abs(det) < 1e-9f)return;
            const float u = crossXZ(ap, ac) / det, v = crossXZ(ab, ap) / det;
            if (u >= -1e-5f && v >= -1e-5f && u + v <= 1.00001f)best = glm::max(best, A.y + u * (B.y - A.y) + v * (C.y - A.y));
            };
        for (int k = 0;k < FoliageRings;++k) {
            const auto A = foliageVertex(j, k), B = foliageVertex(j + 1, k), C = foliageVertex(j + 1, k + 1), D = foliageVertex(j, k + 1);
            tri(A, D, C);tri(A, C, B);
        }
        return best;
    }
    // Soft, asymmetric rounded-rectangle snowdrifts. The same profile is used
    // by the visible mesh, the falling-particle collision and the shake emitter.
    bool hasPermanentRoofSnow(const SnowSurface& o) {
        return roundedRoofSlabs && (o.roundedRoof == 1 || o.roundedRoof == 3);
    }
    float roundedRoofBase(const SnowSurface& o) {
        if (hasPermanentRoofSnow(o)) {
            // Actual brown station roof and green carriage roof top, in village units.
            return o.center.y - (o.roundedRoof == 1 ? .19f : .01f) * VillageScale;
        }
        return o.center.y + o.scale.y * .5f;
    }
    glm::vec2 roundedRoofHalf(const SnowSurface& o, float h) {
        const float f = hasPermanentRoofSnow(o) ? .88f + .17f * h : .96f * std::sqrt(glm::max(0.f, h));
        if (o.roundedRoof == 3) {
            constexpr float length[] = { 1.f,1.04f,.82f,.96f,.89f };
            constexpr float width[] = { 1.f,1.01f,.88f,.96f,.91f };
            const int car = o.trainCar % 5;
            return glm::vec2(o.scale.x * length[car], o.scale.z * width[car]) * (.5f * f);
        }
        return glm::vec2(o.scale.x, o.scale.z) * (.5f * f);
    }
    float roundedRoofEdge(float angle, std::size_t i) {
        const float c = std::abs(std::cos(angle)), q = std::abs(std::sin(angle));
        const float outline = 1.f / std::pow(std::pow(c, 5.f) + std::pow(q, 5.f), .2f);
        const float wave = .965f + .021f * std::sin(3.f * angle + float(i) * .83f)
            + .014f * std::cos(7.f * angle - float(i) * .57f);
        return outline * wave;
    }
    float roundedRoofLift(const SnowSurface& o, std::size_t i, float h, float a, float r) {
        if (r >= 1.f) return 0.f;
        const float baseline = !hasPermanentRoofSnow(o) ? 0.f :
            (o.roundedRoof == 1 ? .215f : .055f * trainSnowCapacity(o)) * VillageScale;
        const float extra = (o.roundedRoof == 1 ? .043f : (o.roundedRoof == 2 ? .035f : .040f)) * h;
        const float dome = std::pow(glm::max(0.f, 1.f - r * r), .62f);
        const float x = r * std::cos(a), z = r * std::sin(a);
        const float ripple = .96f + .065f * std::sin(4.2f * x + 1.7f * z + float(i) * .9f)
            + .045f * std::cos(3.1f * z - 2.5f * x + float(i) * .7f);
        return (baseline + extra) * dome * ripple;
    }
    glm::vec2 roundedRoofXZ(const SnowSurface& o, std::size_t i, float h, float a, float r) {
        const auto half = roundedRoofHalf(o, h);
        const float e = roundedRoofEdge(a, i) * r;
        return glm::vec2(half.x * std::cos(a) * e, half.y * std::sin(a) * e);
    }
    float surfaceY(const SnowSurface& o, float x, float z) {
        if (!o.active) return -100.f;
        glm::vec2 p = surfaceLocal(o, x, z);
        if (o.group == 0 || o.group == 3) {
            if (std::abs(p.x) > o.scale.x * .5f || std::abs(p.y) > o.scale.z * .5f) return -100.f;
            return o.center.y + o.scale.y * (.5f - 2.f * std::abs(p.x) / o.scale.x);
        }
        if (o.cone) {
            const glm::vec2 q(p.x / o.scale.x, p.y / o.scale.z);
            if (o.foliage) { const float y = foliageTop(q);return y < -99.f ? -100.f : o.center.y + o.scale.y * y; }
            const float r = glm::length(q);if (r > 1.f)return -100.f;return o.center.y + o.scale.y * (.5f - r);
        }
        if (o.roundedRoof) {
            const float hx = hasPermanentRoofSnow(o) ? (o.roundedRoof == 1 ? 2.45f : 1.50f) * VillageScale * .5f : o.scale.x * .5f;
            const float hz = hasPermanentRoofSnow(o) ? (o.roundedRoof == 1 ? 1.18f : 1.04f) * VillageScale * .5f : o.scale.z * .5f;
            if (std::abs(p.x) > hx || std::abs(p.y) > hz) return -100.f;
            return roundedRoofBase(o);
        }
        if (std::abs(p.x) > o.scale.x * .5f || std::abs(p.y) > o.scale.z * .5f)return -100.f;
        return o.center.y + o.scale.y * .5f;
    }
    float snowContactY(std::size_t i, float x, float z) {
        const auto& o = villageSurfaces[i];
        const float y = surfaceY(o, x, z), h = surfaceSnow[i];
        if (y < -99.f)return y;
        const auto p = surfaceLocal(o, x, z);
        if (o.roundedRoof) {
            if (h < .012f && !hasPermanentRoofSnow(o))return y;
            const auto half = roundedRoofHalf(o, h);
            if (half.x < .0001f || half.y < .0001f)return y;
            const glm::vec2 q(p.x / half.x, p.y / half.y);
            const float a = std::atan2(q.y, q.x);
            const float r = glm::length(q) / roundedRoofEdge(a, i);
            return y + roundedRoofLift(o, i, h, a, r);
        }
        if (h < .012f)return y;
        if (o.cone) {
            const float r = glm::length(glm::vec2(p.x / o.scale.x, p.y / o.scale.z));
            const float a = std::atan2(p.y / o.scale.z, p.x / o.scale.x);
            const float threshold = .035f + .25f * (.5f + .5f * std::sin(a * 4.f + float(i) * 1.73f)) + .11f * (.5f + .5f * std::cos(a * 7.f - float(i)));
            const float cover = o.group == 1 ? glm::smoothstep(threshold, threshold + .38f, h) * h : glm::smoothstep(.02f, .65f, h);
            const float t = glm::clamp(.5f - (y - o.center.y) / o.scale.y, 0.f, 1.f);
            const float radial = o.foliage ? t : r;
            const float outer = .985f, inner = outer * (1.f - (o.group == 1 ? .72f : 1.f) * cover);
            if (radial < inner || radial>1.01f || cover < .001f)return y;
            const bool central = o.group == 1 && i >= 6 && i < 13;
            const float u = glm::clamp((radial - inner) / glm::max(.001f, outer - inner), 0.f, 1.f);
            const float thick = glm::min(o.scale.x * (central ? .32f : .22f), central ? .095f : .052f) * h;
            return y + cover * (.0025f + thick * (.22f + .78f * std::sin(3.1415926f * u)) * (.9f + .1f * std::cos(a * 7.f + u * 4.f)));
        }
        const float f = h;
        if (o.group == 0 || o.group == 3) {
            const float w = o.scale.x * .5f * f;
            if (std::abs(p.x) > w || std::abs(p.y) > o.scale.z * .495f)return y;
            const float u = std::abs(p.x) / glm::max(w, .0001f);
            return y + .001f + glm::min(.045f, o.scale.y * .13f) * h * (.20f + .80f * (1.f - u * u)) * (.91f + .09f * std::cos(p.y * 21.f + float(i)));
        }
        const float w = o.scale.x * .49f * f, d = o.scale.z * .49f * f;
        if (std::abs(p.x) > w || std::abs(p.y) > d)return y;
        const float a = p.x / glm::max(w, .0001f), b = p.y / glm::max(d, .0001f);
        return y + .0008f + glm::min(.025f, glm::min(o.scale.x, o.scale.z) * .18f) * h * (.18f + .82f * glm::max(0.f, (1.f - a * a) * (1.f - b * b))) * (.90f + .10f * std::cos(a * 9.f + b * 7.f + float(i)));
    }
    // Detect the first crossing of the upper surface and its snow cap.
    bool objectLanding(glm::vec3 before, glm::vec3 after, bool accumulate,
        glm::vec3* contact = nullptr, bool redeposit = false) {
        if (after.y >= before.y) return false;
        int best = -1; float earliest = 2.f; glm::vec3 hit(0.f);
        for (std::size_t i = 0;i < villageSurfaces.size();++i) {
            const auto& o = villageSurfaces[i]; if (!o.active) continue;
            const float extent = o.scale.x + o.scale.z;
            // Reject vertically distant surfaces before expensive foliage queries.
            if (after.y > o.center.y + o.scale.y * .5f + .12f || before.y < o.center.y - o.scale.y * .5f) continue;
            if (glm::min(before.x, after.x) > o.center.x + extent || glm::max(before.x, after.x) < o.center.x - extent ||
                glm::min(before.z, after.z) > o.center.z + extent || glm::max(before.z, after.z) < o.center.z - extent) continue;
            const int steps = glm::clamp(int(std::ceil(glm::length(after - before) / .025f)), 2, 8);
            for (int k = 1;k <= steps;++k) {
                const float t = float(k) / steps; if (t >= earliest) break;
                glm::vec3 p = glm::mix(before, after, t), prev = glm::mix(before, after, float(k - 1) / steps);
                const float y = snowContactY(i, p.x, p.z), py = snowContactY(i, prev.x, prev.z);
                if (y < -99.f || p.y>y || prev.y < (py > -99.f ? py : y)) continue;
                float lo = float(k - 1) / steps, hi = t;
                for (int j = 0;j < 6;++j) { float m = (lo + hi) * .5f; auto q = glm::mix(before, after, m);float sy = snowContactY(i, q.x, q.z);if (sy > -99.f && q.y <= sy)hi = m;else lo = m; }
                earliest = hi; best = int(i); hit = glm::mix(before, after, hi);hit.y = snowContactY(i, hit.x, hit.z) + .002f;break;
            }
        }
        if (best < 0)return false;
        if (contact)*contact = hit;
        if (accumulate) {
            if (redeposit) {
                if (!rightWasDown && surfaceShakeRecovery <= 0.f) surfaceSnow[best] = glm::min(trainSnowCapacity(villageSurfaces[best]), surfaceSnow[best] + .0015f);
                else pendingSurfaceSnow[best] = glm::min(.18f, pendingSurfaceSnow[best] + .0015f);
            }
            else pendingSurfaceSnow[best] = glm::min(.18f, pendingSurfaceSnow[best] + .0033f * DepositScale);
        }
        return true;
    }

    bool groundBlocked(float x, float z) {
        for (int i = 0;i < 6;++i) {
            float a = 6.2831853f * i / 6.f;glm::vec3 c = villageToSnow({ std::sin(a) * Village::HomeRadius,0,Village::PlazaCenterZ + std::cos(a) * Village::HomeRadius });
            float dx = x - c.x, dz = z - c.z, cs = std::cos(a), sn = std::sin(a);
            if (std::abs(cs * dx - sn * dz) < .85f * 1.22f * VillageScale && std::abs(sn * dx + cs * dz) < .70f * 1.22f * VillageScale)return true;
        }
        // Keep rail tracks visible and avoid burying the station platform.
        if (std::abs(std::sqrt(x * x + z * z) - Village::TrainRadius * VillageScale) < .44f * VillageScale)return true;
        glm::vec3 st = villageToSnow({ Village::StationX,0,Village::StationZ });
        const float dx = x - st.x, dz = z - st.z, c = std::cos(Village::StationYaw), s = std::sin(Village::StationYaw);
        return std::abs(c * dx - s * dz) < 1.25f * VillageScale && std::abs(s * dx + c * dz) < .36f * VillageScale;
    }
    void updateVillageSnow(const SceneState& state, float dt) {
        refreshVillageSurfaces(state.timeSeconds, state.firstPerson);
        if (state.snowEnabled && accumulation) snowfallAge += dt;
        else snowfallAge = 0.f;
        const float ramp = glm::smoothstep(SnowStartDelay, 7.f, snowfallAge);
        const bool shaking = rightWasDown && shakeStrength > .10f;
        if (shaking) surfaceShakeRecovery = 4.0f;
        else surfaceShakeRecovery = glm::max(0.f, surfaceShakeRecovery - dt);
        if (!rightWasDown && surfaceShakeRecovery <= 0.f) {
            std::fill(shakeSurfaceLoss.begin(), shakeSurfaceLoss.end(), 0.f);
            std::fill(shakeSurfaceCredit.begin(), shakeSurfaceCredit.end(), 0.f);
        }
        std::size_t structureCount = 0;
        for (const auto& q : shed) if (q.fromStructure) ++structureCount;
        float roof = 0.f, tree = 0.f;int nr = 0, nt = 0;
        for (std::size_t i = 0;i < surfaceSnow.size();++i) {
            auto& h = surfaceSnow[i];
            if (!villageSurfaces[i].active) continue;
            if (accumulation && state.snowEnabled && ramp > 0.f && surfaceShakeRecovery <= 0.f) {
                // Meter impacts over time so a burst cannot whiten a whole tree layer.
                const float caught = glm::min(pendingSurfaceSnow[i], dt * .0099f * ramp);
                pendingSurfaceSnow[i] -= caught;
                const float variation = .86f + .14f * std::sin(float(i) * 2.399963f);
                const float rate = villageSurfaces[i].group == 1 ? .0352f : .033f;
                h += (dt * rate * variation * ramp + caught) * trainSnowRate(villageSurfaces[i]);
            }
            else if (!state.snowEnabled || !accumulation) {
                pendingSurfaceSnow[i] = 0.f;
            }
            h -= dt * (.0005f + .003f * (1.f - nightBlend)) * (state.snowEnabled ? .2f : 1.f);
            // Emit small bursts from the actual visible cap, not from inside the mesh.
            // Each gesture removes at most 58% of the initial cap; the rest stays attached.
            const float lossLimit = .58f * (glm::max(0.f, h) + shakeSurfaceLoss[i]);
            if (shaking && h > .025f && shakeSurfaceLoss[i] < lossLimit) {
                const auto& o = villageSurfaces[i];
                const bool central = o.group == 1 && i >= 6 && i < 13;
                const bool roofCap = o.group == 0 || o.group == 3;
                const float rate = central ? 15.f : (roofCap ? 12.f : (o.group == 1 ? 7.f : 5.f));
                shakeSurfaceCredit[i] = glm::min(1.5f, shakeSurfaceCredit[i] + dt * rate * shakeStrength);
                if (shakeSurfaceCredit[i] >= 1.f && structureCount < StructureShedMax && shed.size() < ShedMax) {
                    shakeSurfaceCredit[i] -= 1.f;
                    const float angle = randomFloat(0.f, 6.2831853f);
                    const float c = std::cos(o.yaw), q = std::sin(o.yaw);
                    float x = 0.f, z = 0.f, lift = .012f;
                    glm::vec3 direction(0.f);
                    if (o.cone) {
                        float r = randomFloat(.89f, .97f);
                        if (o.foliage) {
                            const float a = angle * FoliageSegments / 6.2831853f;
                            const int j = glm::clamp(int(a), 0, FoliageSegments - 1);
                            const auto edge = glm::mix(foliageVertex(j, 0), foliageVertex(j + 1, 0), a - j);
                            r *= glm::length(glm::vec2(edge.x, edge.z));
                        }
                        x = std::cos(angle) * o.scale.x * r;
                        z = std::sin(angle) * o.scale.z * r;
                        const float thick = glm::min(o.scale.x * (central ? .32f : .22f), central ? .095f : .052f) * h;
                        lift += thick;
                        direction = glm::vec3(std::cos(angle), 0.f, std::sin(angle));
                    }
                    else if (roofCap) {
                        const float side = randomFloat(0.f, 1.f) < .5f ? -1.f : 1.f;
                        x = side * o.scale.x * .5f * glm::clamp(h, 0.f, 1.f) * randomFloat(.72f, .98f);
                        z = randomFloat(-.44f, .44f) * o.scale.z;
                        lift += glm::min(.045f, o.scale.y * .13f) * h;
                        direction = glm::vec3(side, 0.f, 0.f);
                    }
                    else if (o.roundedRoof) {
                        const auto pos = roundedRoofXZ(o, i, h, angle, randomFloat(.62f, .88f));
                        x = pos.x;z = pos.y;
                        direction = glm::vec3(std::cos(angle), 0.f, std::sin(angle));
                    }
                    else {
                        x = std::cos(angle) * o.scale.x * .45f * h;
                        z = std::sin(angle) * o.scale.z * .45f * h;
                        lift += glm::min(.025f, glm::min(o.scale.x, o.scale.z) * .18f) * h;
                        direction = glm::vec3(std::cos(angle), 0.f, std::sin(angle));
                    }
                    glm::vec3 p = o.center + glm::vec3(c * x + q * z, 0.f, -q * x + c * z);
                    p.y = snowContactY(i, p.x, p.z) + glm::max(.018f, lift * .45f);
                    glm::vec3 outward(c * direction.x + q * direction.z, 0.f, -q * direction.x + c * direction.z);
                    // Find an exposed point rather than emitting behind an overlapping bough.
                    bool exposed = p.y > 0.f && glm::length(p) < SnowRadius - .05f;
                    for (std::size_t j = 0; exposed && j < villageSurfaces.size(); ++j) {
                        if (j == i) continue;
                        const auto& other = villageSurfaces[j];
                        const float bottom = other.center.y - other.scale.y * .5f;
                        if (!other.active || bottom >= p.y || p.y > other.center.y + other.scale.y * .5f + .12f) continue;
                        const float extent = other.scale.x + other.scale.z;
                        if (std::abs(p.x - other.center.x) > extent || std::abs(p.z - other.center.z) > extent) continue;
                        const float top = snowContactY(j, p.x, p.z);
                        if (top > p.y + .008f && bottom < p.y) exposed = false;
                    }
                    if (exposed) {
                        const float removed = glm::min(h * .38f, glm::min((central ? .135f : (roofCap ? .125f : .095f)) * shakeStrength, lossLimit - shakeSurfaceLoss[i]));
                        h -= removed;
                        shakeSurfaceLoss[i] += removed;
                        const int burst = central ? 6 : (roofCap ? 5 : 3);
                        for (int k = 0;k < burst && structureCount < StructureShedMax && shed.size() < ShedMax;++k) {
                            glm::vec3 start = p + outward * (.008f + .009f * k) + glm::vec3(0.f, .008f * k, 0.f);
                            const float radius = glm::length(start);if (radius > SnowRadius - .04f)start *= (SnowRadius - .04f) / radius;
                            glm::vec3 v = outward * randomFloat(1.20f, 1.95f) + glm::vec3(randomFloat(-.24f, .24f), randomFloat(.68f, 1.30f), randomFloat(-.24f, .24f)) + shakeWind * .50f;
                            shed.push_back({ start,v,randomFloat(2.0f,3.0f),true,0.f });
                            ++structureCount;
                        }
                    }
                }
            }
            h = glm::clamp(h, 0.f, trainSnowCapacity(villageSurfaces[i]));
            if (villageSurfaces[i].group == 0) { roof += h;++nr; }
            else if (villageSurfaces[i].group == 1) { tree += h;++nt; }
        }
        roofSnow = nr ? roof / nr * .38f : 0.f;treeSnow = nt ? tree / nt : 0.f;
    }
    bool snowMeshDirty = true;
    GLuint flakeProgram = 0;
    float liftBudget = 0.0f;
    float titleTimer = 1.0f;
    constexpr float VisibleMaxDepth = .42f;
    constexpr float VisibleRoofDepth = .38f;
    struct GroundCacheCell { bool blocked; float mound, heat; };
    const GroundCacheCell& groundCache(int x,int z){
        static GroundCacheCell cells[Grid][Grid];
        static bool initialized=false;
        if(!initialized){
            for(int j=0;j<Grid;++j)for(int i=0;i<Grid;++i){
                const float wx=i*Cell-FloorHalf,wz=j*Cell-FloorHalf;
                auto& cell=cells[j][i];
                cell.blocked=wx*wx+wz*wz>4.55f*4.55f || groundBlocked(wx,wz);
                cell.mound=.5f+.5f*std::sin(wx*2.4f)*std::cos(wz*2.1f);
                cell.heat=0.f;
                for(int k=0;k<6;++k){
                    const float a=6.2831853f*k/6.f,r=(Village::HomeRadius-.8f)*VillageScale;
                    const float dx=wx-std::sin(a)*r,dz=wz-std::cos(a)*r;
                    cell.heat+=std::exp(-8.f*(dx*dx+dz*dz));
                }
            }
            initialized=true;
        }
        return cells[z][x];
    }
    // A broad, uneven snow bank, in addition to individual landing deposits.
    void growVisibleSnow(float dt) {
        for (int z = 0; z < Grid; ++z) for (int x = 0; x < Grid; ++x) {
            float wx = x * Cell - FloorHalf, wz = z * Cell - FloorHalf;
            const auto& cached=groundCache(x,z);
            if(cached.blocked) continue;
            float mound = cached.mound;
            float cap = .08f + .30f * mound * mound;
            for (const auto& o : villageSurfaces) {
                if (o.group != 2 || o.cone)continue;
                // Reject distant objects before transforming into object space.
                const float extent=o.scale.x+o.scale.z;
                if(std::abs(wx-o.center.x)>extent || std::abs(wz-o.center.z)>extent) continue;
                float y = surfaceY(o, wx, wz);
                if (y > 0.f && y < .45f)cap = glm::min(cap, glm::max(0.f, y - FloorY - .025f));
            }
            float& h = heights[z][x];
            h = glm::min(h, cap);
            if (h < cap) h = glm::min(cap, h + dt * (.0022f + .0066f * mound));
        }
        snowMeshDirty = true;
    }
    // Slow melt: most apparent when snowfall is disabled, with faster melt near windows.
    void meltSnow(const SceneState& state, float dt) {
        float daylight = 1.f - nightBlend;
        float rate = (.00015f + .0015f * daylight) * (state.snowEnabled ? .16f : 1.f);
        bool changed = false;
        for (int z = 0;z < Grid;++z)for (int x = 0;x < Grid;++x) {
            float& h = heights[z][x];if (h <= 0.f)continue;
            const float heat=state.houseLight ? groundCache(x,z).heat : 0.f;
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
            std::string title = "SnowDome | SNOW V57 | N: ";
            title += state.snowEnabled ? "ON" : "OFF";
            title += enabled ? " | G: ON" : " | G: OFF";
            title += " | Roof: " + std::to_string(int(100 * roofSnow / VisibleRoofDepth)) + "%";
            float centerSnow = 0.f;
            for (std::size_t i = 6;i < 13 && i < surfaceSnow.size();++i) centerSnow += surfaceSnow[i] / 7.f;
            title += " | Center tree: " + std::to_string(int(100 * centerSnow)) + "% | Falling: " + std::to_string(shed.size());
            title += " | F6: Preview";
            title += rightWasDown ? " | SHAKE: " + std::to_string(int(shakeStrength * 100.f)) + "%" : " | SHAKE: OFF";
            if (!state.firstPerson) title += " | Jump Y: " + std::to_string(state.snowmanPosition.y);
            glfwSetWindowTitle(w, title.c_str());
        }
    }
    int gridIndex(float x) { return glm::clamp(int(std::floor((x + FloorHalf) / Cell + .5f)), 0, Grid - 1); }
    float groundHeight(float x, float z) {
        const float fx = glm::clamp((x + FloorHalf) / Cell, 0.f, float(Grid - 1)), fz = glm::clamp((z + FloorHalf) / Cell, 0.f, float(Grid - 1));
        const int ix = int(fx), iz = int(fz), jx = glm::min(ix + 1, Grid - 1), jz = glm::min(iz + 1, Grid - 1);
        return glm::mix(glm::mix(heights[iz][ix], heights[iz][jx], fx - ix), glm::mix(heights[jz][ix], heights[jz][jx], fx - ix), fz - iz);
    }
    bool snowFirstPerson = false;
    float groundBaseY(float x, float z) {
        const glm::vec2 local(x / VillageScale, z / VillageScale);
        float pavement = 1.f - glm::smoothstep(6.06f, 6.26f, glm::length(local));
        for (int i = 0;i < 6;++i) {
            const float a = 6.2831853f * i / 6.f;glm::vec2 f(std::sin(a), std::cos(a));
            const float along = glm::dot(local, f), across = std::abs(glm::dot(local, glm::vec2(f.y, -f.x)));
            pavement = glm::max(pavement, glm::smoothstep(5.95f, 6.12f, along) * (1.f - glm::smoothstep(8.24f, 8.43f, along)) * (1.f - glm::smoothstep(.49f, .65f, across)));
        }
        const float v = snowFirstPerson ? 1.f : VillageScale;
        return (FloorY + pavement * (.045f + .054f * v)) * (snowFirstPerson ? VillageScale : 1.f);
    }
    float groundContactY(float x, float z) { return groundBaseY(x, z) + groundHeight(x, z) + .008f; }
    // Lift visible deposits even when N is off; do not erase snow without emitting it.
    void liftGroundSnow(float dt) {
        if (!rightWasDown || shakeStrength < .10f) { liftBudget = 0.f;return; }
        liftBudget = glm::min(40.f, liftBudget + dt * 170.f * shakeStrength);
        int attempts = 0;
        std::size_t groundCount = 0;for (const auto& q : shed)if (!q.fromStructure)++groundCount;
        while (liftBudget >= 1.f && groundCount < GroundShedMax && shed.size() < ShedMax && attempts++ < 240) {
            const int x = int(randomFloat(0.f, float(Grid - 1))), z = int(randomFloat(0.f, float(Grid - 1)));
            const float wx = x * Cell - FloorHalf, wz = z * Cell - FloorHalf;
            float& h = heights[z][x];
            if (h < .009f || wx * wx + wz * wz>4.55f * 4.55f || groundBlocked(wx, wz))continue;
            bool covered = false;
            for (const auto& o : villageSurfaces) { float y = surfaceY(o, wx, wz);if (y > 0.f) { covered = true;break; } }
            if (covered)continue;
            const float a = randomFloat(0.f, 6.2831853f);
            glm::vec3 p(wx, groundContactY(wx, wz) + .017f, wz);
            shed.push_back({ p,glm::vec3(std::cos(a) * randomFloat(.2f,.8f),randomFloat(.85f,1.8f),std::sin(a) * randomFloat(.2f,.8f)) + shakeWind * .35f,randomFloat(.6f,1.2f) });
            ++groundCount;h = glm::max(0.f, h - .012f);liftBudget -= 1.f;snowMeshDirty = true;
        }
    }
    void deposit(float x, float z, float amount = 1.f) {
        if (groundBlocked(x, z)) return;
        int ix = gridIndex(x), iz = gridIndex(z);
        for (int j = -5;j <= 5;++j) for (int i = -5;i <= 5;++i) {
            int a = ix + i, b = iz + j;
            if (a < 0 || a >= Grid || b < 0 || b >= Grid) continue;
            float wx = a * Cell - FloorHalf, wz = b * Cell - FloorHalf;
            if (wx * wx + wz * wz > FloorHalf * FloorHalf) continue;
            if (groundBlocked(wx, wz)) continue;
            float cap = VisibleMaxDepth;
            for (const auto& o : villageSurfaces) { if (o.group != 2 || o.cone)continue;float y = surfaceY(o, wx, wz);if (y > 0.f && y < .45f)cap = glm::min(cap, glm::max(0.f, y - FloorY - .025f)); }
            heights[b][a] = glm::min(cap, heights[b][a] + .0033f * DepositScale * amount * std::exp(-.13f * (i * i + j * j)));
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
        // Fine detached flakes are emitted by updateVillageSnow at the actual objects.
        for (std::size_t i = 0;i < shed.size();) {
            auto& q = shed[i];
            q.age += dt;
            const float terminal = q.fromStructure ? -.48f : -.28f;
            q.v.y += (terminal - q.v.y) * (1.f - std::exp(-1.35f * dt));
            if (rightWasDown) q.v.y += dt * .35f * shakeStrength;
            const float drag = q.fromStructure ? .65f : .8f;
            q.v.x *= std::exp(-drag * dt); q.v.z *= std::exp(-drag * dt);
            if (q.fromStructure) {
                q.v += dt * ambientWind(q.age) * .24f;
                if (rightWasDown) q.v += dt * shakeWind * .24f;
            }
            const glm::vec3 before = q.p;
            q.p += q.v * dt;
            if (q.age > .38f && objectLanding(before, q.p, accumulation, nullptr, true)) { q = shed.back();shed.pop_back();continue; }
            float radius = glm::length(q.p); if (radius > SnowRadius - .03f) { glm::vec3 n = q.p / radius;q.p = n * (SnowRadius - .03f);q.v -= 1.5f * glm::max(0.f, glm::dot(q.v, n)) * n; }
            if (q.p.y <= groundContactY(q.p.x, q.p.z)) {
                if (accumulation) deposit(q.p.x, q.p.z, .12f);
                q = shed.back();shed.pop_back();
            }
            else ++i;
        }
    }

    // Module-local textured surfaces: no changes to shared GLSL or Vertex.
    GLuint surfaceProgram = 0, surfaceVAO[3] = {}, surfaceVBO[3] = {}, surfaceTex[3] = {}, trailVBO = 0;
    GLsizei surfaceCount[3] = {};

    constexpr int GroundGrid = 72;
    std::vector<Vertex> groundVertices;

    constexpr float MaxSnowDepth = .30f;
    GLuint compileSurface(GLenum type, const char* source) {
        GLuint s = glCreateShader(type); glShaderSource(s, 1, &source, nullptr); glCompileShader(s);
        GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) { char log[2048] = {};glGetShaderInfoLog(s, 2048, nullptr, log);std::cerr << log << '\n';glDeleteShader(s);return 0; } return s;
    }


    // Filter only the legacy opaque locomotive puffs in the shared program.
    // No on-disk shared file is modified. The separate steam renderer remains intact.
    void suppressLegacyTrainPuffs(GLuint program, bool enableRoundedRoofs) {
        static GLuint attempted = 0;
        if (!program || attempted == program) return;
        attempted = program;
        GLint count = 0;
        glGetProgramiv(program, GL_ATTACHED_SHADERS, &count);
        if (count != 2) return;
        GLuint attached[2] = {}, vertex = 0, fragment = 0;
        GLsizei actual = 0;
        glGetAttachedShaders(program, 2, &actual, attached);
        for (int i = 0; i < actual; ++i) {
            GLint type = 0; glGetShaderiv(attached[i], GL_SHADER_TYPE, &type);
            if (type == GL_VERTEX_SHADER) vertex = attached[i];
            if (type == GL_FRAGMENT_SHADER) fragment = attached[i];
        }
        if (!vertex || !fragment) return;
        GLint length = 0; glGetShaderiv(fragment, GL_SHADER_SOURCE_LENGTH, &length);
        if (length <= 1) return;
        std::vector<char> buffer(static_cast<std::size_t>(length));
        GLsizei written = 0; glGetShaderSource(fragment, length, &written, buffer.data());
        std::string original(buffer.data(), static_cast<std::size_t>(written));
        std::size_t mainPos = original.find("void main");
        if (mainPos == std::string::npos || original.find("uniform vec3 uColor") == std::string::npos) return;
        std::string modified = original;
        if (modified.find("uniform mat4 uModel") == std::string::npos) {
            modified.insert(mainPos, "uniform mat4 uModel;\n");
        }
        mainPos = modified.find("void main");
        std::string lightDecl = "uniform int vLightCount; uniform vec4 vLightPos[128],vLightDir[128],vLightColor[128]; uniform float villageNight;\n";
        if (modified.find("uniform float stringBulbEmission") == std::string::npos)
            lightDecl += "uniform float stringBulbEmission;\n";
        modified.insert(mainPos, lightDecl);
        mainPos = modified.find("void main");
        std::size_t brace = modified.find('{', mainPos);
        if (brace == std::string::npos) return;
        modified.insert(brace + 1, R"GLSL(
    // Match the old main.cpp sphere draw calls, in either village coordinate system.
    vec3 puffCenter = uModel[3].xyz;
    vec3 puffScale = vec3(length(uModel[0].xyz),length(uModel[1].xyz),length(uModel[2].xyz));
    bool puffColor = distance(uColor,vec3(.80,.86,.88)) < .002;
    bool roundScale = abs(puffScale.x-puffScale.y)<.001 && abs(puffScale.x-puffScale.z)<.001;
    bool interiorPuff = puffScale.x>=.139 && puffScale.x<=.321 && puffCenter.y>=1.379 && puffCenter.y<=2.281 && abs(length(puffCenter.xz-vec2(0,-2.2))-13.3)<.08;
    bool exteriorPuff = puffScale.x>=.0417 && puffScale.x<=.0963 && puffCenter.y>=.4137 && puffCenter.y<=.6843 && abs(length(puffCenter.xz)-3.99)<.024;
    if(puffColor && roundScale && (interiorPuff || exteriorPuff)) discard;
)GLSL");
        if (enableRoundedRoofs) {
            const auto afterPuff = modified.find("if(puffColor && roundScale && (interiorPuff || exteriorPuff)) discard;", brace);
            modified.insert(afterPuff + std::string("if(puffColor && roundScale && (interiorPuff || exteriorPuff)) discard;").size(), R"GLSL(
    // Replace only the two legacy rectangular snow slabs, never the actual roofs.
    bool stationSnow = distance(uColor,vec3(.88,.93,.97)) < .001 &&
        (distance(puffScale,vec3(2.25,.05,1.02)) < .002 || distance(puffScale,vec3(.675,.015,.306)) < .001);
    bool carriageSnow = distance(uColor,vec3(.81,.88,.88)) < .001 &&
        (distance(puffScale,vec3(1.40,.025,.96)) < .002 || distance(puffScale,vec3(.420,.0075,.288)) < .001);
    if(stationSnow || carriageSnow) discard;
)GLSL");
        }
        // Make the original lamp glass and window meshes emissive, without
        // replacing their frames or changing any shared source files.
        std::size_t outputPos = modified.find("FragColor=", brace);
        if (outputPos == std::string::npos) outputPos = modified.find("FragColor =", brace);
        if (outputPos != std::string::npos) {
            modified.insert(outputPos, R"GLSL(
    // Keep directional daylight and local lamps separate. Local lamps obey N.L.
    if(uAlpha > .99){
        vec3 localLight = vec3(0.0);
        for(int i=0;i<vLightCount;++i){
            vec3 delta=vLightPos[i].xyz-vWorldPosition;
            float radius=max(vLightPos[i].w,.001), distance2=dot(delta,delta);
            if(distance2>=radius*radius) continue;
            float r=sqrt(distance2), q=r/radius;
            vec3 Lp=delta/max(r,.001);
            float cone=vLightDir[i].w<0.0?1.0:smoothstep(vLightDir[i].w,min(.98,vLightDir[i].w+.35),dot(-Lp,vLightDir[i].xyz));
            float fall=pow(max(0.0,1.0-q),2.0)/(1.0+12.0*q*q);
            float facing=max(dot(normalize(vWorldNormal),Lp),0.0);
            localLight+=vLightColor[i].rgb*vLightColor[i].w*cone*fall*facing*mix(.045,1.40,villageNight);
        }
        c+=uColor*localLight;
        c=c/(1.0+.20*max(max(c.r,c.g),c.b));
    }
    if(stringBulbEmission > .5){
        vec3 glowColor=mix(uColor,vec3(1.0,.94,.80),mix(.04,.48,villageNight))*mix(.58,1.20,villageNight);
        FragColor=vec4(glowColor,uAlpha);
        return;
    }
    bool litLantern = distance(uColor,vec3(1.0,.78,.38)) < .002 &&
        (distance(puffScale,vec3(.22,.26,.22)) < .003 || distance(puffScale,vec3(.066,.078,.066)) < .001);
    bool litWindow = distance(uColor,vec3(1.0,.72,.30)) < .002 &&
        (distance(puffScale,vec3(.32,.30,.05)) < .003 || distance(puffScale,vec3(.096,.090,.015)) < .001 ||
         distance(puffScale,vec3(.3904,.57,.061)) < .003 || distance(puffScale,vec3(.11712,.171,.0183)) < .001);
    if(litLantern || litWindow){
        float edge = min(min(vUV.x,1.0-vUV.x),min(vUV.y,1.0-vUV.y));
        float centerGlow = smoothstep(0.0,.25,edge);
        vec3 emission = mix(vec3(1.0,.53,.14),vec3(1.0,.91,.60),.40+.60*centerGlow);
        FragColor = vec4((litLantern ? mix(emission,vec3(1.0,.82,.46),.28) : emission*vec3(1.0,.88,.72))*mix(.62,1.18,villageNight), uAlpha);
        return;
    }
)GLSL");
        }
        GLuint replacement = compileSurface(GL_FRAGMENT_SHADER, modified.c_str());
        GLuint backup = compileSurface(GL_FRAGMENT_SHADER, original.c_str());
        if (!replacement || !backup) { if (replacement)glDeleteShader(replacement);if (backup)glDeleteShader(backup);return; }
        // Validate the replacement with the exact attached vertex shader before relinking.
        GLuint probe = glCreateProgram(); glAttachShader(probe, vertex);glAttachShader(probe, replacement);glLinkProgram(probe);
        GLint ok = 0;glGetProgramiv(probe, GL_LINK_STATUS, &ok);glDeleteProgram(probe);
        if (!ok) { glDeleteShader(replacement);glDeleteShader(backup);return; }
        // Preserve all uniforms used by the current shared scene shader across relinking.
        struct SavedUniform { const char* name; int size; GLfloat value[16]; };
        SavedUniform saved[] = { { "uModel",16,{} },{ "uView",16,{} },{ "uProjection",16,{} },{ "uColor",3,{} },{ "uLightDirection",3,{} },{ "uCameraPosition",3,{} },{ "uAmbient",1,{} },{ "uAlpha",1,{} } };
        for (auto& u : saved) { GLint loc = glGetUniformLocation(program, u.name);if (loc >= 0)glGetUniformfv(program, loc, u.value); }
        GLint previous = 0;glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
        glDetachShader(program, fragment);glAttachShader(program, replacement);glLinkProgram(program);glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok) { glDetachShader(program, replacement);glAttachShader(program, backup);glLinkProgram(program); }
        GLint linked = 0;glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked) { glUseProgram(program);for (auto& u : saved) { GLint loc = glGetUniformLocation(program, u.name);if (loc < 0)continue;if (u.size == 16)glUniformMatrix4fv(loc, 1, GL_FALSE, u.value);else if (u.size == 3)glUniform3fv(loc, 1, u.value);else glUniform1f(loc, u.value[0]); }glUseProgram(static_cast<GLuint>(previous)); }
        roundedRoofSlabs = ok && linked && enableRoundedRoofs;
        glDeleteShader(replacement);glDeleteShader(backup);
        std::cerr << (ok ? "[Wonwoo] Legacy train spheres filtered. Steam retained.\n" : "[Wonwoo] Legacy sphere filter failed; original shader restored.\n");
    }

    GLuint transitionProgram = 0, transitionVAO = 0;
    void initializeTransition() {
        const char* vs = R"GLSL(#version 330 core
out vec2 skyUV;
void main(){vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));skyUV=p;gl_Position=vec4(p*2.0-1.0,1.0,1.0);}
)GLSL";
        const char* fs = R"GLSL(#version 330 core
uniform vec4 tint;
uniform float skyPass, daylight;
in vec2 skyUV;out vec4 color;
void main(){
    if(skyPass<0.5){color=tint;return;}
    vec3 winterSky=vec3(.84,.86,.89);
    color=vec4(mix(tint.rgb,winterSky,daylight),1.0);
}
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
        const glm::vec3 daySky(.84f, .86f, .89f);
        const glm::vec3 duskSky(.29f, .31f, .37f);
        const glm::vec3 blueHour(.10f, .13f, .25f);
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
        const GLint skyPassLoc = glGetUniformLocation(transitionProgram, "skyPass");
        glUniform1f(skyPassLoc, 1.f);
        glUniform1f(glGetUniformLocation(transitionProgram, "daylight"), 1.f - glm::smoothstep(0.f, .65f, t));
        glDepthFunc(GL_EQUAL);glUniform4f(loc, sky.r, sky.g, sky.b, 1.f);glDrawArrays(GL_TRIANGLES, 0, 3);
        glUniform1f(skyPassLoc, 0.f);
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
uniform mat4 view,projection;uniform vec3 domeCenter;uniform float domeRadius;
out vec3 world;
void main(){world=domeCenter+p*domeRadius;gl_Position=projection*view*vec4(world,1.0);}
)GLSL";
        const char* fs = R"GLSL(#version 330 core
in vec3 world;out vec4 color;
uniform vec3 eye;uniform float opacity;uniform float night;uniform vec3 domeCenter;uniform int insideDome;
uniform sampler2D sceneCopy;uniform vec4 viewport;uniform mat4 view;
uniform float frost;uniform vec4 brush[32];uniform int canRefract;
float domeNoiseHash(vec3 p){return fract(sin(dot(p,vec3(127.1,311.7,74.7)))*43758.5453);}
float domeNoise(vec3 p){vec3 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);
return mix(mix(mix(domeNoiseHash(i),domeNoiseHash(i+vec3(1,0,0)),f.x),mix(domeNoiseHash(i+vec3(0,1,0)),domeNoiseHash(i+vec3(1,1,0)),f.x),f.y),mix(mix(domeNoiseHash(i+vec3(0,0,1)),domeNoiseHash(i+vec3(1,0,1)),f.x),mix(domeNoiseHash(i+vec3(0,1,1)),domeNoiseHash(i+vec3(1,1,1)),f.x),f.y),f.z);}
void main(){
 vec3 N=normalize(world-domeCenter), V=normalize(eye-world);
 if(insideDome!=0) N=-N;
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
 float crystal=domeNoise(N*76.0), branches=domeNoise(N*23.0+vec3(crystal*1.8));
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
        bool canRefract = !state.firstPerson && vp[2] > 0 && vp[3] > 0 && samples <= 1;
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
        glUniform3f(glGetUniformLocation(glassProgram, "domeCenter"), 0.f, 0.f, state.firstPerson ? Village::PlazaCenterZ : 0.f);
        glUniform1f(glGetUniformLocation(glassProgram, "domeRadius"), state.firstPerson ? 5.f / Village::ExteriorScale : 5.f);
        glUniform1i(glGetUniformLocation(glassProgram, "insideDome"), state.firstPerson ? 1 : 0);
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
layout(location=0) in vec3 p; layout(location=1) in vec3 n; layout(location=2) in vec2 uv; layout(location=3) in float trail; layout(location=4) in float snowLayer;
uniform mat4 model,view,projection; out vec3 world,N; out vec2 texUV; out float trailAmount; out float layerDepth;
void main(){vec4 w=model*vec4(p,1);world=w.xyz;N=mat3(transpose(inverse(model)))*n;texUV=uv;trailAmount=trail;layerDepth=snowLayer;gl_Position=projection*view*w;}
)GLSL";
        const char* fs = R"GLSL(#version 330 core

in vec3 world,N; in vec2 texUV; in float trailAmount; in float layerDepth; out vec4 color;
uniform int vLightCount; uniform vec4 vLightPos[128],vLightDir[128],vLightColor[128];
uniform sampler2D tex; uniform int lamp, kind; uniform float night; uniform vec3 eye; uniform float depth, roofCover, treeCover;
uniform vec2 plazaCenter; uniform float plazaRadius;
void main(){
 // All ground regions use the same accumulation thickness and visibility.
 if(kind==2 && layerDepth<.001){
  vec2 rel=(world.xz-plazaCenter)/(plazaRadius/6.18);
  bool paved=length(rel)<6.18;
  for(int i=0;i<6;i++){
   float a=6.2831853*float(i)/6.0; vec2 f=vec2(sin(a),cos(a));
   float along=dot(rel,f), across=abs(dot(rel,vec2(f.y,-f.x)));
   if(along>=6.0 && along<=8.43 && across<.65) paved=true;
  }
  if(paved)discard;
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
  float h=max(layerDepth,0.0);
  float cover=smoothstep(.005,.09,h);
  base=mix(base*vec3(.49,.62,.77),vec3(1.0),cover); snowMask=cover;
 }
 if(kind==2 && trailAmount>0.0) base=mix(base,base*vec3(.57,.68,.76),clamp(trailAmount,0.0,1.0)*.72);
 // Fine procedural micro-normal detail, scaled by the actual snow cover.
 vec3 grainP=world*59.0;
 vec3 micro=vec3(sin(grainP.x+sin(grainP.z)),cos(grainP.y+grainP.x*.7),sin(grainP.z+cos(grainP.x)));
 normal=normalize(normal+micro*.065*snowMask);
 base*=1.0-.035*snowMask*(.5+.5*sin(grainP.x)*cos(grainP.z));
 vec3 light=mix(vec3(.68,.70,.74),vec3(.17,.21,.30),night);
 light+=(mix(vec3(1.12,1.11,1.08),vec3(.17,.21,.30),night))*max(dot(normal,normalize(mix(vec3(.4,1,.3),vec3(-.65,1,.45),night))),0.0);
 for(int i=0;i<vLightCount;++i){
  vec3 d=vLightPos[i].xyz-world;float range=vLightPos[i].w, distance2=dot(d,d);if(distance2>=range*range) continue;float r=sqrt(distance2);vec3 L=d/max(r,.001);
  float cone=vLightDir[i].w<0.0?1.0:smoothstep(vLightDir[i].w,min(.99,vLightDir[i].w+.18),dot(-L,vLightDir[i].xyz));
  float q=r/max(range,.001);float fall=pow(max(0.0,1.0-q),2.0)/(1.0+12.0*q*q);float facing=max(dot(normal,L),0.0);
  light+=vLightColor[i].rgb*vLightColor[i].w*cone*fall*facing*mix(.045,1.40,night);
 }
 vec3 cell=floor(world*48.0);
 float seed=fract(sin(dot(cell,vec3(12.9898,78.233,37.719)))*43758.5453);
 vec3 V=normalize(eye-world), H=normalize(V+normalize(mix(vec3(.4,1,.3),vec3(-.65,1,.45),night)));
 vec3 crystal=normalize(normal+.45*vec3(sin(seed*91.0),cos(seed*57.0),sin(seed*123.0)));
 float glint=step(.965,seed)*pow(max(dot(crystal,H),0.0),48.0)*snowMask;
 vec3 lit=base*light+vec3(.85,.93,1.0)*glint*mix(.65,.25,night);
 color=vec4(lit/(1.0+.20*max(max(lit.r,lit.g),lit.b)),1);

 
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
            return Vertex{ { x,0,z },{ 0,1,0 },{ x + .5f,z + .5f } };
            };
        const Vertex diskCenter{ { 0,0,0 },{ 0,1,0 },{ .5f,.5f } };
        for (int i = 0;i < AngularSteps;++i)
            meshes[2].insert(meshes[2].end(), { diskCenter,groundPoint(1,i + 1),groundPoint(1,i) });
        for (int ring = 1;ring < RadialSteps;++ring) for (int i = 0;i < AngularSteps;++i) {
            const Vertex a = groundPoint(ring, i), b = groundPoint(ring, i + 1);
            const Vertex c = groundPoint(ring + 1, i + 1), d = groundPoint(ring + 1, i);
            meshes[2].insert(meshes[2].end(), { a,b,c,a,c,d });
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
uniform int vLightCount; uniform vec4 vLightPos[128],vLightDir[128],vLightColor[128];
uniform mat4 view,projection; uniform int lamp;uniform float night;out float angle; out float opacity;out float warmth;
void main(){vec4 q=view*vec4(p,1);gl_Position=projection*q;bool detached=data.x<0.0;gl_PointSize=clamp(abs(data.x)*55.2/max(1.2,-q.z),detached?4.5:2.5,detached?17.0:13.2);angle=data.y;opacity=detached?.98:.84;
 warmth=0.0;}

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
    color=vec4(vec3(.95,.98,1.0),alpha);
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
        uploadVillageLights(surfaceProgram, state);
        glUniform1f(loc("roofCover"), glm::clamp(roofSnow / VisibleRoofDepth, 0.f, 1.f));
        glUniform2f(loc("plazaCenter"), 0.0f, state.firstPerson ? Village::PlazaCenterZ : 0.0f);
        glUniform1f(loc("plazaRadius"), 6.18f * (state.firstPerson ? 1.0f : Village::ExteriorScale));
        // Snow and footprints change slowly; reuse the uploaded mesh between updates.
        static float lastGroundUpdate=-1.f;
        static bool lastGroundView=false;
        const float groundWidth = state.firstPerson ? 34.0f : 9.4f;
        if(lastGroundUpdate<0.f || state.timeSeconds<lastGroundUpdate || state.timeSeconds-lastGroundUpdate>=.1f || lastGroundView!=state.firstPerson){
        lastGroundUpdate=state.timeSeconds;lastGroundView=state.firstPerson;
        // Compute each grid point once, then share heights and normals between triangles.
        constexpr int side = GroundGrid + 1;
        const float cell = groundWidth / GroundGrid;
        std::vector<float> heights(side * side);
        std::vector<float> trailGrid(side * side), layerGrid(side * side);
        for (int z = 0; z < side; ++z) for (int x = 0; x < side; ++x) {
            const glm::vec2 point(-groundWidth * .5f + x * cell, -groundWidth * .5f + z * cell);
            const glm::vec2 canonical = state.firstPerson ? glm::vec2(point.x, point.y - Village::PlazaCenterZ) * VillageScale : point;
            const float accumulated = glm::length(canonical) <= FloorHalf && !groundBlocked(canonical.x, canonical.y)
                ? groundHeight(canonical.x, canonical.y) * (state.firstPerson ? 1.f / VillageScale : 1.f) : 0.f;
            const glm::vec2 local = canonical / VillageScale;
            float pavement = 1.f - glm::smoothstep(6.06f, 6.26f, glm::length(local));
            for (int i = 0;i < 6;++i) {
                float a = 6.2831853f * i / 6.f; glm::vec2 f(std::sin(a), std::cos(a));
                float along = glm::dot(local, f), across = std::abs(glm::dot(local, glm::vec2(f.y, -f.x)));
                float path = glm::smoothstep(5.95f, 6.12f, along) * (1.f - glm::smoothstep(8.24f, 8.43f, along)) * (1.f - glm::smoothstep(.49f, .65f, across));
                pavement = glm::max(pavement, path);
            }
            const float viewScale = state.firstPerson ? 1.f : VillageScale;
            const float baseLift = pavement * (.045f + .054f * viewScale);
            layerGrid[z * side + x] = accumulated * viewScale;
            heights[z * side + x] = Harim::snowIndentation(point, snowDepth) - accumulated - baseLift;
            trailGrid[z * side + x] = Harim::snowTrailAmount(point);
        }
        auto sampleGrid = [&](const std::vector<float>& values, glm::vec2 uv) {
            const float fx = glm::clamp(uv.x * GroundGrid, 0.f, float(GroundGrid));
            const float fz = glm::clamp(uv.y * GroundGrid, 0.f, float(GroundGrid));
            const int x0 = static_cast<int>(fx), z0 = static_cast<int>(fz);
            const int x1 = glm::min(x0 + 1, GroundGrid), z1 = glm::min(z0 + 1, GroundGrid);
            return glm::mix(glm::mix(values[z0 * side + x0], values[z0 * side + x1], fx - x0),
                glm::mix(values[z1 * side + x0], values[z1 * side + x1], fx - x0), fz - z0);
            };
        std::vector<float> trailVertices(groundVertices.size()), layerVertices(groundVertices.size());
        for (auto& vertex : groundVertices) {
            const int x = glm::clamp(int(vertex.uv.x * GroundGrid + .5f), 0, GroundGrid);
            const int z = glm::clamp(int(vertex.uv.y * GroundGrid + .5f), 0, GroundGrid);
            const int xl = glm::max(0, x - 1), xr = glm::min(GroundGrid, x + 1);
            const int zl = glm::max(0, z - 1), zr = glm::min(GroundGrid, z + 1);
            const float dx = (heights[z * side + xr] - heights[z * side + xl]) / ((xr - xl) * cell);
            const float dz = (heights[zr * side + x] - heights[zl * side + x]) / ((zr - zl) * cell);
            vertex.position.y = -sampleGrid(heights, vertex.uv);
            vertex.normal = glm::normalize(glm::vec3(dx, 1.0f, dz));
        }
        for (size_t i = 0; i < groundVertices.size(); ++i) {
            const int x = glm::clamp(int(groundVertices[i].uv.x * GroundGrid + .5f), 0, GroundGrid);
            const int z = glm::clamp(int(groundVertices[i].uv.y * GroundGrid + .5f), 0, GroundGrid);
            trailVertices[i] = sampleGrid(trailGrid, groundVertices[i].uv);
            layerVertices[i] = sampleGrid(layerGrid, groundVertices[i].uv);
        }
        GLint oldBuffer = 0; glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &oldBuffer);
        glBindBuffer(GL_ARRAY_BUFFER, surfaceVBO[2]);
        glBufferSubData(GL_ARRAY_BUFFER, 0, groundVertices.size() * sizeof(Vertex), groundVertices.data());
        glBindBuffer(GL_ARRAY_BUFFER, trailVBO);
        glBufferData(GL_ARRAY_BUFFER, 2 * trailVertices.size() * sizeof(float), nullptr, GL_DYNAMIC_DRAW);
        glBufferSubData(GL_ARRAY_BUFFER, 0, trailVertices.size() * sizeof(float), trailVertices.data());
        glBufferSubData(GL_ARRAY_BUFFER, trailVertices.size() * sizeof(float), layerVertices.size() * sizeof(float), layerVertices.data());
        GLint previousGroundVAO = 0; glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previousGroundVAO);
        glBindVertexArray(surfaceVAO[2]);
        glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, 0, reinterpret_cast<void*>(trailVertices.size() * sizeof(float)));
        glEnableVertexAttribArray(4);
        glBindVertexArray(static_cast<GLuint>(previousGroundVAO));
        glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(oldBuffer));
        }

        const glm::vec3 positions[3] = { { -.8f,.55f,0 },{ -.8f,1.45f,0 },{ 0,-.045f,0 } };
        const glm::vec3 scales[3] = { { 1.7f,1.1f,1.45f },{ 1.35f,.85f,1.3f },{ groundWidth,1,groundWidth } };
        for (int k = 0;k < 3;++k) {
            if (k < 2) continue;
            glm::mat4 m = glm::scale(glm::translate(glm::mat4(1), positions[k]), scales[k]);glUniformMatrix4fv(loc("model"), 1, GL_FALSE, glm::value_ptr(m));glUniform1i(loc("kind"), k);glBindTexture(GL_TEXTURE_2D, surfaceTex[k]);glBindVertexArray(surfaceVAO[k]);glDrawArrays(GL_TRIANGLES, 0, surfaceCount[k]);
        }
        glPolygonOffset(factor, units);if (!offset)glDisable(GL_POLYGON_OFFSET_FILL);glBindTexture(GL_TEXTURE_2D, tex);glActiveTexture(active);glBindVertexArray(vao);glUseProgram(prog);
    }


    GLuint decorProgram = 0, decorVAO = 0, decorVBO = 0;
    GLuint signVAO = 0, signVBO = 0;
    GLuint capVAO[2] = {}, capVBO[2] = {};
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
        }else if(sprite==2){
            float ang=atan(p.y,p.x);
            float edge=.78+.12*sin(ang*3.0+alpha*17.0)+.08*cos(ang*5.0-alpha*23.0);
            float cloud=exp(-3.4*r*r/(edge*edge))*(1.0-smoothstep(.65,1.0,r));
            float wisps=.78+.14*sin(p.x*9.0+p.y*7.0+alpha*31.0)+.08*cos(p.y*15.0-p.x*6.0);
            a*=cloud*wisps; c*=.94+.06*(1.0-smoothstep(-.6,.8,p.y));
        }else a*=exp(-5.5*r*r)*(1.0-smoothstep(.65,1.0,r));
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
        glGenVertexArrays(1, &signVAO);glGenBuffers(1, &signVBO);glBindVertexArray(signVAO);glBindBuffer(GL_ARRAY_BUFFER, signVBO);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, position)));glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, normal)));glEnableVertexAttribArray(1);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, uv)));glEnableVertexAttribArray(2);
        glGenVertexArrays(2,capVAO);glGenBuffers(2,capVBO);
        for(int i=0;i<2;++i){
            glBindVertexArray(capVAO[i]);glBindBuffer(GL_ARRAY_BUFFER,capVBO[i]);
            glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<void*>(offsetof(Vertex,position)));glEnableVertexAttribArray(0);
            glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<void*>(offsetof(Vertex,normal)));glEnableVertexAttribArray(1);
            glVertexAttribPointer(2,2,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<void*>(offsetof(Vertex,uv)));glEnableVertexAttribArray(2);
        }
        glBindVertexArray(va);glBindBuffer(GL_ARRAY_BUFFER, bu);
    }
    void renderDecor(const RenderContext& ctx, const SceneState& state) {
        if (!decorProgram || !ctx.view || !ctx.projection)return;
        std::vector<Vertex> solid, translucent, sky, smoke, glow, bulbCore;
        static std::vector<Vertex> capSolid, capTranslucent;
        static float lastCapUpdate=-1.f;
        static bool lastCapView=false;
        const bool rebuildCaps=lastCapUpdate<0.f || state.timeSeconds<lastCapUpdate ||
            state.timeSeconds-lastCapUpdate>=.16f || lastCapView!=state.firstPerson;
        auto add = [](std::vector<Vertex>& out, glm::vec3 p, glm::vec3 c, float a, float size = 1.f) {out.push_back(Vertex{ p,c,glm::vec2(size,a) });};
        // Snow caps follow the actual cone/box meshes in current main.cpp.
        const float worldScale = state.firstPerson ? 1.f / VillageScale : 1.f;
        std::vector<Vertex>* solidTarget=&capSolid;
        auto emit = [&](glm::vec3 p, glm::vec3 c) {add(*solidTarget, snowToViewWorld(p, state.firstPerson), c, 1.f);};
        if(rebuildCaps){
        lastCapUpdate=state.timeSeconds;lastCapView=state.firstPerson;
        capSolid.clear();capTranslucent.clear();
        for (std::size_t i = 0;i < villageSurfaces.size();++i) {
            const auto& o = villageSurfaces[i];float h = surfaceSnow[i];if (!o.active || (h < .012f && !hasPermanentRoofSnow(o)))continue;
            const glm::vec3 white = glm::mix(glm::vec3(.99f, 1.f, 1.f), glm::vec3(.46f, .55f, .70f), nightBlend);
            auto world = [&](glm::vec3 p) {float c = std::cos(o.yaw), q = std::sin(o.yaw);return o.center + glm::vec3(c * p.x + q * p.z, p.y, -q * p.x + c * p.z);};
            if (o.roundedRoof) {
                // Smooth closed cap: polar rings avoid square corners and vertical snow walls.
                constexpr int S = 48, R = 12;
                struct CapVertex { glm::vec3 p, color; };
                CapVertex points[S + 1][R + 1];
                const float base = roundedRoofBase(o) - o.center.y;
                for (int j = 0;j <= S;++j)for (int k = 0;k <= R;++k) {
                    const float a = 6.2831853f * float(j % S) / S, r = float(k) / R;
                    const auto p = roundedRoofXZ(o, i, h, a, r);
                    const float lift = roundedRoofLift(o, i, h, a, r);
                    // The last ring sinks a hair into the solid roof to avoid a floating edge.
                    const float y = base + lift + (k == R ? -.0015f : .0010f);
                    const float edge = glm::smoothstep(.68f, 1.f, r);
                    const float shade = 1.f - edge * (.085f + .055f * (.5f + .5f * std::sin(a - .6f)))
                        + .012f * r * std::sin(a * 5.f + r * 4.f);
                    points[j][k] = { world({ p.x,y,p.y }),white * shade };
                }
                auto vertex = [&](int j, int k) {const auto& p = points[j][k];emit(p.p, p.color);};
                for (int j = 0;j < S;++j) {
                    vertex(j, 0);vertex(j + 1, 1);vertex(j, 1);
                    for (int k = 1;k < R;++k) {
                        vertex(j, k);vertex(j + 1, k);vertex(j + 1, k + 1);
                        vertex(j, k);vertex(j + 1, k + 1);vertex(j, k + 1);
                    }
                }
            }
            else if (o.group == 0 || o.group == 3) {
                const float width = o.scale.x * .5f * glm::clamp(h, 0.f, 1.f);
                const float length = o.scale.z * .495f;
                const float thick = glm::min(.045f, o.scale.y * .13f) * h;
                constexpr int N = 8;
                auto point = [&](float side, int u, int v, bool bottom) {
                    float t = float(u) / N, z = length * (2.f * v / N - 1.f), x = side * width * t;
                    float base = o.scale.y * (.5f - 2.f * std::abs(x) / o.scale.x);
                    float lift = bottom ? -.001f : .001f + thick * (.20f + .80f * (1.f - t * t)) * (.91f + .09f * std::cos(z * 21.f + float(i)));
                    return world({ x,base + lift,z });
                    };
                for (float side : {-1.f, 1.f})for (int u = 0;u < N;++u)for (int v = 0;v < N;++v) {
                    auto a = point(side, u, v, false), b = point(side, u, v + 1, false), c = point(side, u + 1, v + 1, false), d = point(side, u + 1, v, false);
                    for (auto p : { a,b,c,a,c,d })emit(p, white);
                    auto skirt = [&](glm::vec3 p, glm::vec3 q, glm::vec3 r, glm::vec3 t) {for (auto v : { p,q,t,p,t,r })emit(v, white * .94f);};
                    if (u == N - 1)skirt(d, c, point(side, u + 1, v, true), point(side, u + 1, v + 1, true));
                    if (v == 0)skirt(a, d, point(side, u, v, true), point(side, u + 1, v, true));
                    if (v == N - 1)skirt(b, c, point(side, u, v + 1, true), point(side, u + 1, v + 1, true));
                }
            }
            else if (o.cone) {
                const bool centerTree = o.group == 1 && i >= 6 && i < 13;
                const int segments = centerTree ? 48 : 24;
                constexpr int rings = 5;
                // Geometry::makeCone has radius 1 before model scaling.
                // Snow sits on the exposed outer boughs, rather than hidden tips.
                auto point = [&](int j, int k, bool bottom) {
                    const float a = 6.2831853f * j / segments;
                    const float u = float(k) / rings;
                    const float wave = .035f * std::sin(a * 5.f + float(i)) + .018f * std::cos(a * 9.f);
                    const float outer = glm::clamp(.985f + wave * .35f, .965f, .999f);
                    // Different bough sectors whiten at different times, then merge.
                    const float threshold = .035f + .25f * (.5f + .5f * std::sin(a * 4.f + float(i) * 1.73f))
                        + .11f * (.5f + .5f * std::cos(a * 7.f - float(i)));
                    const float local = glm::smoothstep(threshold, threshold + .38f, h);
                    const float coverage = o.group == 1 ? local * h : glm::smoothstep(.02f, .65f, h);
                    const float inner = outer * (1.f - (o.group == 1 ? .72f : 1.f) * coverage);
                    const float r = glm::mix(inner, outer, u);
                    float rx = std::cos(a) * r, rz = std::sin(a) * r, base = o.scale.y * (.5f - r);
                    if (o.foliage) {
                        const float ring = glm::clamp((1.f - r) * FoliageRings, 0.f, float(FoliageRings));
                        const int k0 = int(ring), k1 = glm::min(k0 + 1, FoliageRings);
                        const int foliageSegment=j*FoliageSegments/segments;
                        const auto p = glm::mix(foliageVertex(foliageSegment, k0), foliageVertex(foliageSegment, k1), ring - k0);
                        rx = p.x;rz = p.z;base = o.scale.y * p.y;
                        // The interpolated foliage mesh already places the cap on the bough.
                    }
                    const float thick = glm::min(o.scale.x * (centerTree ? .32f : .22f), centerTree ? .095f : .052f) * h;
                    const float mound = .22f + .78f * std::sin(3.1415926f * u);
                    const float lift = bottom ? -.002f * coverage : coverage * (.0025f + thick * mound * (.9f + .1f * std::cos(a * 7.f + u * 4.f)));
                    return world({ o.scale.x * rx,base + lift,o.scale.z * rz });
                    };
                std::vector<glm::vec3> capPoints((segments + 1) * (rings + 1));
                for (int j = 0;j <= segments;++j) for (int k = 0;k <= rings;++k)
                    capPoints[j * (rings + 1) + k] = point(j, k, false);
                auto cached = [&](int j, int k) {return capPoints[j * (rings + 1) + k];};
                for (int j = 0;j < segments;++j) {
                    const glm::vec3 col = white * (.94f + .06f * std::sin(j * .131f + 1.f));
                    for (int k = 0;k < rings;++k) {
                        auto a = cached(j, k), b = cached(j + 1, k), c = cached(j + 1, k + 1), d = cached(j, k + 1);
                        for (auto p : { a,b,c,a,c,d })emit(p, col);
                    }
                    for (int k : {0, rings}) {
                        auto a = cached(j, k), b = cached(j + 1, k), c = point(j + 1, k, true), d = point(j, k, true);
                        for (auto p : { a,b,c,a,c,d })emit(p, col * .94f);
                    }
                }
            }
            else {
                const float x = o.scale.x * .49f * h, z = o.scale.z * .49f * h;
                const float base = o.scale.y * .5f + .0008f;
                const float thick = glm::min(.025f, glm::min(o.scale.x, o.scale.z) * .18f) * h;
                constexpr int N = 8;
                auto point = [&](int u, int v) {
                    float a = 2.f * u / N - 1.f, b = 2.f * v / N - 1.f;
                    float edge = glm::max(0.f, (1.f - a * a) * (1.f - b * b));
                    float y = base + thick * (.18f + .82f * edge) * (.90f + .10f * std::cos(a * 9.f + b * 7.f + float(i)));
                    return world({ x * a,y,z * b });
                    };
                for (int u = 0;u < N;++u)for (int v = 0;v < N;++v) {
                    auto a = point(u, v), b = point(u, v + 1), c = point(u + 1, v + 1), d = point(u + 1, v);
                    for (auto p : { a,b,c,a,c,d })emit(p, white);
                    auto skirt = [&](glm::vec3 p, glm::vec3 q) {glm::vec3 r = p, t = q;r.y = t.y = o.center.y + base;for (auto v : { p,q,t,p,t,r,q,p,r,q,r,t })emit(v, white * .94f);};
                    if (u == 0)skirt(a, b);if (u == N - 1)skirt(c, d);if (v == 0)skirt(d, a);if (v == N - 1)skirt(b, c);
                }
            }
        }
        // Small icicles follow the six actual cabin eaves instead of the old single house.
        for (std::size_t i = 0;i < villageSurfaces.size();++i) {
            const auto& o = villageSurfaces[i];if (o.group != 0 || surfaceSnow[i] < .55f)continue;
            for (int j = 0;j < 9;++j) {
                float c = std::cos(o.yaw), q = std::sin(o.yaw);
                float x = (j % 2 ? -.49f : .49f) * o.scale.x, z = (float(j / 2) / 4.f - .5f) * o.scale.z;
                glm::vec3 root = o.center + glm::vec3(c * x + q * z, -o.scale.y * .45f, -q * x + c * z);
                float len = (surfaceSnow[i] - .55f) * (.065f + .045f * std::sin(j * 7.1f));
                glm::vec3 col = glm::mix(glm::vec3(.78f, .91f, .98f), glm::vec3(.43f, .58f, .76f), nightBlend);
                for (int k = 0;k < 6;++k) {
                    float b = k * 6.2831853f / 6.f, d = (k + 1) * 6.2831853f / 6.f;
                    for (auto p : { root + glm::vec3(.008f * std::cos(b),0,.008f * std::sin(b)),root + glm::vec3(.008f * std::cos(d),0,.008f * std::sin(d)),root - glm::vec3(0,len,0) })add(capTranslucent, snowToViewWorld(p, state.firstPerson), col, .72f);
                }
            }
        }
        }
        solidTarget=&solid;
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
        // Solid five-point stars: a faceted double-sided mesh, not a round sprite.
        auto starMesh = [&](glm::vec3 center, float radius, float yaw) {
            const glm::vec3 horizontal(std::cos(yaw), 0.f, -std::sin(yaw));
            const glm::vec3 normal(std::sin(yaw), 0.f, std::cos(yaw));
            const glm::vec3 vertical(0.f, 1.f, 0.f);
            auto push = [&](glm::vec3 p, glm::vec3 col) {emit(villageToSnow(p), col);};
            glm::vec3 points[10];
            for (int j = 0;j < 10;++j) { float a = 1.5707963f + j * 3.1415926f / 5.f;float r = radius * (j % 2 ? .46f : 1.f);points[j] = center + horizontal * (std::cos(a) * r) + vertical * (std::sin(a) * r); }
            const float light = state.houseLight ? glm::mix(.85f, 1.f, nightBlend) : glm::mix(.75f, .38f, nightBlend);
            for (float side : {-1.f, 1.f})for (int j = 0;j < 10;++j) {
                glm::vec3 c = glm::vec3(1.f, .64f + .19f * float(j % 2), .16f + .10f * float(j % 2)) * light;
                push(center + normal * (side * radius * .18f), c);push(points[j], c);push(points[(j + 1) % 10], c);
            }
            };
        const glm::vec3 topper(0.f, state.firstPerson ? 6.55f : 6.55f * 1.35f, Village::PlazaCenterZ);
        const float topperRadius = state.firstPerson ? .43f : .43f * 1.2f;
        starMesh(topper, topperRadius, 0.f);starMesh(topper, topperRadius, 1.5707963f);
        // Emissive fixtures and door panels, at the current village positions.
        auto fixture = [&](glm::vec3 p, glm::vec3 color, float alpha, float size) {add(glow, snowToViewWorld(villageToSnow(p), state.firstPerson), color, alpha, size * VillageScale * worldScale);};
        if (state.houseLight) {
            float strength = glm::mix(.055f, 1.f, nightBlend);
            auto lights = villageLights(state);
            for (std::size_t i = 0;i < lights.size();++i) {
                if ((i >= 2 && i < 8) || i >= 24)continue; // doors and windows use their own emissive surfaces
                auto& l = lights[i];float size = i < 2 ? 155.f : (i == 23 ? 185.f : (i > 23 ? 70.f : 170.f));
                add(glow, glm::vec3(l.posRadius), glm::vec3(l.colorPower), (i >= 8 && i < 23 ? .64f : .48f) * strength, size * .76f * VillageScale * worldScale);
            }
            for (int i = 0;i < 6;++i) {
                float a = 6.2831853f * i / 6.f;glm::vec3 inward(-std::sin(a), 0, -std::cos(a)), right(-std::cos(a), 0, std::sin(a));
                glm::vec3 center(std::sin(a) * Village::HomeRadius, .22f, Village::PlazaCenterZ + std::cos(a) * Village::HomeRadius);center += inward * .751f;
                glm::vec3 p0 = center - right * .145f - glm::vec3(0, .21f, 0), p1 = center + right * .145f - glm::vec3(0, .21f, 0), p2 = center + right * .145f + glm::vec3(0, .24f, 0), p3 = center - right * .145f + glm::vec3(0, .24f, 0);
                for (auto p : { p0,p1,p2,p0,p2,p3 })add(translucent, snowToViewWorld(villageToSnow(p), state.firstPerson), { 1.f,.66f,.25f }, .75f * strength);
            }
            // Small warm halos just in front of the glass, leaving mullions visible.
            for (int i = 0;i < 6;++i) {
                float a = 6.2831853f * i / 6.f;
                glm::vec3 inward(-std::sin(a), 0, -std::cos(a)), right(-std::cos(a), 0, std::sin(a));
                glm::vec3 center(std::sin(a) * Village::HomeRadius, 1.33f, Village::PlazaCenterZ + std::cos(a) * Village::HomeRadius);
                for (float side : {-.6222f, .6222f}) fixture(center + inward * .91f + right * side, { 1.f,.64f,.25f }, .32f * strength, 105.f);
            }
            const glm::vec3 stringColors[] = { { 1.f,.74f,.29f },{ .95f,.23f,.19f },{ .92f,.84f,.56f },{ .28f,.65f,.38f } };
            for (int side = 0;side < 6;++side) {
                const float a = 6.2831853f * side / 6.f, b = 6.2831853f * (side + 1) / 6.f;
                const glm::vec2 start(std::sin(a) * 8.05f, Village::PlazaCenterZ + std::cos(a) * 8.05f);
                const glm::vec2 end(std::sin(b) * 8.05f, Village::PlazaCenterZ + std::cos(b) * 8.05f);
                for (int i = 0;i <= 12;++i) {
                    float t = float(i) / 12.f;glm::vec2 p = glm::mix(start, end, t);
                    const glm::vec3 bulb(p.x, 2.65f - .38f * std::sin(3.1415926f * t), p.y);
                    const glm::vec3 hue = stringColors[(i + side) % 4];
                    fixture(bulb, hue, .98f * strength, 94.f);
                    add(bulbCore, snowToViewWorld(villageToSnow(bulb), state.firstPerson), glm::mix(hue, glm::vec3(1.f, .95f, .82f), .36f), .92f * strength, 27.f * VillageScale * worldScale);
                }
            }
            for (int i = 0;i < 36;++i) { float t = float(i) / 35.f, a = t * 12.f * 3.1415926f, r = 2.05f * (1.f - .68f * t);glm::vec3 c = i % 3 == 0 ? glm::vec3(1.f, .82f, .38f) : i % 3 == 1 ? glm::vec3(.35f, .78f, 1.f) : glm::vec3(1.f, .42f, .28f);fixture({ std::cos(a) * r,.62f + t * 5.9f,Village::PlazaCenterZ + std::sin(a) * r }, c, strength * (.53f + .12f * std::sin(state.timeSeconds * 1.2f + i)), 82.f); }
        }
        // Locomotive exhaust: puffs originate at the moving stack at emission time,
        // then remain in world space and trail behind the engine as they expand.
        for (int i = 0;i < 80;++i) {
            float age = std::fmod(state.timeSeconds + float(i) * (3.91f / 80.f), 3.91f);
            float born = state.timeSeconds - age;if (born < 0.f)continue;
            float angle = born * Village::TrainAngularSpeed;
            float beat = .72f + .28f * std::cos(born * 13.f);
            glm::vec3 p(std::sin(angle) * Village::TrainRadius + .45f * std::cos(angle), 1.34f, Village::PlazaCenterZ + std::cos(angle) * Village::TrainRadius - .45f * std::sin(angle));
            glm::vec3 breeze = ambientWind(born);
            p += glm::vec3(breeze.x * age * .85f + std::sin(i * 2.399f) * age * .075f,
                .43f * age + .18f * (1.f - std::exp(-age * 4.f)), breeze.z * age * .85f + std::cos(i * 2.399f) * age * .075f);
            float fade = (1.f - glm::smoothstep(1.9f, 3.91f, age)) * glm::smoothstep(0.f, .10f, age);
            glm::vec3 col = glm::mix(glm::vec3(.55f, .57f, .59f), glm::vec3(.83f, .85f, .87f), glm::smoothstep(0.f, 2.f, age));col *= 1.f - .32f * nightBlend;
            float size = (160.f + age * 220.f) * beat * VillageScale * worldScale;
            add(smoke, snowToViewWorld(villageToSnow(p), state.firstPerson), col, .48f * fade * beat, size);
        }
        // Six independent cabin chimney plumes. Same transparent smoke shader as train.
        for (int cabin = 0;cabin < 6;++cabin) {
            const float a = 6.2831853f * cabin / 6.f, yaw = a + 3.1415926f;
            const float c = std::cos(yaw), sn = std::sin(yaw);
            const float chimneyX = -.58f * 1.22f, chimneyZ = -.32f * 1.22f;
            const glm::vec3 stack(std::sin(a) * Village::HomeRadius + c * chimneyX + sn * chimneyZ,
                1.95f * 1.9f, Village::PlazaCenterZ + std::cos(a) * Village::HomeRadius - sn * chimneyX + c * chimneyZ);
            for (int j = 0;j < 36;++j) {
                const float age = std::fmod(state.timeSeconds + float(j) * 4.8f / 36.f + cabin * .73f, 4.8f);
                const float born = state.timeSeconds - age;if (born < 0.f)continue;
                const float phase = j * 2.399963f + cabin * 1.71f;
                const glm::vec3 wind = ambientWind(born);
                glm::vec3 p = stack + glm::vec3(wind.x * age * .80f + std::sin(phase) * age * .045f,
                    age * .36f + .09f * (1.f - std::exp(-age * 5.f)), wind.z * age * .80f + std::cos(phase) * age * .045f);
                const float fade = glm::smoothstep(0.f, .16f, age) * (1.f - glm::smoothstep(2.4f, 4.8f, age));
                glm::vec3 col = glm::mix(glm::vec3(.58f, .60f, .63f), glm::vec3(.83f, .85f, .87f), glm::smoothstep(0.f, 2.f, age));
                col *= 1.f - .32f * nightBlend;
                const float size = (105.f + age * 135.f) * VillageScale * worldScale;
                add(smoke, snowToViewWorld(villageToSnow(p), state.firstPerson), col, .36f * fade, size);
            }
        }
        std::sort(smoke.begin(), smoke.end(), [&](const Vertex& a, const Vertex& b) {return glm::length(a.position - ctx.cameraPosition) > glm::length(b.position - ctx.cameraPosition);});
        GLint prog, vao, vbo, sr, dr, sa, da, er, ea; GLboolean write;
        glGetIntegerv(GL_CURRENT_PROGRAM, &prog);glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &vbo);glGetBooleanv(GL_DEPTH_WRITEMASK, &write);
        glGetIntegerv(GL_BLEND_SRC_RGB, &sr);glGetIntegerv(GL_BLEND_DST_RGB, &dr);glGetIntegerv(GL_BLEND_SRC_ALPHA, &sa);glGetIntegerv(GL_BLEND_DST_ALPHA, &da);glGetIntegerv(GL_BLEND_EQUATION_RGB, &er);glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &ea);
        GLboolean blend = glIsEnabled(GL_BLEND), cull = glIsEnabled(GL_CULL_FACE), point = glIsEnabled(GL_PROGRAM_POINT_SIZE);
        glUseProgram(decorProgram);glBindVertexArray(decorVAO);glBindBuffer(GL_ARRAY_BUFFER, decorVBO);glDisable(GL_CULL_FACE);glEnable(GL_PROGRAM_POINT_SIZE);
        glUniformMatrix4fv(glGetUniformLocation(decorProgram, "view"), 1, GL_FALSE, glm::value_ptr(*ctx.view));glUniformMatrix4fv(glGetUniformLocation(decorProgram, "projection"), 1, GL_FALSE, glm::value_ptr(*ctx.projection));
        auto draw = [&](const std::vector<Vertex>& v, GLenum mode, int sprite) {if (v.empty())return;glUniform1i(glGetUniformLocation(decorProgram, "sprite"), sprite);glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(Vertex), v.data(), GL_DYNAMIC_DRAW);glDrawArrays(mode, 0, static_cast<GLsizei>(v.size()));};
        auto drawCaps = [&](int index,const std::vector<Vertex>& v){
            if(v.empty())return;
            glUniform1i(glGetUniformLocation(decorProgram,"sprite"),0);
            glBindVertexArray(capVAO[index]);glBindBuffer(GL_ARRAY_BUFFER,capVBO[index]);
            if(rebuildCaps)glBufferData(GL_ARRAY_BUFFER,v.size()*sizeof(Vertex),v.data(),GL_DYNAMIC_DRAW);
            glDrawArrays(GL_TRIANGLES,0,static_cast<GLsizei>(v.size()));
            glBindVertexArray(decorVAO);glBindBuffer(GL_ARRAY_BUFFER,decorVBO);
        };
        glDisable(GL_BLEND);glDepthMask(GL_TRUE);drawCaps(0,capSolid);draw(solid, GL_TRIANGLES, 0);
        glEnable(GL_BLEND);glBlendEquation(GL_FUNC_ADD);glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);glDepthMask(GL_FALSE);draw(sky, GL_POINTS, 3);drawCaps(1,capTranslucent);draw(translucent, GL_TRIANGLES, 0);draw(smoke, GL_POINTS, 2);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);draw(glow, GL_POINTS, 1);draw(bulbCore, GL_POINTS, 1);
        glDepthMask(write);glBlendFuncSeparate(sr, dr, sa, da);glBlendEquationSeparate(er, ea);if (!blend)glDisable(GL_BLEND);if (cull)glEnable(GL_CULL_FACE);if (!point)glDisable(GL_PROGRAM_POINT_SIZE);glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER, vbo);glUseProgram(prog);
    }

    // World-space wooden village sign, with fixed geometry and depth testing.
    void renderVillageSign(const RenderContext& ctx, const SceneState& state) {
        if (!decorProgram || !ctx.view || !ctx.projection) return;
        static std::vector<Vertex> mesh;
        static int cachedNight=-1;
        static bool cachedView=false;
        const int nightStep=static_cast<int>(nightBlend*32.f+.5f);
        const bool rebuild=mesh.empty() || cachedNight!=nightStep || cachedView!=state.firstPerson;
        if(rebuild){
        mesh.clear();cachedNight=nightStep;cachedView=state.firstPerson;
        const glm::vec3 origin(1.48f, 0.f, Village::PlazaCenterZ + 2.65f);
        const glm::vec3 right(1.f, 0.f, 0.f), up(0.f, 1.f, 0.f), front(0.f, 0.f, 1.f);
        auto point = [&](float x, float y, float z) {return snowToViewWorld(villageToSnow(origin + right * (x * .72f) + up * (y * .68f) + front * z), state.firstPerson);};
        auto quad = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 color) {
            auto v = [&](glm::vec3 p) {return Vertex{ p,color,glm::vec2(1.f,1.f) };};
            mesh.insert(mesh.end(), { v(a),v(b),v(c),v(a),v(c),v(d) });
            };
        auto block = [&](float x, float y, float w, float h, float z, float depth, glm::vec3 color) {
            float l = x, r = x + w, t = y + h, b = y, f = z + depth * .5f, k = z - depth * .5f;
            auto p = point;
            quad(p(l, b, f), p(r, b, f), p(r, t, f), p(l, t, f), color);
            quad(p(r, b, k), p(l, b, k), p(l, t, k), p(r, t, k), color * .83f);
            quad(p(l, b, k), p(l, b, f), p(l, t, f), p(l, t, k), color * .73f);
            quad(p(r, b, f), p(r, b, k), p(r, t, k), p(r, t, f), color * .73f);
            quad(p(l, t, f), p(r, t, f), p(r, t, k), p(l, t, k), color * 1.13f);
            quad(p(l, b, k), p(r, b, k), p(r, b, f), p(l, b, f), color * .65f);
            };
        const float light = glm::mix(1.f, .53f, nightBlend);
        const glm::vec3 wood = glm::vec3(.32f, .18f, .095f) * light, frame = glm::vec3(.53f, .32f, .15f) * light;
        for (float x : {-.91f, .79f})block(x, 0.f, .12f, 2.18f, 0.f, .16f, wood);
        block(-1.04f, .84f, 2.08f, 1.56f, 0.f, .13f, frame);
        block(-.98f, .90f, 1.96f, 1.44f, .075f, .035f, wood);
        block(-.98f, .90f, 1.96f, 1.44f, -.075f, .035f, wood);
        // A narrow snowy cap, physically attached to the top edge.
        block(-1.05f, 2.40f, 2.10f, .035f, 0.f, .17f, glm::vec3(.92f, .96f, 1.f) * glm::mix(1.f, .65f, nightBlend));
        // Pre-rasterized restrained serif italic lettering; no font files or libraries at runtime.
        struct InkRun { unsigned short x, y, w, a; };
        static const InkRun inkRuns[] = {
            { 37,21,6,3 },{ 51,21,4,3 },{ 62,21,3,3 },{ 74,21,6,3 },{ 86,21,4,3 },{ 96,21,4,3 },{ 106,21,3,3 },{ 111,21,5,3 },
            { 123,21,5,3 },{ 136,21,5,3 },{ 149,21,4,3 },{ 160,21,3,3 },{ 172,21,4,3 },{ 185,21,3,3 },{ 191,21,3,3 },{ 198,21,13,3 },
            { 213,21,4,3 },{ 223,21,4,3 },{ 233,21,3,3 },{ 413,21,6,3 },{ 427,21,4,3 },{ 438,21,3,3 },{ 450,21,6,3 },{ 462,21,4,3 },
            { 472,21,4,3 },{ 482,21,3,3 },{ 499,21,6,3 },{ 513,21,3,3 },{ 533,21,6,3 },{ 547,21,11,3 },{ 565,21,13,3 },{ 35,22,10,3 },
            { 51,22,4,3 },{ 62,22,3,3 },{ 72,22,10,3 },{ 86,22,4,3 },{ 96,22,4,3 },{ 106,22,3,3 },{ 111,22,5,3 },{ 123,22,5,3 },
            { 136,22,6,3 },{ 149,22,4,3 },{ 160,22,3,3 },{ 173,22,3,3 },{ 184,22,4,3 },{ 191,22,3,3 },{ 198,22,13,3 },{ 213,22,4,3 },
            { 223,22,4,3 },{ 233,22,3,3 },{ 411,22,10,3 },{ 427,22,4,3 },{ 438,22,3,3 },{ 448,22,10,3 },{ 462,22,4,3 },{ 472,22,4,3 },
            { 482,22,3,3 },{ 497,22,10,3 },{ 513,22,3,3 },{ 531,22,10,3 },{ 547,22,13,3 },{ 565,22,13,3 },{ 34,23,12,3 },{ 51,23,5,3 },
            { 62,23,3,3 },{ 70,23,13,3 },{ 87,23,3,3 },{ 95,23,6,3 },{ 105,23,4,3 },{ 111,23,6,3 },{ 122,23,6,3 },{ 135,23,7,3 },
            { 149,23,5,3 },{ 160,23,3,3 },{ 173,23,4,3 },{ 184,23,4,3 },{ 191,23,3,3 },{ 198,23,13,3 },{ 214,23,3,3 },{ 222,23,6,3 },
            { 232,23,4,3 },{ 410,23,12,3 },{ 427,23,5,3 },{ 438,23,3,3 },{ 446,23,13,3 },{ 463,23,3,3 },{ 471,23,6,3 },{ 481,23,4,3 },
            { 496,23,12,3 },{ 513,23,3,3 },{ 529,23,13,3 },{ 547,23,14,3 },{ 565,23,13,3 },{ 34,24,4,3 },{ 42,24,4,3 },{ 51,24,6,3 },
            { 62,24,3,3 },{ 70,24,4,3 },{ 79,24,5,3 },{ 87,24,3,3 },{ 95,24,6,3 },{ 105,24,4,3 },{ 111,24,6,3 },{ 122,24,6,3 },
            { 135,24,7,3 },{ 149,24,6,3 },{ 160,24,3,3 },{ 173,24,4,3 },{ 184,24,3,3 },{ 191,24,3,3 },{ 198,24,3,3 },{ 214,24,3,3 },
            { 222,24,6,3 },{ 232,24,4,3 },{ 410,24,4,3 },{ 418,24,4,3 },{ 427,24,6,3 },{ 438,24,3,3 },{ 446,24,4,3 },{ 455,24,5,3 },
            { 463,24,3,3 },{ 471,24,6,3 },{ 481,24,4,3 },{ 495,24,5,3 },{ 504,24,5,3 },{ 513,24,3,3 },{ 529,24,4,3 },{ 538,24,5,3 },
            { 547,24,3,3 },{ 557,24,4,3 },{ 565,24,3,3 },{ 34,25,3,3 },{ 43,25,4,3 },{ 51,25,6,3 },{ 62,25,3,3 },{ 69,25,4,3 },
            { 80,25,4,3 },{ 87,25,4,3 },{ 95,25,6,3 },{ 105,25,3,3 },{ 111,25,6,3 },{ 122,25,6,3 },{ 135,25,3,3 },{ 139,25,4,3 },
            { 149,25,6,3 },{ 160,25,3,3 },{ 174,25,3,3 },{ 183,25,4,3 },{ 191,25,3,3 },{ 198,25,3,3 },{ 214,25,4,3 },{ 222,25,6,3 },
            { 232,25,3,3 },{ 410,25,3,3 },{ 419,25,4,3 },{ 427,25,6,3 },{ 438,25,3,3 },{ 445,25,4,3 },{ 456,25,4,3 },{ 463,25,4,3 },
            { 471,25,6,3 },{ 481,25,3,3 },{ 494,25,4,3 },{ 505,25,4,3 },{ 513,25,3,3 },{ 528,25,4,3 },{ 539,25,4,3 },{ 547,25,3,3 },
            { 558,25,3,3 },{ 565,25,3,3 },{ 34,26,4,3 },{ 51,26,7,3 },{ 62,26,3,3 },{ 69,26,3,3 },{ 81,26,4,3 },{ 87,26,4,3 },
            { 94,26,3,3 },{ 98,26,3,3 },{ 105,26,3,3 },{ 111,26,3,3 },{ 115,26,2,3 },{ 121,26,3,3 },{ 125,26,3,3 },{ 134,26,4,3 },
            { 140,26,3,3 },{ 149,26,7,3 },{ 160,26,3,3 },{ 174,26,4,3 },{ 183,26,3,3 },{ 191,26,3,3 },{ 198,26,3,3 },{ 214,26,4,3 },
            { 221,26,3,3 },{ 225,26,3,3 },{ 232,26,3,3 },{ 410,26,4,3 },{ 427,26,7,3 },{ 438,26,3,3 },{ 445,26,3,3 },{ 457,26,4,3 },
            { 463,26,4,3 },{ 470,26,3,3 },{ 474,26,3,3 },{ 481,26,3,3 },{ 494,26,3,3 },{ 506,26,2,3 },{ 513,26,3,3 },{ 528,26,3,3 },
            { 540,26,4,3 },{ 547,26,3,3 },{ 558,26,3,3 },{ 565,26,3,3 },{ 34,27,6,3 },{ 51,27,7,3 },{ 62,27,3,3 },{ 68,27,4,3 },
            { 81,27,4,3 },{ 88,27,3,3 },{ 94,27,3,3 },{ 98,27,4,3 },{ 105,27,3,3 },{ 111,27,3,3 },{ 115,27,3,3 },{ 121,27,3,3 },
            { 125,27,3,3 },{ 134,27,3,3 },{ 140,27,3,3 },{ 149,27,7,3 },{ 160,27,3,3 },{ 174,27,4,3 },{ 183,27,3,3 },{ 191,27,3,3 },
            { 198,27,3,3 },{ 215,27,3,3 },{ 221,27,3,3 },{ 225,27,4,3 },{ 232,27,3,3 },{ 410,27,6,3 },{ 427,27,7,3 },{ 438,27,3,3 },
            { 444,27,4,3 },{ 457,27,4,3 },{ 464,27,3,3 },{ 470,27,3,3 },{ 474,27,4,3 },{ 481,27,3,3 },{ 493,27,4,3 },{ 513,27,3,3 },
            { 527,27,4,3 },{ 540,27,4,3 },{ 547,27,3,3 },{ 557,27,4,3 },{ 565,27,3,3 },{ 35,28,8,3 },{ 51,28,3,3 },{ 55,28,4,3 },
            { 62,28,3,3 },{ 68,28,4,3 },{ 82,28,3,3 },{ 88,28,3,3 },{ 94,28,3,3 },{ 99,28,3,3 },{ 104,28,4,3 },{ 111,28,3,3 },
            { 116,28,2,3 },{ 121,28,2,3 },{ 125,28,3,3 },{ 134,28,3,3 },{ 140,28,4,3 },{ 149,28,3,3 },{ 153,28,4,3 },{ 160,28,3,3 },
            { 175,28,3,3 },{ 182,28,4,3 },{ 191,28,3,3 },{ 198,28,12,3 },{ 215,28,3,3 },{ 221,28,3,3 },{ 226,28,3,3 },{ 231,28,4,3 },
            { 411,28,8,3 },{ 427,28,3,3 },{ 431,28,4,3 },{ 438,28,3,3 },{ 444,28,4,3 },{ 458,28,3,3 },{ 464,28,3,3 },{ 470,28,3,3 },
            { 475,28,3,3 },{ 480,28,4,3 },{ 493,28,4,3 },{ 513,28,3,3 },{ 527,28,4,3 },{ 541,28,3,3 },{ 547,28,13,3 },{ 565,28,12,3 },
            { 36,29,9,3 },{ 51,29,3,3 },{ 56,29,4,3 },{ 62,29,3,3 },{ 68,29,4,3 },{ 82,29,3,3 },{ 88,29,3,3 },{ 94,29,3,3 },
            { 99,29,3,3 },{ 104,29,3,3 },{ 111,29,3,3 },{ 116,29,2,3 },{ 121,29,2,3 },{ 125,29,3,3 },{ 133,29,4,3 },{ 141,29,3,3 },
            { 149,29,3,3 },{ 154,29,4,3 },{ 160,29,3,3 },{ 175,29,4,3 },{ 182,29,3,3 },{ 191,29,3,3 },{ 198,29,12,3 },{ 215,29,3,3 },
            { 221,29,3,3 },{ 226,29,3,3 },{ 231,29,3,3 },{ 412,29,9,3 },{ 427,29,3,3 },{ 432,29,4,3 },{ 438,29,3,3 },{ 444,29,4,3 },
            { 458,29,3,3 },{ 464,29,3,3 },{ 470,29,3,3 },{ 475,29,3,3 },{ 480,29,3,3 },{ 493,29,4,3 },{ 502,29,8,3 },{ 513,29,3,3 },
            { 527,29,4,3 },{ 541,29,3,3 },{ 547,29,12,3 },{ 565,29,12,3 },{ 37,30,9,3 },{ 51,30,3,3 },{ 56,30,4,3 },{ 62,30,3,3 },
            { 68,30,4,3 },{ 82,30,3,3 },{ 88,30,4,3 },{ 93,30,3,3 },{ 99,30,3,3 },{ 104,30,3,3 },{ 111,30,3,3 },{ 116,30,3,3 },
            { 120,30,3,3 },{ 125,30,3,3 },{ 133,30,3,3 },{ 141,30,3,3 },{ 149,30,3,3 },{ 154,30,4,3 },{ 160,30,3,3 },{ 175,30,4,3 },
            { 182,30,3,3 },{ 191,30,3,3 },{ 198,30,12,3 },{ 215,30,4,3 },{ 220,30,3,3 },{ 226,30,3,3 },{ 231,30,3,3 },{ 413,30,9,3 },
            { 427,30,3,3 },{ 432,30,4,3 },{ 438,30,3,3 },{ 444,30,4,3 },{ 458,30,3,3 },{ 464,30,4,3 },{ 469,30,3,3 },{ 475,30,3,3 },
            { 480,30,3,3 },{ 493,30,4,3 },{ 502,30,8,3 },{ 513,30,3,3 },{ 527,30,4,3 },{ 541,30,3,3 },{ 547,30,14,3 },{ 565,30,12,3 },
            { 41,31,6,3 },{ 51,31,3,3 },{ 57,31,4,3 },{ 62,31,3,3 },{ 68,31,4,3 },{ 82,31,3,3 },{ 89,31,3,3 },{ 93,31,3,3 },
            { 99,31,4,3 },{ 104,31,3,3 },{ 111,31,3,3 },{ 116,31,3,3 },{ 120,31,3,3 },{ 125,31,3,3 },{ 133,31,3,3 },{ 141,31,4,3 },
            { 149,31,3,3 },{ 155,31,4,3 },{ 160,31,3,3 },{ 176,31,3,3 },{ 181,31,4,3 },{ 191,31,3,3 },{ 198,31,3,3 },{ 216,31,3,3 },
            { 220,31,3,3 },{ 226,31,4,3 },{ 231,31,3,3 },{ 417,31,6,3 },{ 427,31,3,3 },{ 433,31,4,3 },{ 438,31,3,3 },{ 444,31,4,3 },
            { 458,31,3,3 },{ 465,31,3,3 },{ 469,31,3,3 },{ 475,31,4,3 },{ 480,31,3,3 },{ 493,31,4,3 },{ 502,31,8,3 },{ 513,31,3,3 },
            { 527,31,4,3 },{ 541,31,3,3 },{ 547,31,3,3 },{ 557,31,4,3 },{ 565,31,3,3 },{ 43,32,4,3 },{ 51,32,3,3 },{ 58,32,7,3 },
            { 68,32,4,3 },{ 81,32,4,3 },{ 89,32,3,3 },{ 93,32,3,3 },{ 100,32,3,3 },{ 104,32,3,3 },{ 111,32,3,3 },{ 117,32,2,3 },
            { 120,32,2,3 },{ 125,32,3,3 },{ 132,32,13,3 },{ 149,32,3,3 },{ 156,32,7,3 },{ 176,32,4,3 },{ 181,32,3,3 },{ 191,32,3,3 },
            { 198,32,3,3 },{ 216,32,3,3 },{ 220,32,3,3 },{ 227,32,3,3 },{ 231,32,3,3 },{ 419,32,4,3 },{ 427,32,3,3 },{ 434,32,7,3 },
            { 444,32,4,3 },{ 457,32,4,3 },{ 465,32,3,3 },{ 469,32,3,3 },{ 476,32,3,3 },{ 480,32,3,3 },{ 494,32,3,3 },{ 506,32,4,3 },
            { 513,32,3,3 },{ 527,32,4,3 },{ 540,32,4,3 },{ 547,32,3,3 },{ 558,32,4,3 },{ 565,32,3,3 },{ 33,33,3,3 },{ 44,33,3,3 },
            { 51,33,3,3 },{ 58,33,7,3 },{ 69,33,4,3 },{ 81,33,4,3 },{ 89,33,6,3 },{ 100,33,7,3 },{ 111,33,3,3 },{ 117,33,5,3 },
            { 125,33,3,3 },{ 132,33,14,3 },{ 149,33,3,3 },{ 156,33,7,3 },{ 176,33,8,3 },{ 191,33,3,3 },{ 198,33,3,3 },{ 216,33,6,3 },
            { 227,33,7,3 },{ 409,33,3,3 },{ 420,33,3,3 },{ 427,33,3,3 },{ 434,33,7,3 },{ 445,33,4,3 },{ 457,33,4,3 },{ 465,33,6,3 },
            { 476,33,7,3 },{ 494,33,4,3 },{ 506,33,4,3 },{ 513,33,3,3 },{ 528,33,4,3 },{ 540,33,4,3 },{ 547,33,3,3 },{ 558,33,4,3 },
            { 565,33,3,3 },{ 33,34,4,3 },{ 44,34,3,3 },{ 51,34,3,3 },{ 59,34,6,3 },{ 69,34,4,3 },{ 80,34,4,3 },{ 89,34,6,3 },
            { 100,34,6,3 },{ 111,34,3,3 },{ 117,34,5,3 },{ 125,34,3,3 },{ 132,34,14,3 },{ 149,34,3,3 },{ 157,34,6,3 },{ 177,34,7,3 },
            { 191,34,3,3 },{ 198,34,3,3 },{ 216,34,6,3 },{ 227,34,6,3 },{ 409,34,4,3 },{ 420,34,3,3 },{ 427,34,3,3 },{ 435,34,6,3 },
            { 445,34,4,3 },{ 456,34,4,3 },{ 465,34,6,3 },{ 476,34,6,3 },{ 494,34,4,3 },{ 506,34,4,3 },{ 513,34,3,3 },{ 528,34,4,3 },
            { 539,34,4,3 },{ 547,34,3,3 },{ 558,34,4,3 },{ 565,34,3,3 },{ 34,35,4,3 },{ 43,35,4,3 },{ 51,35,3,3 },{ 59,35,6,3 },
            { 70,35,4,3 },{ 79,35,5,3 },{ 89,35,6,3 },{ 101,35,5,3 },{ 111,35,3,3 },{ 117,35,5,3 },{ 125,35,3,3 },{ 131,35,4,3 },
            { 143,35,3,3 },{ 149,35,3,3 },{ 157,35,6,3 },{ 177,35,6,3 },{ 191,35,3,3 },{ 198,35,3,3 },{ 216,35,6,3 },{ 228,35,5,3 },
            { 410,35,4,3 },{ 419,35,4,3 },{ 427,35,3,3 },{ 435,35,6,3 },{ 446,35,4,3 },{ 455,35,5,3 },{ 465,35,6,3 },{ 477,35,5,3 },
            { 495,35,5,3 },{ 505,35,5,3 },{ 513,35,3,3 },{ 529,35,4,3 },{ 538,35,5,3 },{ 547,35,3,3 },{ 557,35,5,3 },{ 565,35,3,3 },
            { 34,36,12,3 },{ 51,36,3,3 },{ 60,36,5,3 },{ 70,36,13,3 },{ 90,36,5,3 },{ 101,36,5,3 },{ 111,36,3,3 },{ 117,36,4,3 },
            { 125,36,3,3 },{ 131,36,3,3 },{ 143,36,4,3 },{ 149,36,3,3 },{ 158,36,5,3 },{ 178,36,5,3 },{ 191,36,3,3 },{ 198,36,13,3 },
            { 217,36,5,3 },{ 228,36,5,3 },{ 410,36,12,3 },{ 427,36,3,3 },{ 436,36,5,3 },{ 446,36,13,3 },{ 466,36,5,3 },{ 477,36,5,3 },
            { 496,36,13,3 },{ 513,36,12,3 },{ 529,36,13,3 },{ 547,36,14,3 },{ 565,36,13,3 },{ 35,37,11,3 },{ 51,37,3,3 },{ 61,37,4,3 },
            { 72,37,10,3 },{ 90,37,4,3 },{ 101,37,5,3 },{ 111,37,3,3 },{ 118,37,3,3 },{ 125,37,3,3 },{ 131,37,3,3 },{ 143,37,4,3 },
            { 149,37,3,3 },{ 159,37,4,3 },{ 178,37,4,3 },{ 191,37,3,3 },{ 198,37,13,3 },{ 217,37,4,3 },{ 228,37,5,3 },{ 411,37,11,3 },
            { 427,37,3,3 },{ 437,37,4,3 },{ 448,37,10,3 },{ 466,37,4,3 },{ 477,37,5,3 },{ 497,37,11,3 },{ 513,37,12,3 },{ 531,37,10,3 },
            { 547,37,13,3 },{ 565,37,13,3 },{ 37,38,7,3 },{ 51,38,3,3 },{ 61,38,4,3 },{ 74,38,6,3 },{ 90,38,4,3 },{ 101,38,4,3 },
            { 111,38,3,3 },{ 118,38,3,3 },{ 125,38,3,3 },{ 130,38,4,3 },{ 144,38,3,3 },{ 149,38,3,3 },{ 159,38,4,3 },{ 178,38,4,3 },
            { 191,38,3,3 },{ 198,38,13,3 },{ 217,38,4,3 },{ 228,38,4,3 },{ 413,38,7,3 },{ 427,38,3,3 },{ 437,38,4,3 },{ 450,38,6,3 },
            { 466,38,4,3 },{ 477,38,4,3 },{ 499,38,6,3 },{ 513,38,12,3 },{ 533,38,6,3 },{ 547,38,12,3 },{ 565,38,13,3 },{ 33,65,1,3 },
            { 42,65,2,3 },{ 52,65,1,3 },{ 61,65,3,3 },{ 75,65,5,3 },{ 87,65,9,3 },{ 116,65,2,3 },{ 129,65,2,3 },{ 408,65,3,3 },
            { 421,65,2,3 },{ 441,65,5,3 },{ 454,65,2,3 },{ 533,65,2,3 },{ 33,66,2,3 },{ 41,66,4,3 },{ 51,66,2,3 },{ 61,66,3,3 },
            { 73,66,9,3 },{ 87,66,11,3 },{ 116,66,3,3 },{ 128,66,3,3 },{ 409,66,2,3 },{ 421,66,2,3 },{ 439,66,9,3 },{ 454,66,2,3 },
            { 533,66,2,3 },{ 33,67,2,3 },{ 41,67,4,3 },{ 51,67,2,3 },{ 61,67,3,3 },{ 72,67,3,3 },{ 80,67,3,3 },{ 87,67,2,3 },
            { 96,67,3,3 },{ 116,67,4,3 },{ 127,67,4,3 },{ 409,67,2,3 },{ 420,67,2,3 },{ 438,67,3,3 },{ 446,67,3,3 },{ 454,67,2,3 },
            { 33,68,2,3 },{ 41,68,4,3 },{ 51,68,2,3 },{ 60,68,2,3 },{ 63,68,2,3 },{ 72,68,2,3 },{ 81,68,2,3 },{ 87,68,2,3 },
            { 97,68,3,3 },{ 116,68,4,3 },{ 127,68,4,3 },{ 409,68,3,3 },{ 420,68,2,3 },{ 437,68,3,3 },{ 447,68,3,3 },{ 454,68,2,3 },
            { 34,69,1,3 },{ 41,69,1,3 },{ 44,69,2,3 },{ 51,69,1,3 },{ 60,69,2,3 },{ 63,69,2,3 },{ 72,69,2,3 },{ 82,69,2,3 },
            { 87,69,2,3 },{ 98,69,2,3 },{ 116,69,2,3 },{ 119,69,1,3 },{ 127,69,1,3 },{ 129,69,2,3 },{ 137,69,5,3 },{ 147,69,1,3 },
            { 155,69,2,3 },{ 161,69,5,3 },{ 410,69,2,3 },{ 420,69,2,3 },{ 437,69,2,3 },{ 448,69,2,3 },{ 454,69,2,3 },{ 457,69,4,3 },
            { 468,69,5,3 },{ 479,69,1,3 },{ 482,69,4,3 },{ 493,69,3,3 },{ 498,69,2,3 },{ 505,69,5,3 },{ 521,69,1,3 },{ 529,69,2,3 },
            { 533,69,2,3 },{ 540,69,5,3 },{ 549,69,2,3 },{ 556,69,2,3 },{ 563,69,2,3 },{ 34,70,2,3 },{ 40,70,2,3 },{ 44,70,2,3 },
            { 50,70,2,3 },{ 59,70,2,3 },{ 64,70,2,3 },{ 72,70,2,3 },{ 87,70,2,3 },{ 98,70,2,3 },{ 116,70,2,3 },{ 119,70,2,3 },
            { 126,70,2,3 },{ 129,70,2,3 },{ 136,70,7,3 },{ 147,70,2,3 },{ 155,70,2,3 },{ 160,70,7,3 },{ 410,70,2,3 },{ 419,70,2,3 },
            { 436,70,2,3 },{ 454,70,8,3 },{ 466,70,8,3 },{ 479,70,8,3 },{ 491,70,9,3 },{ 504,70,7,3 },{ 521,70,2,3 },{ 529,70,2,3 },
            { 533,70,2,3 },{ 539,70,7,3 },{ 550,70,1,3 },{ 556,70,3,3 },{ 563,70,2,3 },{ 34,71,2,3 },{ 40,71,2,3 },{ 44,71,2,3 },
            { 50,71,2,3 },{ 59,71,2,3 },{ 64,71,2,3 },{ 72,71,3,3 },{ 87,71,2,3 },{ 99,71,1,3 },{ 116,71,2,3 },{ 119,71,2,3 },
            { 126,71,2,3 },{ 129,71,2,3 },{ 135,71,3,3 },{ 141,71,3,3 },{ 147,71,2,3 },{ 154,71,2,3 },{ 159,71,2,3 },{ 165,71,3,3 },
            { 411,71,2,3 },{ 419,71,2,3 },{ 436,71,2,3 },{ 454,71,3,3 },{ 460,71,3,3 },{ 466,71,2,3 },{ 473,71,2,3 },{ 479,71,3,3 },
            { 485,71,3,3 },{ 491,71,2,3 },{ 497,71,3,3 },{ 503,71,2,3 },{ 509,71,3,3 },{ 521,71,2,3 },{ 528,71,2,3 },{ 533,71,2,3 },
            { 538,71,2,3 },{ 544,71,3,3 },{ 550,71,2,3 },{ 556,71,3,3 },{ 563,71,2,3 },{ 34,72,2,3 },{ 40,72,2,3 },{ 45,72,1,3 },
            { 50,72,2,3 },{ 59,72,1,3 },{ 64,72,2,3 },{ 73,72,6,3 },{ 87,72,2,3 },{ 99,72,1,3 },{ 116,72,2,3 },{ 120,72,1,3 },
            { 126,72,1,3 },{ 129,72,2,3 },{ 134,72,3,3 },{ 142,72,2,3 },{ 148,72,1,3 },{ 154,72,2,3 },{ 159,72,2,3 },{ 166,72,2,3 },
            { 411,72,2,3 },{ 419,72,1,3 },{ 436,72,2,3 },{ 454,72,2,3 },{ 461,72,2,3 },{ 465,72,2,3 },{ 473,72,2,3 },{ 479,72,2,3 },
            { 486,72,2,3 },{ 490,72,2,3 },{ 498,72,2,3 },{ 503,72,2,3 },{ 510,72,2,3 },{ 522,72,1,3 },{ 528,72,2,3 },{ 533,72,2,3 },
            { 538,72,2,3 },{ 545,72,2,3 },{ 550,72,2,3 },{ 555,72,4,3 },{ 562,72,2,3 },{ 35,73,1,3 },{ 40,73,1,3 },{ 45,73,2,3 },
            { 50,73,1,3 },{ 58,73,2,3 },{ 65,73,2,3 },{ 75,73,7,3 },{ 87,73,2,3 },{ 99,73,1,3 },{ 116,73,2,3 },{ 120,73,2,3 },
            { 125,73,2,3 },{ 129,73,2,3 },{ 134,73,2,3 },{ 143,73,2,3 },{ 148,73,2,3 },{ 154,73,2,3 },{ 158,73,2,3 },{ 167,73,2,3 },
            { 411,73,2,3 },{ 418,73,2,3 },{ 436,73,2,3 },{ 454,73,2,3 },{ 461,73,2,3 },{ 472,73,3,3 },{ 479,73,2,3 },{ 486,73,2,3 },
            { 490,73,2,3 },{ 498,73,2,3 },{ 502,73,2,3 },{ 511,73,2,3 },{ 522,73,2,3 },{ 528,73,2,3 },{ 533,73,2,3 },{ 537,73,2,3 },
            { 546,73,2,3 },{ 550,73,2,3 },{ 555,73,2,3 },{ 558,73,1,3 },{ 562,73,2,3 },{ 35,74,2,3 },{ 39,74,2,3 },{ 45,74,2,3 },
            { 49,74,2,3 },{ 58,74,2,3 },{ 65,74,2,3 },{ 79,74,4,3 },{ 87,74,2,3 },{ 99,74,1,3 },{ 116,74,2,3 },{ 120,74,2,3 },
            { 125,74,2,3 },{ 129,74,2,3 },{ 134,74,2,3 },{ 143,74,2,3 },{ 148,74,2,3 },{ 153,74,2,3 },{ 158,74,11,3 },{ 412,74,2,3 },
            { 418,74,2,3 },{ 436,74,2,3 },{ 454,74,2,3 },{ 461,74,2,3 },{ 467,74,8,3 },{ 479,74,2,3 },{ 486,74,2,3 },{ 490,74,2,3 },
            { 498,74,2,3 },{ 502,74,11,3 },{ 522,74,2,3 },{ 527,74,2,3 },{ 533,74,2,3 },{ 537,74,11,3 },{ 551,74,1,3 },{ 555,74,2,3 },
            { 558,74,2,3 },{ 562,74,2,3 },{ 35,75,2,3 },{ 39,75,2,3 },{ 45,75,2,3 },{ 49,75,2,3 },{ 58,75,10,3 },{ 81,75,3,3 },
            { 87,75,2,3 },{ 98,75,2,3 },{ 116,75,2,3 },{ 120,75,2,3 },{ 125,75,1,3 },{ 129,75,2,3 },{ 134,75,2,3 },{ 143,75,2,3 },
            { 149,75,1,3 },{ 153,75,2,3 },{ 158,75,11,3 },{ 412,75,2,3 },{ 417,75,2,3 },{ 436,75,2,3 },{ 454,75,2,3 },{ 461,75,2,3 },
            { 466,75,5,3 },{ 473,75,2,3 },{ 479,75,2,3 },{ 486,75,2,3 },{ 490,75,2,3 },{ 498,75,2,3 },{ 502,75,11,3 },{ 523,75,1,3 },
            { 527,75,2,3 },{ 533,75,2,3 },{ 537,75,11,3 },{ 551,75,2,3 },{ 555,75,1,3 },{ 558,75,2,3 },{ 562,75,1,3 },{ 36,76,1,3 },
            { 39,76,1,3 },{ 46,76,1,3 },{ 49,76,1,3 },{ 57,76,11,3 },{ 71,76,2,3 },{ 82,76,2,3 },{ 87,76,2,3 },{ 98,76,2,3 },
            { 116,76,2,3 },{ 121,76,2,3 },{ 124,76,2,3 },{ 129,76,2,3 },{ 134,76,2,3 },{ 143,76,2,3 },{ 149,76,2,3 },{ 153,76,2,3 },
            { 158,76,2,3 },{ 412,76,2,3 },{ 417,76,2,3 },{ 437,76,1,3 },{ 448,76,2,3 },{ 454,76,2,3 },{ 461,76,2,3 },{ 465,76,3,3 },
            { 473,76,2,3 },{ 479,76,2,3 },{ 486,76,2,3 },{ 490,76,2,3 },{ 498,76,2,3 },{ 502,76,2,3 },{ 523,76,2,3 },{ 527,76,2,3 },
            { 533,76,2,3 },{ 537,76,2,3 },{ 551,76,2,3 },{ 555,76,1,3 },{ 558,76,2,3 },{ 561,76,2,3 },{ 36,77,1,3 },{ 39,77,1,3 },
            { 46,77,2,3 },{ 49,77,1,3 },{ 57,77,2,3 },{ 66,77,2,3 },{ 71,77,2,3 },{ 82,77,2,3 },{ 87,77,2,3 },{ 98,77,2,3 },
            { 116,77,2,3 },{ 121,77,2,3 },{ 124,77,2,3 },{ 129,77,2,3 },{ 134,77,2,3 },{ 143,77,2,3 },{ 149,77,2,3 },{ 152,77,2,3 },
            { 158,77,2,3 },{ 413,77,2,3 },{ 417,77,2,3 },{ 437,77,2,3 },{ 448,77,2,3 },{ 454,77,2,3 },{ 461,77,2,3 },{ 465,77,2,3 },
            { 473,77,2,3 },{ 479,77,2,3 },{ 486,77,2,3 },{ 490,77,2,3 },{ 498,77,2,3 },{ 502,77,2,3 },{ 523,77,2,3 },{ 526,77,2,3 },
            { 533,77,2,3 },{ 537,77,2,3 },{ 551,77,2,3 },{ 554,77,2,3 },{ 559,77,1,3 },{ 561,77,2,3 },{ 36,78,4,3 },{ 46,78,4,3 },
            { 56,78,2,3 },{ 66,78,3,3 },{ 72,78,2,3 },{ 82,78,2,3 },{ 87,78,2,3 },{ 97,78,2,3 },{ 116,78,2,3 },{ 121,78,4,3 },
            { 129,78,2,3 },{ 134,78,3,3 },{ 142,78,2,3 },{ 150,78,1,3 },{ 152,78,2,3 },{ 159,78,2,3 },{ 167,78,2,3 },{ 413,78,2,3 },
            { 416,78,2,3 },{ 437,78,3,3 },{ 447,78,3,3 },{ 454,78,2,3 },{ 461,78,2,3 },{ 465,78,2,3 },{ 473,78,2,3 },{ 479,78,2,3 },
            { 486,78,2,3 },{ 490,78,2,3 },{ 498,78,2,3 },{ 503,78,2,3 },{ 511,78,2,3 },{ 524,78,1,3 },{ 526,78,2,3 },{ 533,78,2,3 },
            { 538,78,2,3 },{ 546,78,2,3 },{ 552,78,1,3 },{ 554,78,2,3 },{ 559,78,4,3 },{ 36,79,4,3 },{ 46,79,4,3 },{ 56,79,2,3 },
            { 67,79,2,3 },{ 72,79,3,3 },{ 81,79,2,3 },{ 87,79,2,3 },{ 96,79,3,3 },{ 116,79,2,3 },{ 122,79,3,3 },{ 129,79,2,3 },
            { 135,79,3,3 },{ 141,79,3,3 },{ 150,79,4,3 },{ 159,79,3,3 },{ 166,79,2,3 },{ 414,79,1,3 },{ 416,79,2,3 },{ 438,79,3,3 },
            { 446,79,3,3 },{ 454,79,2,3 },{ 461,79,2,3 },{ 465,79,3,3 },{ 472,79,3,3 },{ 479,79,2,3 },{ 486,79,2,3 },{ 491,79,2,3 },
            { 497,79,3,3 },{ 503,79,3,3 },{ 510,79,2,3 },{ 524,79,4,3 },{ 533,79,2,3 },{ 538,79,3,3 },{ 545,79,2,3 },{ 552,79,3,3 },
            { 559,79,3,3 },{ 37,80,2,3 },{ 47,80,2,3 },{ 56,80,2,3 },{ 67,80,2,3 },{ 73,80,9,3 },{ 87,80,11,3 },{ 116,80,2,3 },
            { 122,80,3,3 },{ 129,80,2,3 },{ 136,80,7,3 },{ 150,80,3,3 },{ 160,80,7,3 },{ 414,80,3,3 },{ 439,80,9,3 },{ 454,80,2,3 },
            { 461,80,2,3 },{ 466,80,9,3 },{ 479,80,2,3 },{ 486,80,2,3 },{ 491,80,9,3 },{ 504,80,7,3 },{ 524,80,3,3 },{ 533,80,2,3 },
            { 539,80,7,3 },{ 552,80,3,3 },{ 559,80,3,3 },{ 37,81,2,3 },{ 47,81,2,3 },{ 55,81,2,3 },{ 68,81,2,3 },{ 75,81,6,3 },
            { 87,81,9,3 },{ 116,81,2,3 },{ 122,81,2,3 },{ 129,81,2,3 },{ 137,81,5,3 },{ 151,81,2,3 },{ 161,81,5,3 },{ 414,81,3,3 },
            { 441,81,5,3 },{ 454,81,2,3 },{ 461,81,2,3 },{ 467,81,4,3 },{ 474,81,2,3 },{ 479,81,2,3 },{ 486,81,2,3 },{ 493,81,3,3 },
            { 498,81,2,3 },{ 505,81,5,3 },{ 525,81,2,3 },{ 533,81,2,3 },{ 540,81,5,3 },{ 553,81,2,3 },{ 559,81,3,3 },{ 498,82,2,3 },
            { 490,83,2,3 },{ 498,83,2,3 },{ 490,84,3,3 },{ 497,84,2,3 },{ 491,85,8,3 },{ 492,86,5,3 },{ 34,112,2,3 },{ 47,112,2,3 },
            { 115,112,2,3 },{ 154,112,2,3 },{ 410,112,9,3 },{ 472,112,10,3 },{ 503,112,1,3 },{ 522,112,1,3 },{ 557,112,2,3 },{ 34,113,3,3 },
            { 46,113,3,3 },{ 115,113,2,3 },{ 154,113,2,3 },{ 410,113,11,3 },{ 472,113,12,3 },{ 502,113,2,3 },{ 521,113,2,3 },{ 557,113,2,3 },
            { 34,114,4,3 },{ 45,114,4,3 },{ 115,114,2,3 },{ 154,114,2,3 },{ 410,114,2,3 },{ 419,114,3,3 },{ 472,114,2,3 },{ 482,114,2,3 },
            { 502,114,2,3 },{ 521,114,2,3 },{ 34,115,4,3 },{ 45,115,4,3 },{ 115,115,2,3 },{ 154,115,2,3 },{ 410,115,2,3 },{ 420,115,3,3 },
            { 472,115,2,3 },{ 483,115,2,3 },{ 502,115,2,3 },{ 521,115,2,3 },{ 34,116,2,3 },{ 37,116,1,3 },{ 45,116,1,3 },{ 47,116,2,3 },
            { 55,116,5,3 },{ 66,116,2,3 },{ 73,116,2,3 },{ 79,116,5,3 },{ 92,116,5,3 },{ 115,116,2,3 },{ 130,116,5,3 },{ 143,116,5,3 },
            { 154,116,2,3 },{ 160,116,3,3 },{ 410,116,2,3 },{ 421,116,2,3 },{ 427,116,1,3 },{ 430,116,2,3 },{ 437,116,5,3 },{ 450,116,3,3 },
            { 455,116,2,3 },{ 472,116,2,3 },{ 483,116,2,3 },{ 491,116,5,3 },{ 500,116,6,3 },{ 510,116,5,3 },{ 519,116,6,3 },{ 529,116,5,3 },
            { 545,116,1,3 },{ 553,116,2,3 },{ 557,116,2,3 },{ 564,116,5,3 },{ 573,116,2,3 },{ 580,116,2,3 },{ 587,116,2,3 },{ 34,117,2,3 },
            { 37,117,2,3 },{ 44,117,2,3 },{ 47,117,2,3 },{ 54,117,7,3 },{ 66,117,2,3 },{ 73,117,2,3 },{ 78,117,7,3 },{ 91,117,7,3 },
            { 115,117,2,3 },{ 129,117,7,3 },{ 142,117,7,3 },{ 154,117,2,3 },{ 159,117,3,3 },{ 410,117,2,3 },{ 421,117,2,3 },{ 427,117,5,3 },
            { 435,117,8,3 },{ 448,117,9,3 },{ 472,117,2,3 },{ 482,117,3,3 },{ 490,117,7,3 },{ 500,117,6,3 },{ 508,117,8,3 },{ 519,117,6,3 },
            { 528,117,7,3 },{ 545,117,2,3 },{ 553,117,2,3 },{ 557,117,2,3 },{ 563,117,7,3 },{ 574,117,1,3 },{ 580,117,3,3 },{ 587,117,2,3 },
            { 34,118,2,3 },{ 37,118,2,3 },{ 44,118,2,3 },{ 47,118,2,3 },{ 53,118,3,3 },{ 59,118,3,3 },{ 66,118,2,3 },{ 73,118,2,3 },
            { 77,118,2,3 },{ 83,118,3,3 },{ 90,118,2,3 },{ 96,118,3,3 },{ 115,118,2,3 },{ 128,118,3,3 },{ 134,118,3,3 },{ 141,118,3,3 },
            { 147,118,3,3 },{ 154,118,2,3 },{ 158,118,3,3 },{ 410,118,2,3 },{ 422,118,1,3 },{ 427,118,3,3 },{ 435,118,2,3 },{ 442,118,2,3 },
            { 448,118,2,3 },{ 454,118,3,3 },{ 472,118,2,3 },{ 482,118,2,3 },{ 489,118,3,3 },{ 495,118,3,3 },{ 502,118,2,3 },{ 508,118,2,3 },
            { 515,118,2,3 },{ 521,118,2,3 },{ 527,118,2,3 },{ 533,118,3,3 },{ 545,118,2,3 },{ 552,118,2,3 },{ 557,118,2,3 },{ 562,118,2,3 },
            { 568,118,3,3 },{ 574,118,2,3 },{ 580,118,3,3 },{ 587,118,2,3 },{ 34,119,2,3 },{ 38,119,1,3 },{ 44,119,1,3 },{ 47,119,2,3 },
            { 52,119,3,3 },{ 60,119,2,3 },{ 66,119,2,3 },{ 73,119,2,3 },{ 77,119,2,3 },{ 90,119,2,3 },{ 97,119,2,3 },{ 115,119,2,3 },
            { 127,119,3,3 },{ 135,119,2,3 },{ 140,119,3,3 },{ 148,119,2,3 },{ 154,119,2,3 },{ 157,119,3,3 },{ 410,119,2,3 },{ 422,119,1,3 },
            { 427,119,2,3 },{ 434,119,2,3 },{ 442,119,2,3 },{ 447,119,2,3 },{ 455,119,2,3 },{ 472,119,12,3 },{ 488,119,3,3 },{ 496,119,2,3 },
            { 502,119,2,3 },{ 507,119,2,3 },{ 515,119,2,3 },{ 521,119,2,3 },{ 527,119,2,3 },{ 534,119,2,3 },{ 546,119,1,3 },{ 552,119,2,3 },
            { 557,119,2,3 },{ 562,119,2,3 },{ 569,119,2,3 },{ 574,119,2,3 },{ 579,119,4,3 },{ 586,119,2,3 },{ 34,120,2,3 },{ 38,120,2,3 },
            { 43,120,2,3 },{ 47,120,2,3 },{ 52,120,2,3 },{ 61,120,2,3 },{ 66,120,2,3 },{ 73,120,2,3 },{ 77,120,3,3 },{ 89,120,2,3 },
            { 98,120,2,3 },{ 115,120,2,3 },{ 127,120,2,3 },{ 136,120,2,3 },{ 140,120,2,3 },{ 149,120,2,3 },{ 154,120,5,3 },{ 410,120,2,3 },
            { 422,120,1,3 },{ 427,120,2,3 },{ 441,120,3,3 },{ 447,120,2,3 },{ 455,120,2,3 },{ 472,120,10,3 },{ 488,120,2,3 },{ 497,120,2,3 },
            { 502,120,2,3 },{ 514,120,3,3 },{ 521,120,2,3 },{ 526,120,2,3 },{ 535,120,2,3 },{ 546,120,2,3 },{ 552,120,2,3 },{ 557,120,2,3 },
            { 561,120,2,3 },{ 570,120,2,3 },{ 574,120,2,3 },{ 579,120,2,3 },{ 582,120,1,3 },{ 586,120,2,3 },{ 34,121,2,3 },{ 38,121,2,3 },
            { 43,121,2,3 },{ 47,121,2,3 },{ 52,121,2,3 },{ 61,121,2,3 },{ 66,121,2,3 },{ 73,121,2,3 },{ 78,121,5,3 },{ 89,121,11,3 },
            { 115,121,2,3 },{ 127,121,2,3 },{ 136,121,2,3 },{ 140,121,2,3 },{ 149,121,2,3 },{ 154,121,5,3 },{ 410,121,2,3 },{ 422,121,1,3 },
            { 427,121,2,3 },{ 436,121,8,3 },{ 447,121,2,3 },{ 455,121,2,3 },{ 472,121,2,3 },{ 478,121,3,3 },{ 488,121,2,3 },{ 497,121,2,3 },
            { 502,121,2,3 },{ 509,121,8,3 },{ 521,121,2,3 },{ 526,121,11,3 },{ 546,121,2,3 },{ 551,121,2,3 },{ 557,121,2,3 },{ 561,121,11,3 },
            { 575,121,1,3 },{ 579,121,2,3 },{ 582,121,2,3 },{ 586,121,2,3 },{ 34,122,2,3 },{ 38,122,2,3 },{ 43,122,1,3 },{ 47,122,2,3 },
            { 52,122,2,3 },{ 61,122,2,3 },{ 66,122,2,3 },{ 73,122,2,3 },{ 79,122,6,3 },{ 89,122,11,3 },{ 115,122,2,3 },{ 127,122,2,3 },
            { 136,122,2,3 },{ 140,122,2,3 },{ 149,122,2,3 },{ 154,122,5,3 },{ 410,122,2,3 },{ 421,122,2,3 },{ 427,122,2,3 },{ 435,122,5,3 },
            { 442,122,2,3 },{ 447,122,2,3 },{ 455,122,2,3 },{ 472,122,2,3 },{ 479,122,3,3 },{ 488,122,2,3 },{ 497,122,2,3 },{ 502,122,2,3 },
            { 508,122,5,3 },{ 515,122,2,3 },{ 521,122,2,3 },{ 526,122,11,3 },{ 547,122,1,3 },{ 551,122,2,3 },{ 557,122,2,3 },{ 561,122,11,3 },
            { 575,122,2,3 },{ 579,122,1,3 },{ 582,122,2,3 },{ 586,122,1,3 },{ 34,123,2,3 },{ 39,123,2,3 },{ 42,123,2,3 },{ 47,123,2,3 },
            { 52,123,2,3 },{ 61,123,2,3 },{ 66,123,2,3 },{ 73,123,2,3 },{ 82,123,4,3 },{ 89,123,2,3 },{ 115,123,2,3 },{ 127,123,2,3 },
            { 136,123,2,3 },{ 140,123,2,3 },{ 149,123,2,3 },{ 154,123,2,3 },{ 158,123,2,3 },{ 410,123,2,3 },{ 421,123,2,3 },{ 427,123,2,3 },
            { 434,123,3,3 },{ 442,123,2,3 },{ 447,123,2,3 },{ 455,123,2,3 },{ 472,123,2,3 },{ 480,123,3,3 },{ 488,123,2,3 },{ 497,123,2,3 },
            { 502,123,2,3 },{ 507,123,3,3 },{ 515,123,2,3 },{ 521,123,2,3 },{ 526,123,2,3 },{ 547,123,2,3 },{ 551,123,2,3 },{ 557,123,2,3 },
            { 561,123,2,3 },{ 575,123,2,3 },{ 579,123,1,3 },{ 582,123,2,3 },{ 585,123,2,3 },{ 34,124,2,3 },{ 39,124,2,3 },{ 42,124,2,3 },
            { 47,124,2,3 },{ 52,124,2,3 },{ 61,124,2,3 },{ 66,124,2,3 },{ 73,124,2,3 },{ 84,124,2,3 },{ 89,124,2,3 },{ 115,124,2,3 },
            { 127,124,2,3 },{ 136,124,2,3 },{ 140,124,2,3 },{ 149,124,2,3 },{ 154,124,2,3 },{ 159,124,2,3 },{ 410,124,2,3 },{ 421,124,2,3 },
            { 427,124,2,3 },{ 434,124,2,3 },{ 442,124,2,3 },{ 447,124,2,3 },{ 455,124,2,3 },{ 472,124,2,3 },{ 481,124,2,3 },{ 488,124,2,3 },
            { 497,124,2,3 },{ 502,124,2,3 },{ 507,124,2,3 },{ 515,124,2,3 },{ 521,124,2,3 },{ 526,124,2,3 },{ 547,124,2,3 },{ 550,124,2,3 },
            { 557,124,2,3 },{ 561,124,2,3 },{ 575,124,2,3 },{ 578,124,2,3 },{ 583,124,1,3 },{ 585,124,2,3 },{ 34,125,2,3 },{ 39,125,4,3 },
            { 47,125,2,3 },{ 52,125,3,3 },{ 60,125,2,3 },{ 66,125,2,3 },{ 73,125,2,3 },{ 77,125,2,3 },{ 85,125,1,3 },{ 90,125,2,3 },
            { 98,125,2,3 },{ 115,125,2,3 },{ 127,125,3,3 },{ 135,125,2,3 },{ 140,125,3,3 },{ 148,125,2,3 },{ 154,125,2,3 },{ 159,125,2,3 },
            { 410,125,2,3 },{ 420,125,2,3 },{ 427,125,2,3 },{ 434,125,2,3 },{ 442,125,2,3 },{ 447,125,2,3 },{ 455,125,2,3 },{ 472,125,2,3 },
            { 481,125,3,3 },{ 488,125,3,3 },{ 496,125,2,3 },{ 502,125,2,3 },{ 507,125,2,3 },{ 515,125,2,3 },{ 521,125,2,3 },{ 527,125,2,3 },
            { 535,125,2,3 },{ 548,125,1,3 },{ 550,125,2,3 },{ 557,125,2,3 },{ 562,125,2,3 },{ 570,125,2,3 },{ 576,125,1,3 },{ 578,125,2,3 },
            { 583,125,4,3 },{ 34,126,2,3 },{ 40,126,3,3 },{ 47,126,2,3 },{ 53,126,3,3 },{ 59,126,3,3 },{ 66,126,3,3 },{ 72,126,3,3 },
            { 77,126,3,3 },{ 84,126,2,3 },{ 90,126,3,3 },{ 97,126,2,3 },{ 115,126,2,3 },{ 128,126,3,3 },{ 134,126,3,3 },{ 141,126,3,3 },
            { 147,126,3,3 },{ 154,126,2,3 },{ 160,126,2,3 },{ 410,126,2,3 },{ 419,126,3,3 },{ 427,126,2,3 },{ 434,126,3,3 },{ 441,126,3,3 },
            { 448,126,2,3 },{ 454,126,3,3 },{ 472,126,2,3 },{ 482,126,2,3 },{ 489,126,3,3 },{ 495,126,3,3 },{ 502,126,2,3 },{ 507,126,3,3 },
            { 514,126,3,3 },{ 521,126,2,3 },{ 527,126,3,3 },{ 534,126,2,3 },{ 548,126,4,3 },{ 557,126,2,3 },{ 562,126,3,3 },{ 569,126,2,3 },
            { 576,126,3,3 },{ 583,126,3,3 },{ 34,127,2,3 },{ 40,127,3,3 },{ 47,127,2,3 },{ 54,127,7,3 },{ 66,127,9,3 },{ 78,127,7,3 },
            { 91,127,7,3 },{ 115,127,10,3 },{ 129,127,7,3 },{ 142,127,7,3 },{ 154,127,2,3 },{ 160,127,2,3 },{ 410,127,11,3 },{ 427,127,2,3 },
            { 435,127,9,3 },{ 448,127,9,3 },{ 472,127,2,3 },{ 483,127,2,3 },{ 490,127,7,3 },{ 502,127,4,3 },{ 508,127,9,3 },{ 521,127,4,3 },
            { 528,127,7,3 },{ 548,127,3,3 },{ 557,127,2,3 },{ 563,127,7,3 },{ 576,127,3,3 },{ 583,127,3,3 },{ 34,128,2,3 },{ 40,128,2,3 },
            { 47,128,2,3 },{ 55,128,5,3 },{ 68,128,3,3 },{ 73,128,2,3 },{ 79,128,5,3 },{ 92,128,5,3 },{ 115,128,10,3 },{ 130,128,5,3 },
            { 143,128,5,3 },{ 154,128,2,3 },{ 161,128,2,3 },{ 410,128,9,3 },{ 427,128,2,3 },{ 436,128,4,3 },{ 443,128,2,3 },{ 450,128,3,3 },
            { 455,128,2,3 },{ 472,128,2,3 },{ 483,128,3,3 },{ 491,128,5,3 },{ 503,128,3,3 },{ 509,128,4,3 },{ 516,128,2,3 },{ 522,128,3,3 },
            { 529,128,5,3 },{ 549,128,2,3 },{ 557,128,2,3 },{ 564,128,5,3 },{ 577,128,2,3 },{ 583,128,3,3 },{ 455,129,2,3 },{ 447,130,2,3 },
            { 455,130,2,3 },{ 447,131,3,3 },{ 454,131,2,3 },{ 448,132,8,3 },{ 449,133,5,3 },{ 37,159,5,3 },{ 117,159,2,3 },{ 409,159,1,3 },
            { 418,159,2,3 },{ 428,159,1,3 },{ 433,159,2,3 },{ 471,159,2,3 },{ 487,159,11,3 },{ 35,160,9,3 },{ 117,160,2,3 },{ 409,160,2,3 },
            { 417,160,4,3 },{ 427,160,2,3 },{ 433,160,2,3 },{ 471,160,2,3 },{ 487,160,11,3 },{ 34,161,3,3 },{ 42,161,3,3 },{ 117,161,2,3 },
            { 409,161,2,3 },{ 417,161,4,3 },{ 427,161,2,3 },{ 433,161,2,3 },{ 471,161,2,3 },{ 495,161,3,3 },{ 34,162,2,3 },{ 43,162,2,3 },
            { 117,162,2,3 },{ 409,162,2,3 },{ 417,162,4,3 },{ 427,162,2,3 },{ 433,162,2,3 },{ 471,162,2,3 },{ 495,162,2,3 },{ 34,163,2,3 },
            { 44,163,2,3 },{ 49,163,1,3 },{ 52,163,4,3 },{ 63,163,5,3 },{ 76,163,5,3 },{ 88,163,5,3 },{ 117,163,2,3 },{ 123,163,2,3 },
            { 130,163,2,3 },{ 135,163,1,3 },{ 138,163,4,3 },{ 145,163,4,3 },{ 153,163,1,3 },{ 156,163,4,3 },{ 410,163,1,3 },{ 417,163,1,3 },
            { 420,163,2,3 },{ 427,163,1,3 },{ 433,163,2,3 },{ 436,163,4,3 },{ 447,163,5,3 },{ 460,163,5,3 },{ 471,163,2,3 },{ 494,163,2,3 },
            { 503,163,5,3 },{ 516,163,5,3 },{ 527,163,1,3 },{ 530,163,4,3 },{ 537,163,4,3 },{ 34,164,2,3 },{ 49,164,1,3 },{ 51,164,6,3 },
            { 61,164,8,3 },{ 75,164,7,3 },{ 87,164,7,3 },{ 117,164,2,3 },{ 123,164,2,3 },{ 130,164,2,3 },{ 135,164,8,3 },{ 144,164,6,3 },
            { 153,164,1,3 },{ 155,164,6,3 },{ 410,164,2,3 },{ 416,164,2,3 },{ 420,164,2,3 },{ 426,164,2,3 },{ 433,164,8,3 },{ 446,164,7,3 },
            { 459,164,7,3 },{ 471,164,2,3 },{ 493,164,2,3 },{ 502,164,7,3 },{ 515,164,7,3 },{ 527,164,8,3 },{ 536,164,6,3 },{ 34,165,3,3 },
            { 49,165,3,3 },{ 55,165,3,3 },{ 61,165,2,3 },{ 68,165,2,3 },{ 74,165,3,3 },{ 80,165,3,3 },{ 86,165,2,3 },{ 92,165,3,3 },
            { 117,165,2,3 },{ 123,165,2,3 },{ 130,165,2,3 },{ 135,165,3,3 },{ 141,165,4,3 },{ 148,165,3,3 },{ 153,165,3,3 },{ 159,165,3,3 },
            { 410,165,2,3 },{ 416,165,2,3 },{ 420,165,2,3 },{ 426,165,2,3 },{ 433,165,3,3 },{ 439,165,3,3 },{ 445,165,2,3 },{ 451,165,3,3 },
            { 458,165,2,3 },{ 464,165,3,3 },{ 471,165,2,3 },{ 492,165,2,3 },{ 501,165,3,3 },{ 507,165,3,3 },{ 514,165,3,3 },{ 520,165,3,3 },
            { 527,165,3,3 },{ 533,165,4,3 },{ 540,165,3,3 },{ 35,166,6,3 },{ 49,166,2,3 },{ 56,166,2,3 },{ 60,166,2,3 },{ 68,166,2,3 },
            { 73,166,3,3 },{ 81,166,2,3 },{ 86,166,2,3 },{ 93,166,2,3 },{ 117,166,2,3 },{ 123,166,2,3 },{ 130,166,2,3 },{ 135,166,2,3 },
            { 142,166,2,3 },{ 149,166,2,3 },{ 153,166,2,3 },{ 160,166,2,3 },{ 410,166,2,3 },{ 416,166,2,3 },{ 421,166,1,3 },{ 426,166,2,3 },
            { 433,166,2,3 },{ 440,166,2,3 },{ 445,166,2,3 },{ 452,166,2,3 },{ 458,166,2,3 },{ 465,166,2,3 },{ 471,166,2,3 },{ 491,166,3,3 },
            { 500,166,3,3 },{ 508,166,2,3 },{ 513,166,3,3 },{ 521,166,2,3 },{ 527,166,2,3 },{ 534,166,2,3 },{ 541,166,2,3 },{ 37,167,7,3 },
            { 49,167,2,3 },{ 57,167,2,3 },{ 67,167,3,3 },{ 73,167,2,3 },{ 85,167,2,3 },{ 94,167,2,3 },{ 117,167,2,3 },{ 123,167,2,3 },
            { 130,167,2,3 },{ 135,167,2,3 },{ 142,167,2,3 },{ 149,167,2,3 },{ 153,167,2,3 },{ 161,167,2,3 },{ 411,167,1,3 },{ 416,167,1,3 },
            { 421,167,2,3 },{ 426,167,1,3 },{ 433,167,2,3 },{ 440,167,2,3 },{ 444,167,2,3 },{ 453,167,2,3 },{ 457,167,2,3 },{ 466,167,2,3 },
            { 471,167,2,3 },{ 491,167,2,3 },{ 500,167,2,3 },{ 509,167,2,3 },{ 513,167,2,3 },{ 522,167,2,3 },{ 527,167,2,3 },{ 534,167,2,3 },
            { 541,167,2,3 },{ 41,168,4,3 },{ 49,168,1,3 },{ 57,168,2,3 },{ 62,168,8,3 },{ 73,168,2,3 },{ 85,168,11,3 },{ 117,168,2,3 },
            { 123,168,2,3 },{ 130,168,2,3 },{ 135,168,1,3 },{ 142,168,2,3 },{ 149,168,2,3 },{ 153,168,1,3 },{ 161,168,2,3 },{ 411,168,2,3 },
            { 415,168,2,3 },{ 421,168,2,3 },{ 425,168,2,3 },{ 433,168,2,3 },{ 440,168,2,3 },{ 444,168,11,3 },{ 457,168,11,3 },{ 471,168,2,3 },
            { 490,168,2,3 },{ 500,168,2,3 },{ 509,168,2,3 },{ 513,168,2,3 },{ 522,168,2,3 },{ 527,168,1,3 },{ 534,168,2,3 },{ 541,168,2,3 },
            { 43,169,3,3 },{ 49,169,1,3 },{ 57,169,2,3 },{ 61,169,5,3 },{ 68,169,2,3 },{ 73,169,2,3 },{ 85,169,11,3 },{ 117,169,2,3 },
            { 123,169,2,3 },{ 130,169,2,3 },{ 135,169,1,3 },{ 142,169,2,3 },{ 149,169,2,3 },{ 153,169,1,3 },{ 161,169,2,3 },{ 411,169,2,3 },
            { 415,169,2,3 },{ 421,169,2,3 },{ 425,169,2,3 },{ 433,169,2,3 },{ 440,169,2,3 },{ 444,169,11,3 },{ 457,169,11,3 },{ 471,169,2,3 },
            { 489,169,2,3 },{ 500,169,2,3 },{ 509,169,2,3 },{ 513,169,2,3 },{ 522,169,2,3 },{ 527,169,1,3 },{ 534,169,2,3 },{ 541,169,2,3 },
            { 33,170,2,3 },{ 44,170,2,3 },{ 49,170,1,3 },{ 57,170,2,3 },{ 60,170,3,3 },{ 68,170,2,3 },{ 73,170,2,3 },{ 85,170,2,3 },
            { 117,170,2,3 },{ 123,170,2,3 },{ 130,170,2,3 },{ 135,170,1,3 },{ 142,170,2,3 },{ 149,170,2,3 },{ 153,170,1,3 },{ 161,170,2,3 },
            { 412,170,1,3 },{ 415,170,1,3 },{ 422,170,1,3 },{ 425,170,1,3 },{ 433,170,2,3 },{ 440,170,2,3 },{ 444,170,2,3 },{ 457,170,2,3 },
            { 471,170,2,3 },{ 488,170,2,3 },{ 500,170,2,3 },{ 509,170,2,3 },{ 513,170,2,3 },{ 522,170,2,3 },{ 527,170,1,3 },{ 534,170,2,3 },
            { 541,170,2,3 },{ 33,171,2,3 },{ 44,171,2,3 },{ 49,171,2,3 },{ 57,171,2,3 },{ 60,171,2,3 },{ 68,171,2,3 },{ 73,171,2,3 },
            { 85,171,2,3 },{ 110,171,2,3 },{ 117,171,1,3 },{ 123,171,2,3 },{ 130,171,2,3 },{ 135,171,1,3 },{ 142,171,2,3 },{ 149,171,2,3 },
            { 153,171,2,3 },{ 161,171,2,3 },{ 412,171,1,3 },{ 415,171,1,3 },{ 422,171,2,3 },{ 425,171,1,3 },{ 433,171,2,3 },{ 440,171,2,3 },
            { 444,171,2,3 },{ 457,171,2,3 },{ 471,171,2,3 },{ 487,171,3,3 },{ 500,171,2,3 },{ 509,171,2,3 },{ 513,171,2,3 },{ 522,171,2,3 },
            { 527,171,1,3 },{ 534,171,2,3 },{ 541,171,2,3 },{ 34,172,2,3 },{ 44,172,2,3 },{ 49,172,2,3 },{ 56,172,2,3 },{ 60,172,2,3 },
            { 68,172,2,3 },{ 73,172,3,3 },{ 81,172,2,3 },{ 86,172,2,3 },{ 94,172,2,3 },{ 110,172,2,3 },{ 116,172,2,3 },{ 123,172,2,3 },
            { 130,172,2,3 },{ 135,172,1,3 },{ 142,172,2,3 },{ 149,172,2,3 },{ 153,172,2,3 },{ 160,172,2,3 },{ 412,172,4,3 },{ 422,172,4,3 },
            { 433,172,2,3 },{ 440,172,2,3 },{ 445,172,2,3 },{ 453,172,2,3 },{ 458,172,2,3 },{ 466,172,2,3 },{ 471,172,2,3 },{ 487,172,2,3 },
            { 500,172,3,3 },{ 508,172,2,3 },{ 513,172,3,3 },{ 521,172,2,3 },{ 527,172,1,3 },{ 534,172,2,3 },{ 541,172,2,3 },{ 34,173,3,3 },
            { 43,173,2,3 },{ 49,173,3,3 },{ 55,173,3,3 },{ 60,173,3,3 },{ 67,173,3,3 },{ 74,173,2,3 },{ 80,173,3,3 },{ 86,173,3,3 },
            { 93,173,2,3 },{ 110,173,3,3 },{ 116,173,2,3 },{ 123,173,3,3 },{ 129,173,3,3 },{ 135,173,1,3 },{ 142,173,2,3 },{ 149,173,2,3 },
            { 153,173,3,3 },{ 159,173,3,3 },{ 412,173,4,3 },{ 422,173,4,3 },{ 433,173,2,3 },{ 440,173,2,3 },{ 445,173,3,3 },{ 452,173,2,3 },
            { 458,173,3,3 },{ 465,173,2,3 },{ 471,173,2,3 },{ 486,173,2,3 },{ 501,173,3,3 },{ 507,173,3,3 },{ 514,173,3,3 },{ 520,173,3,3 },
            { 527,173,1,3 },{ 534,173,2,3 },{ 541,173,2,3 },{ 35,174,9,3 },{ 49,174,8,3 },{ 61,174,9,3 },{ 75,174,7,3 },{ 87,174,7,3 },
            { 111,174,7,3 },{ 123,174,9,3 },{ 135,174,1,3 },{ 142,174,2,3 },{ 149,174,2,3 },{ 153,174,8,3 },{ 413,174,2,3 },{ 423,174,2,3 },
            { 433,174,2,3 },{ 440,174,2,3 },{ 446,174,7,3 },{ 459,174,7,3 },{ 471,174,2,3 },{ 486,174,12,3 },{ 502,174,7,3 },{ 515,174,7,3 },
            { 527,174,1,3 },{ 534,174,2,3 },{ 541,174,2,3 },{ 37,175,6,3 },{ 49,175,1,3 },{ 52,175,4,3 },{ 62,175,4,3 },{ 69,175,2,3 },
            { 76,175,5,3 },{ 88,175,5,3 },{ 112,175,4,3 },{ 125,175,3,3 },{ 130,175,2,3 },{ 135,175,1,3 },{ 142,175,2,3 },{ 149,175,2,3 },
            { 153,175,1,3 },{ 156,175,4,3 },{ 413,175,2,3 },{ 423,175,2,3 },{ 433,175,2,3 },{ 440,175,2,3 },{ 447,175,5,3 },{ 460,175,5,3 },
            { 471,175,2,3 },{ 486,175,12,3 },{ 503,175,5,3 },{ 516,175,5,3 },{ 527,175,1,3 },{ 534,175,2,3 },{ 541,175,2,3 },{ 49,176,1,3 },
            { 153,176,1,3 },{ 49,177,1,3 },{ 153,177,1,3 },{ 49,178,1,3 },{ 153,178,1,3 },{ 49,179,1,3 },{ 153,179,1,3 },{ 49,180,1,3 },
            { 153,180,1,3 },{ 34,206,12,3 },{ 61,206,12,3 },{ 89,206,1,3 },{ 124,206,1,3 },{ 133,206,12,3 },{ 159,206,2,3 },{ 165,206,1,3 },
            { 176,206,2,3 },{ 413,206,5,3 },{ 487,206,2,3 },{ 498,206,2,3 },{ 517,206,2,3 },{ 528,206,2,3 },{ 540,206,1,3 },{ 576,206,2,3 },
            { 601,206,2,3 },{ 34,207,12,3 },{ 61,207,12,3 },{ 88,207,2,3 },{ 123,207,2,3 },{ 133,207,12,3 },{ 159,207,2,3 },{ 164,207,2,3 },
            { 176,207,2,3 },{ 411,207,9,3 },{ 487,207,2,3 },{ 498,207,2,3 },{ 517,207,2,3 },{ 528,207,2,3 },{ 539,207,2,3 },{ 576,207,2,3 },
            { 601,207,2,3 },{ 34,208,2,3 },{ 61,208,2,3 },{ 88,208,2,3 },{ 123,208,2,3 },{ 133,208,2,3 },{ 164,208,2,3 },{ 176,208,2,3 },
            { 410,208,3,3 },{ 418,208,3,3 },{ 487,208,2,3 },{ 498,208,2,3 },{ 517,208,2,3 },{ 528,208,2,3 },{ 539,208,2,3 },{ 576,208,2,3 },
            { 601,208,2,3 },{ 34,209,2,3 },{ 61,209,2,3 },{ 88,209,2,3 },{ 123,209,1,3 },{ 133,209,2,3 },{ 164,209,2,3 },{ 176,209,2,3 },
            { 410,209,2,3 },{ 419,209,2,3 },{ 487,209,2,3 },{ 498,209,2,3 },{ 517,209,2,3 },{ 528,209,2,3 },{ 539,209,2,3 },{ 576,209,2,3 },
            { 601,209,2,3 },{ 34,210,2,3 },{ 61,210,2,3 },{ 76,210,1,3 },{ 79,210,4,3 },{ 86,210,6,3 },{ 96,210,5,3 },{ 107,210,1,3 },
            { 110,210,2,3 },{ 123,210,1,3 },{ 133,210,2,3 },{ 147,210,2,3 },{ 154,210,2,3 },{ 159,210,2,3 },{ 162,210,6,3 },{ 176,210,2,3 },
            { 179,210,4,3 },{ 190,210,5,3 },{ 201,210,2,3 },{ 208,210,2,3 },{ 214,210,5,3 },{ 227,210,5,3 },{ 410,210,2,3 },{ 420,210,2,3 },
            { 425,210,1,3 },{ 428,210,4,3 },{ 439,210,5,3 },{ 452,210,5,3 },{ 464,210,5,3 },{ 487,210,2,3 },{ 498,210,2,3 },{ 506,210,5,3 },
            { 517,210,2,3 },{ 523,210,4,3 },{ 528,210,2,3 },{ 537,210,6,3 },{ 547,210,5,3 },{ 565,210,5,3 },{ 576,210,2,3 },{ 579,210,4,3 },
            { 590,210,5,3 },{ 601,210,2,3 },{ 607,210,3,3 },{ 614,210,5,3 },{ 34,211,2,3 },{ 61,211,2,3 },{ 76,211,8,3 },{ 86,211,6,3 },
            { 95,211,7,3 },{ 107,211,5,3 },{ 122,211,2,3 },{ 133,211,2,3 },{ 147,211,2,3 },{ 154,211,2,3 },{ 159,211,2,3 },{ 162,211,6,3 },
            { 176,211,8,3 },{ 189,211,7,3 },{ 201,211,2,3 },{ 208,211,2,3 },{ 213,211,7,3 },{ 226,211,7,3 },{ 410,211,2,3 },{ 425,211,1,3 },
            { 427,211,6,3 },{ 437,211,8,3 },{ 451,211,7,3 },{ 463,211,7,3 },{ 487,211,2,3 },{ 498,211,2,3 },{ 505,211,7,3 },{ 517,211,2,3 },
            { 522,211,8,3 },{ 537,211,6,3 },{ 546,211,7,3 },{ 564,211,7,3 },{ 576,211,8,3 },{ 588,211,8,3 },{ 601,211,2,3 },{ 606,211,3,3 },
            { 613,211,7,3 },{ 34,212,2,3 },{ 61,212,2,3 },{ 76,212,3,3 },{ 82,212,3,3 },{ 88,212,2,3 },{ 94,212,2,3 },{ 100,212,3,3 },
            { 107,212,3,3 },{ 122,212,1,3 },{ 133,212,2,3 },{ 148,212,2,3 },{ 153,212,2,3 },{ 159,212,2,3 },{ 164,212,2,3 },{ 176,212,3,3 },
            { 182,212,3,3 },{ 188,212,3,3 },{ 194,212,3,3 },{ 201,212,2,3 },{ 208,212,2,3 },{ 212,212,2,3 },{ 218,212,3,3 },{ 225,212,2,3 },
            { 231,212,3,3 },{ 410,212,3,3 },{ 425,212,3,3 },{ 431,212,3,3 },{ 437,212,2,3 },{ 444,212,2,3 },{ 450,212,3,3 },{ 456,212,3,3 },
            { 462,212,2,3 },{ 468,212,3,3 },{ 487,212,2,3 },{ 498,212,2,3 },{ 504,212,3,3 },{ 510,212,3,3 },{ 517,212,2,3 },{ 521,212,3,3 },
            { 527,212,3,3 },{ 539,212,2,3 },{ 545,212,3,3 },{ 551,212,3,3 },{ 563,212,2,3 },{ 569,212,3,3 },{ 576,212,3,3 },{ 582,212,3,3 },
            { 588,212,2,3 },{ 595,212,2,3 },{ 601,212,2,3 },{ 605,212,3,3 },{ 612,212,2,3 },{ 618,212,3,3 },{ 34,213,11,3 },{ 61,213,11,3 },
            { 76,213,2,3 },{ 83,213,2,3 },{ 88,213,2,3 },{ 94,213,2,3 },{ 101,213,2,3 },{ 107,213,2,3 },{ 122,213,1,3 },{ 133,213,11,3 },
            { 149,213,2,3 },{ 152,213,2,3 },{ 159,213,2,3 },{ 164,213,2,3 },{ 176,213,2,3 },{ 183,213,2,3 },{ 187,213,3,3 },{ 195,213,2,3 },
            { 201,213,2,3 },{ 208,213,2,3 },{ 212,213,2,3 },{ 225,213,2,3 },{ 232,213,2,3 },{ 411,213,6,3 },{ 425,213,2,3 },{ 432,213,2,3 },
            { 436,213,2,3 },{ 444,213,2,3 },{ 449,213,3,3 },{ 457,213,2,3 },{ 462,213,2,3 },{ 469,213,2,3 },{ 487,213,13,3 },{ 503,213,3,3 },
            { 511,213,2,3 },{ 517,213,2,3 },{ 521,213,2,3 },{ 528,213,2,3 },{ 539,213,2,3 },{ 544,213,3,3 },{ 552,213,2,3 },{ 563,213,2,3 },
            { 576,213,2,3 },{ 583,213,2,3 },{ 587,213,2,3 },{ 595,213,2,3 },{ 601,213,2,3 },{ 604,213,3,3 },{ 612,213,2,3 },{ 619,213,2,3 },
            { 34,214,11,3 },{ 61,214,11,3 },{ 76,214,2,3 },{ 83,214,2,3 },{ 88,214,2,3 },{ 93,214,2,3 },{ 102,214,2,3 },{ 107,214,2,3 },
            { 121,214,2,3 },{ 133,214,11,3 },{ 149,214,5,3 },{ 159,214,2,3 },{ 164,214,2,3 },{ 176,214,2,3 },{ 183,214,2,3 },{ 187,214,2,3 },
            { 196,214,2,3 },{ 201,214,2,3 },{ 208,214,2,3 },{ 212,214,3,3 },{ 224,214,2,3 },{ 233,214,2,3 },{ 413,214,7,3 },{ 425,214,2,3 },
            { 433,214,2,3 },{ 443,214,3,3 },{ 449,214,2,3 },{ 461,214,2,3 },{ 470,214,2,3 },{ 487,214,13,3 },{ 503,214,2,3 },{ 512,214,2,3 },
            { 517,214,2,3 },{ 520,214,2,3 },{ 528,214,2,3 },{ 539,214,2,3 },{ 544,214,2,3 },{ 553,214,2,3 },{ 563,214,3,3 },{ 576,214,2,3 },
            { 583,214,2,3 },{ 594,214,3,3 },{ 601,214,5,3 },{ 611,214,2,3 },{ 620,214,2,3 },{ 34,215,2,3 },{ 61,215,2,3 },{ 76,215,2,3 },
            { 83,215,2,3 },{ 88,215,2,3 },{ 93,215,11,3 },{ 107,215,2,3 },{ 121,215,2,3 },{ 133,215,2,3 },{ 150,215,3,3 },{ 159,215,2,3 },
            { 164,215,2,3 },{ 176,215,2,3 },{ 183,215,2,3 },{ 187,215,2,3 },{ 196,215,2,3 },{ 201,215,2,3 },{ 208,215,2,3 },{ 213,215,5,3 },
            { 224,215,11,3 },{ 417,215,4,3 },{ 425,215,1,3 },{ 433,215,2,3 },{ 438,215,8,3 },{ 449,215,2,3 },{ 461,215,11,3 },{ 487,215,2,3 },
            { 498,215,2,3 },{ 503,215,2,3 },{ 512,215,2,3 },{ 517,215,2,3 },{ 520,215,2,3 },{ 528,215,2,3 },{ 539,215,2,3 },{ 544,215,2,3 },
            { 553,215,2,3 },{ 564,215,5,3 },{ 576,215,2,3 },{ 583,215,2,3 },{ 589,215,8,3 },{ 601,215,5,3 },{ 611,215,11,3 },{ 34,216,2,3 },
            { 61,216,2,3 },{ 76,216,2,3 },{ 83,216,2,3 },{ 88,216,2,3 },{ 93,216,11,3 },{ 107,216,2,3 },{ 121,216,1,3 },{ 133,216,2,3 },
            { 150,216,3,3 },{ 159,216,2,3 },{ 164,216,2,3 },{ 176,216,2,3 },{ 183,216,2,3 },{ 187,216,2,3 },{ 196,216,2,3 },{ 201,216,2,3 },
            { 208,216,2,3 },{ 214,216,6,3 },{ 224,216,11,3 },{ 419,216,3,3 },{ 425,216,1,3 },{ 433,216,2,3 },{ 437,216,5,3 },{ 444,216,2,3 },
            { 449,216,2,3 },{ 461,216,11,3 },{ 487,216,2,3 },{ 498,216,2,3 },{ 503,216,2,3 },{ 512,216,2,3 },{ 517,216,2,3 },{ 520,216,2,3 },
            { 528,216,2,3 },{ 539,216,2,3 },{ 544,216,2,3 },{ 553,216,2,3 },{ 565,216,6,3 },{ 576,216,2,3 },{ 583,216,2,3 },{ 588,216,5,3 },
            { 595,216,2,3 },{ 601,216,5,3 },{ 611,216,11,3 },{ 34,217,2,3 },{ 61,217,2,3 },{ 76,217,2,3 },{ 83,217,2,3 },{ 88,217,2,3 },
            { 93,217,2,3 },{ 107,217,2,3 },{ 121,217,1,3 },{ 133,217,2,3 },{ 150,217,3,3 },{ 159,217,2,3 },{ 164,217,2,3 },{ 176,217,2,3 },
            { 183,217,2,3 },{ 187,217,2,3 },{ 196,217,2,3 },{ 201,217,2,3 },{ 208,217,2,3 },{ 217,217,4,3 },{ 224,217,2,3 },{ 409,217,2,3 },
            { 420,217,2,3 },{ 425,217,1,3 },{ 433,217,2,3 },{ 436,217,3,3 },{ 444,217,2,3 },{ 449,217,2,3 },{ 461,217,2,3 },{ 487,217,2,3 },
            { 498,217,2,3 },{ 503,217,2,3 },{ 512,217,2,3 },{ 517,217,2,3 },{ 520,217,2,3 },{ 528,217,2,3 },{ 539,217,2,3 },{ 544,217,2,3 },
            { 553,217,2,3 },{ 568,217,4,3 },{ 576,217,2,3 },{ 583,217,2,3 },{ 587,217,3,3 },{ 595,217,2,3 },{ 601,217,2,3 },{ 605,217,2,3 },
            { 611,217,2,3 },{ 34,218,2,3 },{ 61,218,2,3 },{ 76,218,2,3 },{ 83,218,2,3 },{ 88,218,2,3 },{ 93,218,2,3 },{ 107,218,2,3 },
            { 120,218,2,3 },{ 133,218,2,3 },{ 149,218,2,3 },{ 152,218,2,3 },{ 159,218,2,3 },{ 164,218,2,3 },{ 176,218,2,3 },{ 183,218,2,3 },
            { 187,218,2,3 },{ 196,218,2,3 },{ 201,218,2,3 },{ 208,218,2,3 },{ 219,218,2,3 },{ 224,218,2,3 },{ 409,218,2,3 },{ 420,218,2,3 },
            { 425,218,2,3 },{ 433,218,2,3 },{ 436,218,2,3 },{ 444,218,2,3 },{ 449,218,2,3 },{ 461,218,2,3 },{ 487,218,2,3 },{ 498,218,2,3 },
            { 503,218,2,3 },{ 512,218,2,3 },{ 517,218,2,3 },{ 520,218,2,3 },{ 528,218,2,3 },{ 539,218,2,3 },{ 544,218,2,3 },{ 553,218,2,3 },
            { 570,218,2,3 },{ 576,218,2,3 },{ 583,218,2,3 },{ 587,218,2,3 },{ 595,218,2,3 },{ 601,218,2,3 },{ 606,218,2,3 },{ 611,218,2,3 },
            { 34,219,2,3 },{ 61,219,2,3 },{ 76,219,2,3 },{ 83,219,2,3 },{ 88,219,2,3 },{ 94,219,2,3 },{ 102,219,2,3 },{ 107,219,2,3 },
            { 120,219,2,3 },{ 133,219,2,3 },{ 148,219,2,3 },{ 153,219,2,3 },{ 159,219,2,3 },{ 164,219,2,3 },{ 176,219,2,3 },{ 183,219,2,3 },
            { 187,219,3,3 },{ 195,219,2,3 },{ 201,219,2,3 },{ 208,219,2,3 },{ 212,219,2,3 },{ 220,219,1,3 },{ 225,219,2,3 },{ 233,219,2,3 },
            { 410,219,2,3 },{ 420,219,2,3 },{ 425,219,2,3 },{ 432,219,2,3 },{ 436,219,2,3 },{ 444,219,2,3 },{ 449,219,3,3 },{ 457,219,2,3 },
            { 462,219,2,3 },{ 470,219,2,3 },{ 487,219,2,3 },{ 498,219,2,3 },{ 503,219,3,3 },{ 511,219,2,3 },{ 517,219,2,3 },{ 521,219,2,3 },
            { 528,219,2,3 },{ 539,219,2,3 },{ 544,219,3,3 },{ 552,219,2,3 },{ 563,219,2,3 },{ 571,219,1,3 },{ 576,219,2,3 },{ 583,219,2,3 },
            { 587,219,2,3 },{ 595,219,2,3 },{ 601,219,2,3 },{ 606,219,2,3 },{ 612,219,2,3 },{ 620,219,2,3 },{ 34,220,2,3 },{ 61,220,2,3 },
            { 76,220,2,3 },{ 83,220,2,3 },{ 88,220,2,3 },{ 94,220,3,3 },{ 101,220,2,3 },{ 107,220,2,3 },{ 120,220,1,3 },{ 133,220,2,3 },
            { 148,220,2,3 },{ 153,220,2,3 },{ 159,220,2,3 },{ 164,220,2,3 },{ 176,220,2,3 },{ 183,220,2,3 },{ 188,220,3,3 },{ 194,220,3,3 },
            { 201,220,3,3 },{ 207,220,3,3 },{ 212,220,3,3 },{ 219,220,2,3 },{ 225,220,3,3 },{ 232,220,2,3 },{ 410,220,3,3 },{ 419,220,2,3 },
            { 425,220,3,3 },{ 431,220,3,3 },{ 436,220,3,3 },{ 443,220,3,3 },{ 450,220,2,3 },{ 456,220,3,3 },{ 462,220,3,3 },{ 469,220,2,3 },
            { 487,220,2,3 },{ 498,220,2,3 },{ 504,220,3,3 },{ 510,220,3,3 },{ 517,220,2,3 },{ 521,220,3,3 },{ 527,220,3,3 },{ 539,220,2,3 },
            { 545,220,3,3 },{ 551,220,3,3 },{ 563,220,3,3 },{ 570,220,2,3 },{ 576,220,2,3 },{ 583,220,2,3 },{ 587,220,3,3 },{ 594,220,3,3 },
            { 601,220,2,3 },{ 607,220,2,3 },{ 612,220,3,3 },{ 619,220,2,3 },{ 34,221,12,3 },{ 61,221,12,3 },{ 76,221,2,3 },{ 83,221,2,3 },
            { 88,221,4,3 },{ 95,221,7,3 },{ 107,221,2,3 },{ 120,221,1,3 },{ 133,221,12,3 },{ 147,221,2,3 },{ 154,221,2,3 },{ 159,221,2,3 },
            { 164,221,4,3 },{ 176,221,2,3 },{ 183,221,2,3 },{ 189,221,7,3 },{ 201,221,9,3 },{ 213,221,7,3 },{ 226,221,7,3 },{ 411,221,9,3 },
            { 425,221,8,3 },{ 437,221,9,3 },{ 451,221,7,3 },{ 463,221,7,3 },{ 487,221,2,3 },{ 498,221,2,3 },{ 505,221,7,3 },{ 517,221,2,3 },
            { 522,221,8,3 },{ 539,221,4,3 },{ 546,221,7,3 },{ 564,221,7,3 },{ 576,221,2,3 },{ 583,221,2,3 },{ 588,221,9,3 },{ 601,221,2,3 },
            { 607,221,2,3 },{ 613,221,7,3 },{ 34,222,12,3 },{ 61,222,12,3 },{ 76,222,2,3 },{ 83,222,2,3 },{ 89,222,3,3 },{ 96,222,5,3 },
            { 107,222,2,3 },{ 119,222,2,3 },{ 133,222,12,3 },{ 147,222,2,3 },{ 155,222,2,3 },{ 159,222,2,3 },{ 165,222,3,3 },{ 176,222,2,3 },
            { 183,222,2,3 },{ 190,222,5,3 },{ 203,222,3,3 },{ 208,222,2,3 },{ 214,222,5,3 },{ 227,222,5,3 },{ 413,222,6,3 },{ 425,222,1,3 },
            { 428,222,4,3 },{ 438,222,4,3 },{ 445,222,2,3 },{ 452,222,5,3 },{ 464,222,5,3 },{ 487,222,2,3 },{ 498,222,2,3 },{ 506,222,5,3 },
            { 517,222,2,3 },{ 523,222,4,3 },{ 528,222,2,3 },{ 540,222,3,3 },{ 547,222,5,3 },{ 565,222,5,3 },{ 576,222,2,3 },{ 583,222,2,3 },
            { 589,222,4,3 },{ 596,222,2,3 },{ 601,222,2,3 },{ 608,222,2,3 },{ 614,222,5,3 },{ 425,223,1,3 },{ 425,224,1,3 },{ 425,225,1,3 },
            { 425,226,1,3 },{ 425,227,1,3 },{ 34,253,2,3 },{ 59,253,2,3 },{ 72,253,2,3 },{ 89,253,2,3 },{ 102,253,1,3 },{ 159,253,1,3 },
            { 182,253,4,3 },{ 189,253,4,3 },{ 414,253,5,3 },{ 443,253,3,3 },{ 467,253,1,3 },{ 492,253,1,3 },{ 34,254,2,3 },{ 59,254,2,3 },
            { 72,254,2,3 },{ 89,254,2,3 },{ 101,254,2,3 },{ 158,254,2,3 },{ 181,254,5,3 },{ 188,254,5,3 },{ 412,254,9,3 },{ 443,254,3,3 },
            { 466,254,2,3 },{ 491,254,2,3 },{ 34,255,2,3 },{ 59,255,2,3 },{ 89,255,2,3 },{ 101,255,2,3 },{ 158,255,2,3 },{ 181,255,2,3 },
            { 188,255,2,3 },{ 411,255,3,3 },{ 419,255,3,3 },{ 443,255,3,3 },{ 466,255,2,3 },{ 491,255,2,3 },{ 34,256,2,3 },{ 59,256,2,3 },
            { 89,256,2,3 },{ 101,256,2,3 },{ 158,256,1,3 },{ 181,256,2,3 },{ 188,256,2,3 },{ 410,256,3,3 },{ 420,256,3,3 },{ 442,256,2,3 },
            { 445,256,2,3 },{ 466,256,2,3 },{ 491,256,2,3 },{ 34,257,2,3 },{ 59,257,2,3 },{ 72,257,2,3 },{ 79,257,3,3 },{ 84,257,2,3 },
            { 89,257,2,3 },{ 92,257,4,3 },{ 99,257,6,3 },{ 108,257,5,3 },{ 127,257,5,3 },{ 138,257,1,3 },{ 141,257,4,3 },{ 158,257,1,3 },
            { 170,257,5,3 },{ 179,257,6,3 },{ 186,257,6,3 },{ 410,257,2,3 },{ 421,257,2,3 },{ 442,257,2,3 },{ 445,257,2,3 },{ 454,257,2,3 },
            { 461,257,2,3 },{ 464,257,6,3 },{ 474,257,5,3 },{ 489,257,6,3 },{ 499,257,5,3 },{ 510,257,2,3 },{ 517,257,2,3 },{ 522,257,1,3 },
            { 525,257,2,3 },{ 34,258,2,3 },{ 59,258,2,3 },{ 72,258,2,3 },{ 77,258,9,3 },{ 89,258,8,3 },{ 99,258,6,3 },{ 107,258,7,3 },
            { 126,258,7,3 },{ 138,258,8,3 },{ 157,258,2,3 },{ 169,258,7,3 },{ 179,258,6,3 },{ 186,258,6,3 },{ 409,258,2,3 },{ 441,258,2,3 },
            { 446,258,2,3 },{ 454,258,2,3 },{ 461,258,2,3 },{ 464,258,6,3 },{ 473,258,7,3 },{ 489,258,6,3 },{ 498,258,7,3 },{ 510,258,2,3 },
            { 517,258,2,3 },{ 522,258,5,3 },{ 34,259,2,3 },{ 59,259,2,3 },{ 72,259,2,3 },{ 77,259,2,3 },{ 83,259,3,3 },{ 89,259,3,3 },
            { 95,259,3,3 },{ 101,259,2,3 },{ 106,259,2,3 },{ 112,259,3,3 },{ 125,259,3,3 },{ 131,259,3,3 },{ 138,259,3,3 },{ 144,259,3,3 },
            { 157,259,1,3 },{ 168,259,3,3 },{ 174,259,3,3 },{ 181,259,2,3 },{ 188,259,2,3 },{ 409,259,2,3 },{ 441,259,2,3 },{ 446,259,2,3 },
            { 454,259,2,3 },{ 461,259,2,3 },{ 466,259,2,3 },{ 472,259,3,3 },{ 478,259,3,3 },{ 491,259,2,3 },{ 497,259,3,3 },{ 503,259,3,3 },
            { 510,259,2,3 },{ 517,259,2,3 },{ 522,259,3,3 },{ 34,260,2,3 },{ 59,260,2,3 },{ 72,260,2,3 },{ 76,260,2,3 },{ 84,260,2,3 },
            { 89,260,2,3 },{ 96,260,2,3 },{ 101,260,2,3 },{ 106,260,2,3 },{ 124,260,3,3 },{ 132,260,2,3 },{ 138,260,2,3 },{ 145,260,2,3 },
            { 157,260,1,3 },{ 167,260,3,3 },{ 175,260,2,3 },{ 181,260,2,3 },{ 188,260,2,3 },{ 409,260,2,3 },{ 441,260,1,3 },{ 446,260,2,3 },
            { 454,260,2,3 },{ 461,260,2,3 },{ 466,260,2,3 },{ 471,260,3,3 },{ 479,260,2,3 },{ 491,260,2,3 },{ 496,260,3,3 },{ 504,260,2,3 },
            { 510,260,2,3 },{ 517,260,2,3 },{ 522,260,2,3 },{ 34,261,2,3 },{ 59,261,2,3 },{ 72,261,2,3 },{ 76,261,2,3 },{ 84,261,2,3 },
            { 89,261,2,3 },{ 96,261,2,3 },{ 101,261,2,3 },{ 106,261,3,3 },{ 124,261,2,3 },{ 133,261,2,3 },{ 138,261,2,3 },{ 145,261,2,3 },
            { 156,261,2,3 },{ 167,261,2,3 },{ 176,261,2,3 },{ 181,261,2,3 },{ 188,261,2,3 },{ 409,261,2,3 },{ 440,261,2,3 },{ 447,261,2,3 },
            { 454,261,2,3 },{ 461,261,2,3 },{ 466,261,2,3 },{ 471,261,2,3 },{ 480,261,2,3 },{ 491,261,2,3 },{ 496,261,2,3 },{ 505,261,2,3 },
            { 510,261,2,3 },{ 517,261,2,3 },{ 522,261,2,3 },{ 34,262,2,3 },{ 59,262,2,3 },{ 72,262,2,3 },{ 76,262,2,3 },{ 84,262,2,3 },
            { 89,262,2,3 },{ 96,262,2,3 },{ 101,262,2,3 },{ 107,262,5,3 },{ 124,262,2,3 },{ 133,262,2,3 },{ 138,262,2,3 },{ 145,262,2,3 },
            { 156,262,2,3 },{ 167,262,2,3 },{ 176,262,2,3 },{ 181,262,2,3 },{ 188,262,2,3 },{ 409,262,2,3 },{ 440,262,2,3 },{ 447,262,2,3 },
            { 454,262,2,3 },{ 461,262,2,3 },{ 466,262,2,3 },{ 471,262,2,3 },{ 480,262,2,3 },{ 491,262,2,3 },{ 496,262,2,3 },{ 505,262,2,3 },
            { 510,262,2,3 },{ 517,262,2,3 },{ 522,262,2,3 },{ 34,263,2,3 },{ 59,263,2,3 },{ 72,263,2,3 },{ 76,263,2,3 },{ 84,263,2,3 },
            { 89,263,2,3 },{ 96,263,2,3 },{ 101,263,2,3 },{ 108,263,6,3 },{ 124,263,2,3 },{ 133,263,2,3 },{ 138,263,2,3 },{ 145,263,2,3 },
            { 156,263,1,3 },{ 167,263,2,3 },{ 176,263,2,3 },{ 181,263,2,3 },{ 188,263,2,3 },{ 409,263,2,3 },{ 440,263,10,3 },{ 454,263,2,3 },
            { 461,263,2,3 },{ 466,263,2,3 },{ 471,263,2,3 },{ 480,263,2,3 },{ 491,263,2,3 },{ 496,263,2,3 },{ 505,263,2,3 },{ 510,263,2,3 },
            { 517,263,2,3 },{ 522,263,2,3 },{ 34,264,2,3 },{ 59,264,2,3 },{ 72,264,2,3 },{ 76,264,2,3 },{ 84,264,2,3 },{ 89,264,2,3 },
            { 96,264,2,3 },{ 101,264,2,3 },{ 111,264,4,3 },{ 124,264,2,3 },{ 133,264,2,3 },{ 138,264,2,3 },{ 145,264,2,3 },{ 156,264,1,3 },
            { 167,264,2,3 },{ 176,264,2,3 },{ 181,264,2,3 },{ 188,264,2,3 },{ 410,264,1,3 },{ 421,264,2,3 },{ 439,264,11,3 },{ 454,264,2,3 },
            { 461,264,2,3 },{ 466,264,2,3 },{ 471,264,2,3 },{ 480,264,2,3 },{ 491,264,2,3 },{ 496,264,2,3 },{ 505,264,2,3 },{ 510,264,2,3 },
            { 517,264,2,3 },{ 522,264,2,3 },{ 34,265,2,3 },{ 59,265,2,3 },{ 72,265,2,3 },{ 76,265,2,3 },{ 84,265,2,3 },{ 89,265,2,3 },
            { 96,265,2,3 },{ 101,265,2,3 },{ 113,265,2,3 },{ 124,265,2,3 },{ 133,265,2,3 },{ 138,265,2,3 },{ 145,265,2,3 },{ 155,265,2,3 },
            { 167,265,2,3 },{ 176,265,2,3 },{ 181,265,2,3 },{ 188,265,2,3 },{ 410,265,2,3 },{ 421,265,2,3 },{ 439,265,2,3 },{ 448,265,2,3 },
            { 454,265,2,3 },{ 461,265,2,3 },{ 466,265,2,3 },{ 471,265,2,3 },{ 480,265,2,3 },{ 491,265,2,3 },{ 496,265,2,3 },{ 505,265,2,3 },
            { 510,265,2,3 },{ 517,265,2,3 },{ 522,265,2,3 },{ 34,266,2,3 },{ 59,266,2,3 },{ 72,266,2,3 },{ 76,266,2,3 },{ 84,266,2,3 },
            { 89,266,2,3 },{ 96,266,2,3 },{ 101,266,2,3 },{ 106,266,2,3 },{ 114,266,1,3 },{ 124,266,3,3 },{ 132,266,2,3 },{ 138,266,2,3 },
            { 145,266,2,3 },{ 155,266,2,3 },{ 167,266,3,3 },{ 175,266,2,3 },{ 181,266,2,3 },{ 188,266,2,3 },{ 410,266,3,3 },{ 420,266,3,3 },
            { 438,266,2,3 },{ 448,266,3,3 },{ 454,266,2,3 },{ 461,266,2,3 },{ 466,266,2,3 },{ 471,266,3,3 },{ 479,266,2,3 },{ 491,266,2,3 },
            { 496,266,3,3 },{ 504,266,2,3 },{ 510,266,2,3 },{ 517,266,2,3 },{ 522,266,2,3 },{ 34,267,2,3 },{ 59,267,2,3 },{ 72,267,2,3 },
            { 77,267,2,3 },{ 83,267,3,3 },{ 89,267,2,3 },{ 96,267,2,3 },{ 101,267,2,3 },{ 106,267,3,3 },{ 113,267,2,3 },{ 125,267,3,3 },
            { 131,267,3,3 },{ 138,267,2,3 },{ 145,267,2,3 },{ 155,267,1,3 },{ 168,267,3,3 },{ 174,267,3,3 },{ 181,267,2,3 },{ 188,267,2,3 },
            { 411,267,3,3 },{ 419,267,3,3 },{ 438,267,2,3 },{ 449,267,2,3 },{ 454,267,3,3 },{ 460,267,3,3 },{ 466,267,2,3 },{ 472,267,3,3 },
            { 478,267,3,3 },{ 491,267,2,3 },{ 497,267,3,3 },{ 503,267,3,3 },{ 510,267,3,3 },{ 516,267,3,3 },{ 522,267,2,3 },{ 34,268,10,3 },
            { 59,268,10,3 },{ 72,268,2,3 },{ 77,268,9,3 },{ 89,268,2,3 },{ 96,268,2,3 },{ 101,268,4,3 },{ 107,268,7,3 },{ 126,268,7,3 },
            { 138,268,2,3 },{ 145,268,2,3 },{ 155,268,1,3 },{ 169,268,7,3 },{ 181,268,2,3 },{ 188,268,2,3 },{ 412,268,9,3 },{ 438,268,2,3 },
            { 449,268,2,3 },{ 454,268,9,3 },{ 466,268,4,3 },{ 473,268,7,3 },{ 491,268,4,3 },{ 498,268,7,3 },{ 510,268,9,3 },{ 522,268,2,3 },
            { 34,269,10,3 },{ 59,269,10,3 },{ 72,269,2,3 },{ 79,269,3,3 },{ 84,269,2,3 },{ 89,269,2,3 },{ 96,269,2,3 },{ 102,269,3,3 },
            { 108,269,5,3 },{ 127,269,5,3 },{ 138,269,2,3 },{ 145,269,2,3 },{ 154,269,2,3 },{ 170,269,5,3 },{ 181,269,2,3 },{ 188,269,2,3 },
            { 414,269,5,3 },{ 437,269,2,3 },{ 450,269,2,3 },{ 456,269,3,3 },{ 461,269,2,3 },{ 467,269,3,3 },{ 474,269,5,3 },{ 492,269,3,3 },
            { 499,269,5,3 },{ 512,269,3,3 },{ 517,269,2,3 },{ 522,269,2,3 },{ 84,270,2,3 },{ 76,271,2,3 },{ 84,271,2,3 },{ 76,272,3,3 },
            { 83,272,2,3 },{ 77,273,8,3 },{ 78,274,5,3 },{ 34,300,2,3 },{ 45,300,2,3 },{ 66,300,5,3 },{ 158,300,1,3 },{ 181,300,4,3 },
            { 188,300,4,3 },{ 409,300,12,3 },{ 440,300,6,3 },{ 454,300,2,3 },{ 535,300,1,3 },{ 558,300,4,3 },{ 565,300,4,3 },{ 34,301,3,3 },
            { 45,301,2,3 },{ 64,301,9,3 },{ 157,301,2,3 },{ 180,301,5,3 },{ 187,301,5,3 },{ 409,301,12,3 },{ 438,301,10,3 },{ 454,301,2,3 },
            { 534,301,2,3 },{ 557,301,5,3 },{ 564,301,5,3 },{ 34,302,4,3 },{ 45,302,2,3 },{ 63,302,3,3 },{ 71,302,3,3 },{ 157,302,2,3 },
            { 180,302,2,3 },{ 187,302,2,3 },{ 414,302,2,3 },{ 437,302,3,3 },{ 446,302,3,3 },{ 454,302,2,3 },{ 534,302,2,3 },{ 557,302,2,3 },
            { 564,302,2,3 },{ 34,303,4,3 },{ 45,303,2,3 },{ 63,303,2,3 },{ 72,303,2,3 },{ 157,303,1,3 },{ 180,303,2,3 },{ 187,303,2,3 },
            { 414,303,2,3 },{ 436,303,3,3 },{ 447,303,3,3 },{ 454,303,2,3 },{ 534,303,1,3 },{ 557,303,2,3 },{ 564,303,2,3 },{ 34,304,2,3 },
            { 37,304,2,3 },{ 45,304,2,3 },{ 63,304,2,3 },{ 73,304,2,3 },{ 78,304,1,3 },{ 81,304,4,3 },{ 92,304,5,3 },{ 101,304,2,3 },
            { 108,304,2,3 },{ 115,304,2,3 },{ 126,304,5,3 },{ 137,304,1,3 },{ 140,304,4,3 },{ 157,304,1,3 },{ 169,304,5,3 },{ 178,304,6,3 },
            { 185,304,6,3 },{ 414,304,2,3 },{ 436,304,2,3 },{ 448,304,2,3 },{ 454,304,2,3 },{ 460,304,5,3 },{ 472,304,5,3 },{ 484,304,5,3 },
            { 503,304,5,3 },{ 514,304,1,3 },{ 517,304,4,3 },{ 534,304,1,3 },{ 546,304,5,3 },{ 555,304,6,3 },{ 562,304,6,3 },{ 34,305,2,3 },
            { 37,305,2,3 },{ 45,305,2,3 },{ 63,305,2,3 },{ 78,305,8,3 },{ 91,305,7,3 },{ 102,305,1,3 },{ 108,305,3,3 },{ 115,305,2,3 },
            { 125,305,7,3 },{ 137,305,8,3 },{ 156,305,2,3 },{ 168,305,7,3 },{ 178,305,6,3 },{ 185,305,6,3 },{ 414,305,2,3 },{ 436,305,2,3 },
            { 454,305,2,3 },{ 458,305,8,3 },{ 471,305,7,3 },{ 483,305,7,3 },{ 502,305,7,3 },{ 514,305,8,3 },{ 533,305,2,3 },{ 545,305,7,3 },
            { 555,305,6,3 },{ 562,305,6,3 },{ 34,306,2,3 },{ 38,306,2,3 },{ 45,306,2,3 },{ 63,306,3,3 },{ 78,306,3,3 },{ 84,306,3,3 },
            { 90,306,3,3 },{ 96,306,3,3 },{ 102,306,2,3 },{ 108,306,3,3 },{ 115,306,2,3 },{ 124,306,3,3 },{ 130,306,3,3 },{ 137,306,3,3 },
            { 143,306,3,3 },{ 156,306,1,3 },{ 167,306,3,3 },{ 173,306,3,3 },{ 180,306,2,3 },{ 187,306,2,3 },{ 414,306,2,3 },{ 435,306,2,3 },
            { 454,306,2,3 },{ 458,306,2,3 },{ 465,306,2,3 },{ 470,306,2,3 },{ 476,306,3,3 },{ 482,306,2,3 },{ 488,306,3,3 },{ 501,306,3,3 },
            { 507,306,3,3 },{ 514,306,3,3 },{ 520,306,3,3 },{ 533,306,1,3 },{ 544,306,3,3 },{ 550,306,3,3 },{ 557,306,2,3 },{ 564,306,2,3 },
            { 34,307,2,3 },{ 39,307,2,3 },{ 45,307,2,3 },{ 64,307,6,3 },{ 78,307,2,3 },{ 85,307,2,3 },{ 89,307,3,3 },{ 97,307,2,3 },
            { 102,307,2,3 },{ 107,307,4,3 },{ 114,307,2,3 },{ 123,307,3,3 },{ 131,307,2,3 },{ 137,307,2,3 },{ 144,307,2,3 },{ 156,307,1,3 },
            { 166,307,3,3 },{ 174,307,2,3 },{ 180,307,2,3 },{ 187,307,2,3 },{ 414,307,2,3 },{ 435,307,2,3 },{ 454,307,2,3 },{ 457,307,2,3 },
            { 465,307,2,3 },{ 470,307,2,3 },{ 482,307,2,3 },{ 500,307,3,3 },{ 508,307,2,3 },{ 514,307,2,3 },{ 521,307,2,3 },{ 533,307,1,3 },
            { 543,307,3,3 },{ 551,307,2,3 },{ 557,307,2,3 },{ 564,307,2,3 },{ 34,308,2,3 },{ 39,308,2,3 },{ 45,308,2,3 },{ 66,308,7,3 },
            { 78,308,2,3 },{ 85,308,2,3 },{ 89,308,2,3 },{ 98,308,2,3 },{ 102,308,2,3 },{ 107,308,2,3 },{ 110,308,1,3 },{ 114,308,2,3 },
            { 123,308,2,3 },{ 132,308,2,3 },{ 137,308,2,3 },{ 144,308,2,3 },{ 155,308,2,3 },{ 166,308,2,3 },{ 175,308,2,3 },{ 180,308,2,3 },
            { 187,308,2,3 },{ 414,308,2,3 },{ 435,308,2,3 },{ 444,308,6,3 },{ 454,308,2,3 },{ 464,308,3,3 },{ 470,308,3,3 },{ 482,308,3,3 },
            { 500,308,2,3 },{ 509,308,2,3 },{ 514,308,2,3 },{ 521,308,2,3 },{ 532,308,2,3 },{ 543,308,2,3 },{ 552,308,2,3 },{ 557,308,2,3 },
            { 564,308,2,3 },{ 34,309,2,3 },{ 40,309,2,3 },{ 45,309,2,3 },{ 70,309,4,3 },{ 78,309,2,3 },{ 85,309,2,3 },{ 89,309,2,3 },
            { 98,309,2,3 },{ 103,309,1,3 },{ 107,309,2,3 },{ 110,309,2,3 },{ 114,309,2,3 },{ 123,309,2,3 },{ 132,309,2,3 },{ 137,309,2,3 },
            { 144,309,2,3 },{ 155,309,2,3 },{ 166,309,2,3 },{ 175,309,2,3 },{ 180,309,2,3 },{ 187,309,2,3 },{ 414,309,2,3 },{ 435,309,2,3 },
            { 444,309,6,3 },{ 454,309,2,3 },{ 459,309,8,3 },{ 471,309,5,3 },{ 483,309,5,3 },{ 500,309,2,3 },{ 509,309,2,3 },{ 514,309,2,3 },
            { 521,309,2,3 },{ 532,309,2,3 },{ 543,309,2,3 },{ 552,309,2,3 },{ 557,309,2,3 },{ 564,309,2,3 },{ 34,310,2,3 },{ 41,310,2,3 },
            { 45,310,2,3 },{ 72,310,3,3 },{ 78,310,2,3 },{ 85,310,2,3 },{ 89,310,2,3 },{ 98,310,2,3 },{ 103,310,2,3 },{ 107,310,1,3 },
            { 110,310,2,3 },{ 114,310,1,3 },{ 123,310,2,3 },{ 132,310,2,3 },{ 137,310,2,3 },{ 144,310,2,3 },{ 155,310,1,3 },{ 166,310,2,3 },
            { 175,310,2,3 },{ 180,310,2,3 },{ 187,310,2,3 },{ 414,310,2,3 },{ 435,310,2,3 },{ 448,310,2,3 },{ 454,310,2,3 },{ 458,310,5,3 },
            { 465,310,2,3 },{ 472,310,6,3 },{ 484,310,6,3 },{ 500,310,2,3 },{ 509,310,2,3 },{ 514,310,2,3 },{ 521,310,2,3 },{ 532,310,1,3 },
            { 543,310,2,3 },{ 552,310,2,3 },{ 557,310,2,3 },{ 564,310,2,3 },{ 34,311,2,3 },{ 41,311,2,3 },{ 45,311,2,3 },{ 62,311,2,3 },
            { 73,311,2,3 },{ 78,311,2,3 },{ 85,311,2,3 },{ 89,311,2,3 },{ 98,311,2,3 },{ 103,311,2,3 },{ 107,311,1,3 },{ 110,311,2,3 },
            { 113,311,2,3 },{ 123,311,2,3 },{ 132,311,2,3 },{ 137,311,2,3 },{ 144,311,2,3 },{ 155,311,1,3 },{ 166,311,2,3 },{ 175,311,2,3 },
            { 180,311,2,3 },{ 187,311,2,3 },{ 414,311,2,3 },{ 436,311,1,3 },{ 448,311,2,3 },{ 454,311,2,3 },{ 457,311,3,3 },{ 465,311,2,3 },
            { 475,311,4,3 },{ 487,311,4,3 },{ 500,311,2,3 },{ 509,311,2,3 },{ 514,311,2,3 },{ 521,311,2,3 },{ 532,311,1,3 },{ 543,311,2,3 },
            { 552,311,2,3 },{ 557,311,2,3 },{ 564,311,2,3 },{ 34,312,2,3 },{ 42,312,2,3 },{ 45,312,2,3 },{ 62,312,2,3 },{ 73,312,2,3 },
            { 78,312,2,3 },{ 85,312,2,3 },{ 89,312,2,3 },{ 98,312,2,3 },{ 103,312,2,3 },{ 106,312,2,3 },{ 111,312,1,3 },{ 113,312,2,3 },
            { 123,312,2,3 },{ 132,312,2,3 },{ 137,312,2,3 },{ 144,312,2,3 },{ 154,312,2,3 },{ 166,312,2,3 },{ 175,312,2,3 },{ 180,312,2,3 },
            { 187,312,2,3 },{ 414,312,2,3 },{ 436,312,2,3 },{ 448,312,2,3 },{ 454,312,2,3 },{ 457,312,2,3 },{ 465,312,2,3 },{ 477,312,2,3 },
            { 489,312,2,3 },{ 500,312,2,3 },{ 509,312,2,3 },{ 514,312,2,3 },{ 521,312,2,3 },{ 531,312,2,3 },{ 543,312,2,3 },{ 552,312,2,3 },
            { 557,312,2,3 },{ 564,312,2,3 },{ 34,313,2,3 },{ 42,313,5,3 },{ 63,313,2,3 },{ 73,313,2,3 },{ 78,313,2,3 },{ 85,313,2,3 },
            { 89,313,3,3 },{ 97,313,2,3 },{ 104,313,1,3 },{ 106,313,2,3 },{ 111,313,4,3 },{ 123,313,3,3 },{ 131,313,2,3 },{ 137,313,2,3 },
            { 144,313,2,3 },{ 154,313,2,3 },{ 166,313,3,3 },{ 174,313,2,3 },{ 180,313,2,3 },{ 187,313,2,3 },{ 414,313,2,3 },{ 436,313,3,3 },
            { 448,313,2,3 },{ 454,313,2,3 },{ 457,313,2,3 },{ 465,313,2,3 },{ 470,313,2,3 },{ 478,313,1,3 },{ 482,313,2,3 },{ 490,313,1,3 },
            { 500,313,3,3 },{ 508,313,2,3 },{ 514,313,2,3 },{ 521,313,2,3 },{ 531,313,2,3 },{ 543,313,3,3 },{ 551,313,2,3 },{ 557,313,2,3 },
            { 564,313,2,3 },{ 34,314,2,3 },{ 43,314,4,3 },{ 63,314,3,3 },{ 72,314,2,3 },{ 78,314,2,3 },{ 85,314,2,3 },{ 90,314,3,3 },
            { 96,314,3,3 },{ 104,314,3,3 },{ 111,314,3,3 },{ 124,314,3,3 },{ 130,314,3,3 },{ 137,314,2,3 },{ 144,314,2,3 },{ 154,314,1,3 },
            { 167,314,3,3 },{ 173,314,3,3 },{ 180,314,2,3 },{ 187,314,2,3 },{ 414,314,2,3 },{ 437,314,3,3 },{ 446,314,4,3 },{ 454,314,2,3 },
            { 457,314,3,3 },{ 464,314,3,3 },{ 470,314,3,3 },{ 477,314,2,3 },{ 482,314,3,3 },{ 489,314,2,3 },{ 501,314,3,3 },{ 507,314,3,3 },
            { 514,314,2,3 },{ 521,314,2,3 },{ 531,314,1,3 },{ 544,314,3,3 },{ 550,314,3,3 },{ 557,314,2,3 },{ 564,314,2,3 },{ 34,315,2,3 },
            { 44,315,3,3 },{ 64,315,9,3 },{ 78,315,2,3 },{ 85,315,2,3 },{ 91,315,7,3 },{ 104,315,3,3 },{ 111,315,3,3 },{ 125,315,7,3 },
            { 137,315,2,3 },{ 144,315,2,3 },{ 154,315,1,3 },{ 168,315,7,3 },{ 180,315,2,3 },{ 187,315,2,3 },{ 414,315,2,3 },{ 438,315,11,3 },
            { 454,315,2,3 },{ 458,315,9,3 },{ 471,315,7,3 },{ 483,315,7,3 },{ 502,315,7,3 },{ 514,315,2,3 },{ 521,315,2,3 },{ 531,315,1,3 },
            { 545,315,7,3 },{ 557,315,2,3 },{ 564,315,2,3 },{ 34,316,2,3 },{ 44,316,3,3 },{ 66,316,6,3 },{ 78,316,2,3 },{ 85,316,2,3 },
            { 92,316,5,3 },{ 105,316,2,3 },{ 111,316,3,3 },{ 126,316,5,3 },{ 137,316,2,3 },{ 144,316,2,3 },{ 153,316,2,3 },{ 169,316,5,3 },
            { 180,316,2,3 },{ 187,316,2,3 },{ 414,316,2,3 },{ 441,316,5,3 },{ 454,316,2,3 },{ 459,316,4,3 },{ 466,316,2,3 },{ 472,316,5,3 },
            { 484,316,5,3 },{ 503,316,5,3 },{ 514,316,2,3 },{ 521,316,2,3 },{ 530,316,2,3 },{ 546,316,5,3 },{ 557,316,2,3 },{ 564,316,2,3 },
            { 38,347,6,3 },{ 67,347,5,3 },{ 125,347,1,3 },{ 149,347,2,3 },{ 154,347,2,3 },{ 165,347,2,3 },{ 410,347,4,3 },{ 421,347,4,3 },
            { 444,347,6,3 },{ 458,347,2,3 },{ 555,347,2,3 },{ 561,347,1,3 },{ 36,348,10,3 },{ 65,348,9,3 },{ 125,348,1,3 },{ 149,348,2,3 },
            { 154,348,2,3 },{ 165,348,2,3 },{ 410,348,4,3 },{ 421,348,4,3 },{ 442,348,10,3 },{ 458,348,2,3 },{ 555,348,2,3 },{ 560,348,2,3 },
            { 35,349,3,3 },{ 44,349,3,3 },{ 64,349,3,3 },{ 72,349,3,3 },{ 125,349,1,3 },{ 154,349,2,3 },{ 165,349,2,3 },{ 410,349,1,3 },
            { 423,349,2,3 },{ 441,349,3,3 },{ 450,349,3,3 },{ 458,349,2,3 },{ 560,349,2,3 },{ 34,350,3,3 },{ 45,350,3,3 },{ 64,350,2,3 },
            { 73,350,2,3 },{ 125,350,1,3 },{ 154,350,2,3 },{ 165,350,2,3 },{ 410,350,1,3 },{ 423,350,2,3 },{ 440,350,3,3 },{ 451,350,3,3 },
            { 458,350,2,3 },{ 560,350,2,3 },{ 34,351,2,3 },{ 46,351,2,3 },{ 64,351,2,3 },{ 74,351,2,3 },{ 79,351,1,3 },{ 82,351,4,3 },
            { 93,351,5,3 },{ 102,351,2,3 },{ 109,351,2,3 },{ 116,351,2,3 },{ 125,351,1,3 },{ 128,351,4,3 },{ 137,351,2,3 },{ 144,351,2,3 },
            { 149,351,2,3 },{ 154,351,2,3 },{ 160,351,4,3 },{ 165,351,2,3 },{ 170,351,2,3 },{ 177,351,2,3 },{ 182,351,1,3 },{ 185,351,4,3 },
            { 410,351,1,3 },{ 423,351,2,3 },{ 440,351,2,3 },{ 452,351,2,3 },{ 458,351,2,3 },{ 464,351,5,3 },{ 476,351,5,3 },{ 488,351,5,3 },
            { 507,351,5,3 },{ 518,351,1,3 },{ 521,351,4,3 },{ 532,351,5,3 },{ 545,351,5,3 },{ 555,351,2,3 },{ 558,351,6,3 },{ 565,351,2,3 },
            { 573,351,2,3 },{ 34,352,2,3 },{ 64,352,2,3 },{ 79,352,8,3 },{ 92,352,7,3 },{ 103,352,1,3 },{ 109,352,3,3 },{ 116,352,2,3 },
            { 125,352,8,3 },{ 137,352,2,3 },{ 144,352,2,3 },{ 149,352,2,3 },{ 154,352,2,3 },{ 159,352,8,3 },{ 170,352,2,3 },{ 177,352,2,3 },
            { 182,352,1,3 },{ 184,352,6,3 },{ 410,352,1,3 },{ 423,352,2,3 },{ 440,352,2,3 },{ 458,352,2,3 },{ 462,352,8,3 },{ 475,352,7,3 },
            { 487,352,7,3 },{ 506,352,7,3 },{ 518,352,1,3 },{ 520,352,6,3 },{ 530,352,8,3 },{ 544,352,7,3 },{ 555,352,2,3 },{ 558,352,6,3 },
            { 565,352,2,3 },{ 573,352,2,3 },{ 33,353,2,3 },{ 64,353,3,3 },{ 79,353,3,3 },{ 85,353,3,3 },{ 91,353,3,3 },{ 97,353,3,3 },
            { 103,353,2,3 },{ 109,353,3,3 },{ 116,353,2,3 },{ 125,353,3,3 },{ 131,353,3,3 },{ 137,353,2,3 },{ 144,353,2,3 },{ 149,353,2,3 },
            { 154,353,2,3 },{ 158,353,3,3 },{ 164,353,3,3 },{ 170,353,2,3 },{ 177,353,2,3 },{ 182,353,3,3 },{ 188,353,3,3 },{ 410,353,1,3 },
            { 423,353,2,3 },{ 439,353,2,3 },{ 458,353,2,3 },{ 462,353,2,3 },{ 469,353,2,3 },{ 474,353,2,3 },{ 480,353,3,3 },{ 486,353,2,3 },
            { 492,353,3,3 },{ 505,353,3,3 },{ 511,353,3,3 },{ 518,353,3,3 },{ 524,353,3,3 },{ 530,353,2,3 },{ 537,353,2,3 },{ 543,353,3,3 },
            { 549,353,3,3 },{ 555,353,2,3 },{ 560,353,2,3 },{ 566,353,1,3 },{ 572,353,2,3 },{ 33,354,2,3 },{ 65,354,6,3 },{ 79,354,2,3 },
            { 86,354,2,3 },{ 90,354,3,3 },{ 98,354,2,3 },{ 103,354,2,3 },{ 108,354,4,3 },{ 115,354,2,3 },{ 125,354,2,3 },{ 132,354,2,3 },
            { 137,354,2,3 },{ 144,354,2,3 },{ 149,354,2,3 },{ 154,354,2,3 },{ 158,354,2,3 },{ 165,354,2,3 },{ 170,354,2,3 },{ 177,354,2,3 },
            { 182,354,2,3 },{ 189,354,2,3 },{ 410,354,1,3 },{ 423,354,2,3 },{ 439,354,2,3 },{ 458,354,2,3 },{ 461,354,2,3 },{ 469,354,2,3 },
            { 474,354,2,3 },{ 486,354,2,3 },{ 504,354,3,3 },{ 512,354,2,3 },{ 518,354,2,3 },{ 525,354,2,3 },{ 529,354,2,3 },{ 537,354,2,3 },
            { 542,354,3,3 },{ 550,354,2,3 },{ 555,354,2,3 },{ 560,354,2,3 },{ 566,354,2,3 },{ 572,354,2,3 },{ 33,355,2,3 },{ 42,355,6,3 },
            { 67,355,7,3 },{ 79,355,2,3 },{ 86,355,2,3 },{ 90,355,2,3 },{ 99,355,2,3 },{ 103,355,2,3 },{ 108,355,2,3 },{ 111,355,1,3 },
            { 115,355,2,3 },{ 125,355,2,3 },{ 133,355,2,3 },{ 137,355,2,3 },{ 144,355,2,3 },{ 149,355,2,3 },{ 154,355,2,3 },{ 157,355,2,3 },
            { 165,355,2,3 },{ 170,355,2,3 },{ 177,355,2,3 },{ 182,355,2,3 },{ 190,355,2,3 },{ 410,355,1,3 },{ 423,355,2,3 },{ 439,355,2,3 },
            { 448,355,6,3 },{ 458,355,2,3 },{ 468,355,3,3 },{ 474,355,3,3 },{ 486,355,3,3 },{ 504,355,2,3 },{ 513,355,2,3 },{ 518,355,2,3 },
            { 526,355,2,3 },{ 536,355,3,3 },{ 542,355,2,3 },{ 555,355,2,3 },{ 560,355,2,3 },{ 566,355,2,3 },{ 572,355,2,3 },{ 33,356,2,3 },
            { 42,356,6,3 },{ 71,356,4,3 },{ 79,356,2,3 },{ 86,356,2,3 },{ 90,356,2,3 },{ 99,356,2,3 },{ 104,356,1,3 },{ 108,356,2,3 },
            { 111,356,2,3 },{ 115,356,2,3 },{ 125,356,1,3 },{ 133,356,2,3 },{ 137,356,2,3 },{ 144,356,2,3 },{ 149,356,2,3 },{ 154,356,2,3 },
            { 157,356,2,3 },{ 165,356,2,3 },{ 170,356,2,3 },{ 177,356,2,3 },{ 182,356,1,3 },{ 190,356,2,3 },{ 410,356,1,3 },{ 423,356,2,3 },
            { 439,356,2,3 },{ 448,356,6,3 },{ 458,356,2,3 },{ 463,356,8,3 },{ 475,356,5,3 },{ 487,356,5,3 },{ 504,356,2,3 },{ 513,356,2,3 },
            { 518,356,1,3 },{ 526,356,2,3 },{ 531,356,8,3 },{ 542,356,2,3 },{ 555,356,2,3 },{ 560,356,2,3 },{ 567,356,1,3 },{ 571,356,2,3 },
            { 33,357,2,3 },{ 46,357,2,3 },{ 73,357,3,3 },{ 79,357,2,3 },{ 86,357,2,3 },{ 90,357,2,3 },{ 99,357,2,3 },{ 104,357,2,3 },
            { 108,357,1,3 },{ 111,357,2,3 },{ 115,357,1,3 },{ 125,357,1,3 },{ 133,357,2,3 },{ 137,357,2,3 },{ 144,357,2,3 },{ 149,357,2,3 },
            { 154,357,2,3 },{ 157,357,2,3 },{ 165,357,2,3 },{ 170,357,2,3 },{ 177,357,2,3 },{ 182,357,1,3 },{ 190,357,2,3 },{ 410,357,1,3 },
            { 423,357,2,3 },{ 439,357,2,3 },{ 452,357,2,3 },{ 458,357,2,3 },{ 462,357,5,3 },{ 469,357,2,3 },{ 476,357,6,3 },{ 488,357,6,3 },
            { 504,357,2,3 },{ 513,357,2,3 },{ 518,357,1,3 },{ 526,357,2,3 },{ 530,357,5,3 },{ 537,357,2,3 },{ 542,357,2,3 },{ 555,357,2,3 },
            { 560,357,2,3 },{ 567,357,2,3 },{ 571,357,2,3 },{ 34,358,1,3 },{ 46,358,2,3 },{ 63,358,2,3 },{ 74,358,2,3 },{ 79,358,2,3 },
            { 86,358,2,3 },{ 90,358,2,3 },{ 99,358,2,3 },{ 104,358,2,3 },{ 108,358,1,3 },{ 111,358,2,3 },{ 114,358,2,3 },{ 125,358,1,3 },
            { 133,358,2,3 },{ 137,358,2,3 },{ 144,358,2,3 },{ 149,358,2,3 },{ 154,358,2,3 },{ 157,358,2,3 },{ 165,358,2,3 },{ 170,358,2,3 },
            { 177,358,2,3 },{ 182,358,1,3 },{ 190,358,2,3 },{ 410,358,1,3 },{ 423,358,2,3 },{ 440,358,1,3 },{ 452,358,2,3 },{ 458,358,2,3 },
            { 461,358,3,3 },{ 469,358,2,3 },{ 479,358,4,3 },{ 491,358,4,3 },{ 504,358,2,3 },{ 513,358,2,3 },{ 518,358,1,3 },{ 526,358,2,3 },
            { 529,358,3,3 },{ 537,358,2,3 },{ 542,358,2,3 },{ 555,358,2,3 },{ 560,358,2,3 },{ 567,358,2,3 },{ 571,358,2,3 },{ 34,359,2,3 },
            { 46,359,2,3 },{ 63,359,2,3 },{ 74,359,2,3 },{ 79,359,2,3 },{ 86,359,2,3 },{ 90,359,2,3 },{ 99,359,2,3 },{ 104,359,2,3 },
            { 107,359,2,3 },{ 112,359,1,3 },{ 114,359,2,3 },{ 125,359,2,3 },{ 133,359,2,3 },{ 137,359,2,3 },{ 144,359,2,3 },{ 149,359,2,3 },
            { 154,359,2,3 },{ 157,359,2,3 },{ 165,359,2,3 },{ 170,359,2,3 },{ 177,359,2,3 },{ 182,359,2,3 },{ 190,359,2,3 },{ 410,359,1,3 },
            { 423,359,2,3 },{ 440,359,2,3 },{ 452,359,2,3 },{ 458,359,2,3 },{ 461,359,2,3 },{ 469,359,2,3 },{ 481,359,2,3 },{ 493,359,2,3 },
            { 504,359,2,3 },{ 513,359,2,3 },{ 518,359,2,3 },{ 526,359,2,3 },{ 529,359,2,3 },{ 537,359,2,3 },{ 542,359,2,3 },{ 555,359,2,3 },
            { 560,359,2,3 },{ 568,359,1,3 },{ 570,359,2,3 },{ 34,360,3,3 },{ 46,360,2,3 },{ 64,360,2,3 },{ 74,360,2,3 },{ 79,360,2,3 },
            { 86,360,2,3 },{ 90,360,3,3 },{ 98,360,2,3 },{ 105,360,1,3 },{ 107,360,2,3 },{ 112,360,4,3 },{ 125,360,2,3 },{ 132,360,2,3 },
            { 137,360,2,3 },{ 144,360,2,3 },{ 149,360,2,3 },{ 154,360,2,3 },{ 158,360,2,3 },{ 165,360,2,3 },{ 170,360,2,3 },{ 177,360,2,3 },
            { 182,360,2,3 },{ 189,360,2,3 },{ 410,360,1,3 },{ 423,360,2,3 },{ 440,360,3,3 },{ 452,360,2,3 },{ 458,360,2,3 },{ 461,360,2,3 },
            { 469,360,2,3 },{ 474,360,2,3 },{ 482,360,1,3 },{ 486,360,2,3 },{ 494,360,1,3 },{ 504,360,3,3 },{ 512,360,2,3 },{ 518,360,2,3 },
            { 525,360,2,3 },{ 529,360,2,3 },{ 537,360,2,3 },{ 542,360,3,3 },{ 550,360,2,3 },{ 555,360,2,3 },{ 560,360,2,3 },{ 568,360,4,3 },
            { 35,361,3,3 },{ 44,361,4,3 },{ 64,361,3,3 },{ 73,361,2,3 },{ 79,361,2,3 },{ 86,361,2,3 },{ 91,361,3,3 },{ 97,361,3,3 },
            { 105,361,3,3 },{ 112,361,3,3 },{ 125,361,3,3 },{ 131,361,3,3 },{ 137,361,3,3 },{ 143,361,3,3 },{ 149,361,2,3 },{ 154,361,2,3 },
            { 158,361,3,3 },{ 164,361,3,3 },{ 170,361,3,3 },{ 176,361,3,3 },{ 182,361,3,3 },{ 188,361,3,3 },{ 410,361,1,3 },{ 423,361,2,3 },
            { 441,361,3,3 },{ 450,361,4,3 },{ 458,361,2,3 },{ 461,361,3,3 },{ 468,361,3,3 },{ 474,361,3,3 },{ 481,361,2,3 },{ 486,361,3,3 },
            { 493,361,2,3 },{ 505,361,3,3 },{ 511,361,3,3 },{ 518,361,3,3 },{ 524,361,3,3 },{ 529,361,3,3 },{ 536,361,3,3 },{ 543,361,2,3 },
            { 549,361,3,3 },{ 555,361,2,3 },{ 560,361,2,3 },{ 568,361,4,3 },{ 36,362,11,3 },{ 65,362,9,3 },{ 79,362,2,3 },{ 86,362,2,3 },
            { 92,362,7,3 },{ 105,362,3,3 },{ 112,362,3,3 },{ 125,362,8,3 },{ 137,362,9,3 },{ 149,362,2,3 },{ 154,362,2,3 },{ 159,362,8,3 },
            { 170,362,9,3 },{ 182,362,8,3 },{ 410,362,1,3 },{ 423,362,2,3 },{ 442,362,11,3 },{ 458,362,2,3 },{ 462,362,9,3 },{ 475,362,7,3 },
            { 487,362,7,3 },{ 506,362,7,3 },{ 518,362,8,3 },{ 530,362,9,3 },{ 544,362,7,3 },{ 555,362,2,3 },{ 560,362,4,3 },{ 569,362,2,3 },
            { 39,363,5,3 },{ 67,363,6,3 },{ 79,363,2,3 },{ 86,363,2,3 },{ 93,363,5,3 },{ 106,363,2,3 },{ 112,363,3,3 },{ 125,363,1,3 },
            { 128,363,4,3 },{ 139,363,3,3 },{ 144,363,2,3 },{ 149,363,2,3 },{ 154,363,2,3 },{ 160,363,4,3 },{ 165,363,2,3 },{ 172,363,3,3 },
            { 177,363,2,3 },{ 182,363,1,3 },{ 185,363,4,3 },{ 410,363,1,3 },{ 423,363,2,3 },{ 445,363,5,3 },{ 458,363,2,3 },{ 463,363,4,3 },
            { 470,363,2,3 },{ 476,363,5,3 },{ 488,363,5,3 },{ 507,363,5,3 },{ 518,363,1,3 },{ 521,363,4,3 },{ 531,363,4,3 },{ 538,363,2,3 },
            { 545,363,5,3 },{ 555,363,2,3 },{ 561,363,3,3 },{ 569,363,2,3 },{ 182,364,1,3 },{ 410,364,1,3 },{ 423,364,2,3 },{ 518,364,1,3 },
            { 569,364,2,3 },{ 182,365,1,3 },{ 410,365,1,3 },{ 423,365,2,3 },{ 518,365,1,3 },{ 568,365,2,3 },{ 182,366,1,3 },{ 410,366,1,3 },
            { 423,366,2,3 },{ 518,366,1,3 },{ 568,366,2,3 },{ 182,367,1,3 },{ 410,367,4,3 },{ 421,367,4,3 },{ 518,367,1,3 },{ 565,367,4,3 },
            { 182,368,1,3 },{ 410,368,4,3 },{ 421,368,4,3 },{ 518,368,1,3 },{ 566,368,2,3 },{ 34,394,2,3 },{ 47,394,2,3 },{ 65,394,2,3 },
            { 78,394,2,3 },{ 108,394,2,3 },{ 165,394,1,3 },{ 188,394,4,3 },{ 195,394,4,3 },{ 410,394,11,3 },{ 426,394,5,3 },{ 452,394,5,3 },
            { 554,394,2,3 },{ 34,395,3,3 },{ 46,395,3,3 },{ 65,395,3,3 },{ 77,395,3,3 },{ 108,395,2,3 },{ 164,395,2,3 },{ 187,395,5,3 },
            { 194,395,5,3 },{ 410,395,11,3 },{ 425,395,7,3 },{ 450,395,9,3 },{ 554,395,2,3 },{ 34,396,4,3 },{ 45,396,4,3 },{ 65,396,4,3 },
            { 76,396,4,3 },{ 164,396,2,3 },{ 187,396,2,3 },{ 194,396,2,3 },{ 410,396,2,3 },{ 424,396,3,3 },{ 430,396,3,3 },{ 449,396,3,3 },
            { 457,396,3,3 },{ 34,397,4,3 },{ 45,397,4,3 },{ 65,397,4,3 },{ 76,397,4,3 },{ 164,397,1,3 },{ 187,397,2,3 },{ 194,397,2,3 },
            { 410,397,2,3 },{ 424,397,2,3 },{ 431,397,2,3 },{ 449,397,2,3 },{ 458,397,2,3 },{ 34,398,2,3 },{ 37,398,1,3 },{ 45,398,1,3 },
            { 47,398,2,3 },{ 65,398,2,3 },{ 68,398,1,3 },{ 76,398,1,3 },{ 78,398,2,3 },{ 84,398,2,3 },{ 91,398,2,3 },{ 97,398,5,3 },
            { 108,398,2,3 },{ 115,398,5,3 },{ 133,398,5,3 },{ 144,398,1,3 },{ 147,398,4,3 },{ 164,398,1,3 },{ 176,398,5,3 },{ 185,398,6,3 },
            { 192,398,6,3 },{ 410,398,2,3 },{ 423,398,2,3 },{ 449,398,2,3 },{ 459,398,2,3 },{ 464,398,1,3 },{ 467,398,4,3 },{ 478,398,5,3 },
            { 487,398,2,3 },{ 494,398,2,3 },{ 501,398,2,3 },{ 510,398,1,3 },{ 513,398,4,3 },{ 522,398,1,3 },{ 525,398,2,3 },{ 532,398,5,3 },
            { 542,398,1,3 },{ 550,398,2,3 },{ 554,398,2,3 },{ 561,398,5,3 },{ 570,398,2,3 },{ 577,398,2,3 },{ 584,398,2,3 },{ 34,399,2,3 },
            { 37,399,2,3 },{ 44,399,2,3 },{ 47,399,2,3 },{ 65,399,2,3 },{ 68,399,2,3 },{ 75,399,2,3 },{ 78,399,2,3 },{ 84,399,2,3 },
            { 91,399,2,3 },{ 96,399,7,3 },{ 108,399,2,3 },{ 114,399,7,3 },{ 132,399,7,3 },{ 144,399,8,3 },{ 163,399,2,3 },{ 175,399,7,3 },
            { 185,399,6,3 },{ 192,399,6,3 },{ 410,399,2,3 },{ 423,399,2,3 },{ 449,399,2,3 },{ 464,399,8,3 },{ 477,399,7,3 },{ 488,399,1,3 },
            { 494,399,3,3 },{ 501,399,2,3 },{ 510,399,1,3 },{ 512,399,6,3 },{ 522,399,5,3 },{ 531,399,7,3 },{ 542,399,2,3 },{ 550,399,2,3 },
            { 554,399,2,3 },{ 560,399,7,3 },{ 571,399,1,3 },{ 577,399,3,3 },{ 584,399,2,3 },{ 34,400,2,3 },{ 37,400,2,3 },{ 44,400,2,3 },
            { 47,400,2,3 },{ 65,400,2,3 },{ 68,400,2,3 },{ 75,400,2,3 },{ 78,400,2,3 },{ 84,400,2,3 },{ 91,400,2,3 },{ 95,400,2,3 },
            { 101,400,3,3 },{ 108,400,2,3 },{ 113,400,3,3 },{ 119,400,3,3 },{ 131,400,3,3 },{ 137,400,3,3 },{ 144,400,3,3 },{ 150,400,3,3 },
            { 163,400,1,3 },{ 174,400,3,3 },{ 180,400,3,3 },{ 187,400,2,3 },{ 194,400,2,3 },{ 410,400,2,3 },{ 423,400,2,3 },{ 427,400,4,3 },
            { 449,400,3,3 },{ 464,400,3,3 },{ 470,400,3,3 },{ 476,400,3,3 },{ 482,400,3,3 },{ 488,400,2,3 },{ 494,400,3,3 },{ 501,400,2,3 },
            { 510,400,3,3 },{ 516,400,3,3 },{ 522,400,3,3 },{ 530,400,2,3 },{ 536,400,3,3 },{ 542,400,2,3 },{ 549,400,2,3 },{ 554,400,2,3 },
            { 559,400,2,3 },{ 565,400,3,3 },{ 571,400,2,3 },{ 577,400,3,3 },{ 584,400,2,3 },{ 34,401,2,3 },{ 38,401,1,3 },{ 44,401,1,3 },
            { 47,401,2,3 },{ 65,401,2,3 },{ 69,401,1,3 },{ 75,401,1,3 },{ 78,401,2,3 },{ 84,401,2,3 },{ 91,401,2,3 },{ 95,401,2,3 },
            { 108,401,2,3 },{ 112,401,3,3 },{ 120,401,2,3 },{ 130,401,3,3 },{ 138,401,2,3 },{ 144,401,2,3 },{ 151,401,2,3 },{ 163,401,1,3 },
            { 173,401,3,3 },{ 181,401,2,3 },{ 187,401,2,3 },{ 194,401,2,3 },{ 410,401,10,3 },{ 423,401,9,3 },{ 450,401,6,3 },{ 464,401,2,3 },
            { 471,401,2,3 },{ 475,401,3,3 },{ 483,401,2,3 },{ 488,401,2,3 },{ 493,401,4,3 },{ 500,401,2,3 },{ 510,401,2,3 },{ 517,401,2,3 },
            { 522,401,2,3 },{ 530,401,2,3 },{ 537,401,2,3 },{ 543,401,1,3 },{ 549,401,2,3 },{ 554,401,2,3 },{ 559,401,2,3 },{ 566,401,2,3 },
            { 571,401,2,3 },{ 576,401,4,3 },{ 583,401,2,3 },{ 34,402,2,3 },{ 38,402,2,3 },{ 43,402,2,3 },{ 47,402,2,3 },{ 65,402,2,3 },
            { 69,402,2,3 },{ 74,402,2,3 },{ 78,402,2,3 },{ 84,402,2,3 },{ 91,402,2,3 },{ 95,402,3,3 },{ 108,402,2,3 },{ 112,402,2,3 },
            { 130,402,2,3 },{ 139,402,2,3 },{ 144,402,2,3 },{ 151,402,2,3 },{ 162,402,2,3 },{ 173,402,2,3 },{ 182,402,2,3 },{ 187,402,2,3 },
            { 194,402,2,3 },{ 410,402,10,3 },{ 423,402,3,3 },{ 430,402,3,3 },{ 452,402,7,3 },{ 464,402,2,3 },{ 471,402,2,3 },{ 475,402,2,3 },
            { 484,402,2,3 },{ 488,402,2,3 },{ 493,402,2,3 },{ 496,402,1,3 },{ 500,402,2,3 },{ 510,402,2,3 },{ 518,402,2,3 },{ 522,402,2,3 },
            { 529,402,2,3 },{ 538,402,2,3 },{ 543,402,2,3 },{ 549,402,2,3 },{ 554,402,2,3 },{ 558,402,2,3 },{ 567,402,2,3 },{ 571,402,2,3 },
            { 576,402,2,3 },{ 579,402,1,3 },{ 583,402,2,3 },{ 34,403,2,3 },{ 38,403,2,3 },{ 43,403,2,3 },{ 47,403,2,3 },{ 65,403,2,3 },
            { 69,403,2,3 },{ 74,403,2,3 },{ 78,403,2,3 },{ 84,403,2,3 },{ 91,403,2,3 },{ 96,403,5,3 },{ 108,403,2,3 },{ 112,403,2,3 },
            { 130,403,2,3 },{ 139,403,2,3 },{ 144,403,2,3 },{ 151,403,2,3 },{ 162,403,2,3 },{ 173,403,2,3 },{ 182,403,2,3 },{ 187,403,2,3 },
            { 194,403,2,3 },{ 410,403,2,3 },{ 423,403,2,3 },{ 431,403,2,3 },{ 456,403,4,3 },{ 464,403,2,3 },{ 471,403,2,3 },{ 475,403,2,3 },
            { 484,403,2,3 },{ 489,403,1,3 },{ 493,403,2,3 },{ 496,403,2,3 },{ 500,403,2,3 },{ 510,403,1,3 },{ 518,403,2,3 },{ 522,403,2,3 },
            { 529,403,11,3 },{ 543,403,2,3 },{ 548,403,2,3 },{ 554,403,2,3 },{ 558,403,11,3 },{ 572,403,1,3 },{ 576,403,2,3 },{ 579,403,2,3 },
            { 583,403,2,3 },{ 34,404,2,3 },{ 38,404,2,3 },{ 43,404,1,3 },{ 47,404,2,3 },{ 65,404,2,3 },{ 69,404,2,3 },{ 74,404,1,3 },
            { 78,404,2,3 },{ 84,404,2,3 },{ 91,404,2,3 },{ 97,404,6,3 },{ 108,404,2,3 },{ 112,404,2,3 },{ 130,404,2,3 },{ 139,404,2,3 },
            { 144,404,2,3 },{ 151,404,2,3 },{ 162,404,1,3 },{ 173,404,2,3 },{ 182,404,2,3 },{ 187,404,2,3 },{ 194,404,2,3 },{ 410,404,2,3 },
            { 423,404,2,3 },{ 432,404,2,3 },{ 458,404,3,3 },{ 464,404,2,3 },{ 471,404,2,3 },{ 475,404,2,3 },{ 484,404,2,3 },{ 489,404,2,3 },
            { 493,404,1,3 },{ 496,404,2,3 },{ 500,404,1,3 },{ 510,404,1,3 },{ 518,404,2,3 },{ 522,404,2,3 },{ 529,404,11,3 },{ 544,404,1,3 },
            { 548,404,2,3 },{ 554,404,2,3 },{ 558,404,11,3 },{ 572,404,2,3 },{ 576,404,1,3 },{ 579,404,2,3 },{ 583,404,1,3 },{ 34,405,2,3 },
            { 39,405,2,3 },{ 42,405,2,3 },{ 47,405,2,3 },{ 65,405,2,3 },{ 70,405,2,3 },{ 73,405,2,3 },{ 78,405,2,3 },{ 84,405,2,3 },
            { 91,405,2,3 },{ 100,405,4,3 },{ 108,405,2,3 },{ 112,405,2,3 },{ 130,405,2,3 },{ 139,405,2,3 },{ 144,405,2,3 },{ 151,405,2,3 },
            { 162,405,1,3 },{ 173,405,2,3 },{ 182,405,2,3 },{ 187,405,2,3 },{ 194,405,2,3 },{ 410,405,2,3 },{ 423,405,2,3 },{ 432,405,2,3 },
            { 448,405,2,3 },{ 459,405,2,3 },{ 464,405,2,3 },{ 471,405,2,3 },{ 475,405,2,3 },{ 484,405,2,3 },{ 489,405,2,3 },{ 493,405,1,3 },
            { 496,405,2,3 },{ 499,405,2,3 },{ 510,405,1,3 },{ 518,405,2,3 },{ 522,405,2,3 },{ 529,405,2,3 },{ 544,405,2,3 },{ 548,405,2,3 },
            { 554,405,2,3 },{ 558,405,2,3 },{ 572,405,2,3 },{ 576,405,1,3 },{ 579,405,2,3 },{ 582,405,2,3 },{ 34,406,2,3 },{ 39,406,2,3 },
            { 42,406,2,3 },{ 47,406,2,3 },{ 65,406,2,3 },{ 70,406,2,3 },{ 73,406,2,3 },{ 78,406,2,3 },{ 84,406,2,3 },{ 91,406,2,3 },
            { 102,406,2,3 },{ 108,406,2,3 },{ 112,406,2,3 },{ 130,406,2,3 },{ 139,406,2,3 },{ 144,406,2,3 },{ 151,406,2,3 },{ 161,406,2,3 },
            { 173,406,2,3 },{ 182,406,2,3 },{ 187,406,2,3 },{ 194,406,2,3 },{ 410,406,2,3 },{ 423,406,2,3 },{ 432,406,2,3 },{ 448,406,2,3 },
            { 459,406,2,3 },{ 464,406,2,3 },{ 471,406,2,3 },{ 475,406,2,3 },{ 484,406,2,3 },{ 489,406,2,3 },{ 492,406,2,3 },{ 497,406,1,3 },
            { 499,406,2,3 },{ 510,406,2,3 },{ 518,406,2,3 },{ 522,406,2,3 },{ 529,406,2,3 },{ 544,406,2,3 },{ 547,406,2,3 },{ 554,406,2,3 },
            { 558,406,2,3 },{ 572,406,2,3 },{ 575,406,2,3 },{ 580,406,1,3 },{ 582,406,2,3 },{ 34,407,2,3 },{ 39,407,4,3 },{ 47,407,2,3 },
            { 65,407,2,3 },{ 70,407,4,3 },{ 78,407,2,3 },{ 84,407,2,3 },{ 91,407,2,3 },{ 95,407,2,3 },{ 103,407,1,3 },{ 108,407,2,3 },
            { 112,407,3,3 },{ 120,407,2,3 },{ 130,407,3,3 },{ 138,407,2,3 },{ 144,407,2,3 },{ 151,407,2,3 },{ 161,407,2,3 },{ 173,407,3,3 },
            { 181,407,2,3 },{ 187,407,2,3 },{ 194,407,2,3 },{ 410,407,2,3 },{ 423,407,3,3 },{ 431,407,2,3 },{ 449,407,2,3 },{ 459,407,2,3 },
            { 464,407,2,3 },{ 471,407,2,3 },{ 475,407,3,3 },{ 483,407,2,3 },{ 490,407,1,3 },{ 492,407,2,3 },{ 497,407,4,3 },{ 510,407,2,3 },
            { 517,407,2,3 },{ 522,407,2,3 },{ 530,407,2,3 },{ 538,407,2,3 },{ 545,407,1,3 },{ 547,407,2,3 },{ 554,407,2,3 },{ 559,407,2,3 },
            { 567,407,2,3 },{ 573,407,1,3 },{ 575,407,2,3 },{ 580,407,4,3 },{ 34,408,2,3 },{ 40,408,3,3 },{ 47,408,2,3 },{ 65,408,2,3 },
            { 71,408,3,3 },{ 78,408,2,3 },{ 84,408,3,3 },{ 90,408,3,3 },{ 95,408,3,3 },{ 102,408,2,3 },{ 108,408,2,3 },{ 113,408,2,3 },
            { 119,408,3,3 },{ 131,408,3,3 },{ 137,408,3,3 },{ 144,408,2,3 },{ 151,408,2,3 },{ 161,408,1,3 },{ 174,408,3,3 },{ 180,408,3,3 },
            { 187,408,2,3 },{ 194,408,2,3 },{ 410,408,2,3 },{ 424,408,3,3 },{ 430,408,3,3 },{ 449,408,3,3 },{ 458,408,2,3 },{ 464,408,2,3 },
            { 471,408,2,3 },{ 476,408,3,3 },{ 482,408,3,3 },{ 490,408,3,3 },{ 497,408,3,3 },{ 510,408,3,3 },{ 516,408,3,3 },{ 522,408,2,3 },
            { 530,408,3,3 },{ 537,408,2,3 },{ 545,408,4,3 },{ 554,408,2,3 },{ 559,408,3,3 },{ 566,408,2,3 },{ 573,408,3,3 },{ 580,408,3,3 },
            { 34,409,2,3 },{ 40,409,3,3 },{ 47,409,2,3 },{ 65,409,2,3 },{ 71,409,3,3 },{ 78,409,2,3 },{ 84,409,9,3 },{ 96,409,7,3 },
            { 108,409,2,3 },{ 114,409,7,3 },{ 132,409,7,3 },{ 144,409,2,3 },{ 151,409,2,3 },{ 161,409,1,3 },{ 175,409,7,3 },{ 187,409,2,3 },
            { 194,409,2,3 },{ 410,409,2,3 },{ 425,409,7,3 },{ 450,409,9,3 },{ 464,409,2,3 },{ 471,409,2,3 },{ 477,409,7,3 },{ 490,409,3,3 },
            { 497,409,3,3 },{ 510,409,8,3 },{ 522,409,2,3 },{ 531,409,7,3 },{ 545,409,3,3 },{ 554,409,2,3 },{ 560,409,7,3 },{ 573,409,3,3 },
            { 580,409,3,3 },{ 34,410,2,3 },{ 40,410,2,3 },{ 47,410,2,3 },{ 65,410,2,3 },{ 71,410,2,3 },{ 78,410,2,3 },{ 86,410,3,3 },
            { 91,410,2,3 },{ 97,410,5,3 },{ 108,410,2,3 },{ 115,410,5,3 },{ 133,410,5,3 },{ 144,410,2,3 },{ 151,410,2,3 },{ 160,410,2,3 },
            { 176,410,5,3 },{ 187,410,2,3 },{ 194,410,2,3 },{ 410,410,2,3 },{ 426,410,5,3 },{ 452,410,6,3 },{ 464,410,2,3 },{ 471,410,2,3 },
            { 478,410,5,3 },{ 491,410,2,3 },{ 497,410,3,3 },{ 510,410,1,3 },{ 513,410,4,3 },{ 522,410,2,3 },{ 532,410,5,3 },{ 546,410,2,3 },
            { 554,410,2,3 },{ 561,410,5,3 },{ 574,410,2,3 },{ 580,410,3,3 },{ 510,411,1,3 },{ 510,412,1,3 },{ 510,413,1,3 },{ 510,414,1,3 },
            { 510,415,1,3 },{ 39,441,1,3 },{ 56,441,1,3 },{ 67,441,5,3 },{ 90,441,9,3 },{ 140,441,1,3 },{ 149,441,2,3 },{ 160,441,2,3 },
            { 166,441,2,3 },{ 183,441,2,3 },{ 196,441,1,3 },{ 410,441,2,3 },{ 423,441,2,3 },{ 441,441,2,3 },{ 454,441,2,3 },{ 484,441,2,3 },
            { 541,441,1,3 },{ 564,441,4,3 },{ 571,441,4,3 },{ 38,442,2,3 },{ 55,442,2,3 },{ 65,442,8,3 },{ 90,442,11,3 },{ 139,442,2,3 },
            { 149,442,3,3 },{ 160,442,2,3 },{ 166,442,2,3 },{ 183,442,2,3 },{ 195,442,2,3 },{ 410,442,3,3 },{ 422,442,3,3 },{ 441,442,3,3 },
            { 453,442,3,3 },{ 484,442,2,3 },{ 540,442,2,3 },{ 563,442,5,3 },{ 570,442,5,3 },{ 37,443,3,3 },{ 55,443,2,3 },{ 65,443,2,3 },
            { 71,443,3,3 },{ 90,443,2,3 },{ 99,443,3,3 },{ 139,443,2,3 },{ 149,443,4,3 },{ 160,443,2,3 },{ 183,443,2,3 },{ 195,443,2,3 },
            { 410,443,4,3 },{ 421,443,4,3 },{ 441,443,4,3 },{ 452,443,4,3 },{ 540,443,2,3 },{ 563,443,2,3 },{ 570,443,2,3 },{ 36,444,4,3 },
            { 55,444,1,3 },{ 64,444,2,3 },{ 72,444,2,3 },{ 90,444,2,3 },{ 100,444,3,3 },{ 139,444,1,3 },{ 149,444,4,3 },{ 160,444,2,3 },
            { 183,444,2,3 },{ 195,444,2,3 },{ 410,444,4,3 },{ 421,444,4,3 },{ 441,444,4,3 },{ 452,444,4,3 },{ 540,444,1,3 },{ 563,444,2,3 },
            { 570,444,2,3 },{ 35,445,2,3 },{ 39,445,1,3 },{ 55,445,1,3 },{ 64,445,2,3 },{ 72,445,2,3 },{ 90,445,2,3 },{ 101,445,2,3 },
            { 109,445,5,3 },{ 119,445,2,3 },{ 127,445,2,3 },{ 139,445,1,3 },{ 149,445,2,3 },{ 152,445,2,3 },{ 160,445,2,3 },{ 166,445,2,3 },
            { 173,445,3,3 },{ 178,445,2,3 },{ 183,445,2,3 },{ 186,445,4,3 },{ 193,445,6,3 },{ 410,445,2,3 },{ 413,445,1,3 },{ 421,445,1,3 },
            { 423,445,2,3 },{ 441,445,2,3 },{ 444,445,1,3 },{ 452,445,1,3 },{ 454,445,2,3 },{ 460,445,2,3 },{ 467,445,2,3 },{ 473,445,5,3 },
            { 484,445,2,3 },{ 491,445,5,3 },{ 509,445,5,3 },{ 520,445,1,3 },{ 523,445,4,3 },{ 540,445,1,3 },{ 552,445,5,3 },{ 561,445,6,3 },
            { 568,445,6,3 },{ 35,446,1,3 },{ 39,446,1,3 },{ 54,446,2,3 },{ 72,446,2,3 },{ 90,446,2,3 },{ 101,446,2,3 },{ 107,446,8,3 },
            { 119,446,2,3 },{ 127,446,2,3 },{ 138,446,2,3 },{ 149,446,2,3 },{ 152,446,2,3 },{ 160,446,2,3 },{ 166,446,2,3 },{ 171,446,9,3 },
            { 183,446,8,3 },{ 193,446,6,3 },{ 410,446,2,3 },{ 413,446,2,3 },{ 420,446,2,3 },{ 423,446,2,3 },{ 441,446,2,3 },{ 444,446,2,3 },
            { 451,446,2,3 },{ 454,446,2,3 },{ 460,446,2,3 },{ 467,446,2,3 },{ 472,446,7,3 },{ 484,446,2,3 },{ 490,446,7,3 },{ 508,446,7,3 },
            { 520,446,8,3 },{ 539,446,2,3 },{ 551,446,7,3 },{ 561,446,6,3 },{ 568,446,6,3 },{ 39,447,1,3 },{ 54,447,1,3 },{ 72,447,2,3 },
            { 90,447,2,3 },{ 102,447,1,3 },{ 107,447,2,3 },{ 114,447,2,3 },{ 120,447,1,3 },{ 126,447,2,3 },{ 138,447,1,3 },{ 149,447,2,3 },
            { 153,447,2,3 },{ 160,447,2,3 },{ 166,447,2,3 },{ 171,447,2,3 },{ 177,447,3,3 },{ 183,447,3,3 },{ 189,447,3,3 },{ 195,447,2,3 },
            { 410,447,2,3 },{ 413,447,2,3 },{ 420,447,2,3 },{ 423,447,2,3 },{ 441,447,2,3 },{ 444,447,2,3 },{ 451,447,2,3 },{ 454,447,2,3 },
            { 460,447,2,3 },{ 467,447,2,3 },{ 471,447,2,3 },{ 477,447,3,3 },{ 484,447,2,3 },{ 489,447,3,3 },{ 495,447,3,3 },{ 507,447,3,3 },
            { 513,447,3,3 },{ 520,447,3,3 },{ 526,447,3,3 },{ 539,447,1,3 },{ 550,447,3,3 },{ 556,447,3,3 },{ 563,447,2,3 },{ 570,447,2,3 },
            { 39,448,1,3 },{ 54,448,1,3 },{ 71,448,3,3 },{ 90,448,2,3 },{ 102,448,1,3 },{ 106,448,2,3 },{ 114,448,2,3 },{ 120,448,2,3 },
            { 126,448,2,3 },{ 138,448,1,3 },{ 149,448,2,3 },{ 154,448,2,3 },{ 160,448,2,3 },{ 166,448,2,3 },{ 170,448,2,3 },{ 178,448,2,3 },
            { 183,448,2,3 },{ 190,448,2,3 },{ 195,448,2,3 },{ 410,448,2,3 },{ 414,448,1,3 },{ 420,448,1,3 },{ 423,448,2,3 },{ 441,448,2,3 },
            { 445,448,1,3 },{ 451,448,1,3 },{ 454,448,2,3 },{ 460,448,2,3 },{ 467,448,2,3 },{ 471,448,2,3 },{ 484,448,2,3 },{ 488,448,3,3 },
            { 496,448,2,3 },{ 506,448,3,3 },{ 514,448,2,3 },{ 520,448,2,3 },{ 527,448,2,3 },{ 539,448,1,3 },{ 549,448,3,3 },{ 557,448,2,3 },
            { 563,448,2,3 },{ 570,448,2,3 },{ 39,449,1,3 },{ 53,449,2,3 },{ 71,449,2,3 },{ 90,449,2,3 },{ 102,449,1,3 },{ 113,449,3,3 },
            { 120,449,2,3 },{ 126,449,2,3 },{ 137,449,2,3 },{ 149,449,2,3 },{ 154,449,2,3 },{ 160,449,2,3 },{ 166,449,2,3 },{ 170,449,2,3 },
            { 178,449,2,3 },{ 183,449,2,3 },{ 190,449,2,3 },{ 195,449,2,3 },{ 410,449,2,3 },{ 414,449,2,3 },{ 419,449,2,3 },{ 423,449,2,3 },
            { 441,449,2,3 },{ 445,449,2,3 },{ 450,449,2,3 },{ 454,449,2,3 },{ 460,449,2,3 },{ 467,449,2,3 },{ 471,449,3,3 },{ 484,449,2,3 },
            { 488,449,2,3 },{ 506,449,2,3 },{ 515,449,2,3 },{ 520,449,2,3 },{ 527,449,2,3 },{ 538,449,2,3 },{ 549,449,2,3 },{ 558,449,2,3 },
            { 563,449,2,3 },{ 570,449,2,3 },{ 39,450,1,3 },{ 53,450,2,3 },{ 70,450,2,3 },{ 90,450,2,3 },{ 102,450,1,3 },{ 108,450,8,3 },
            { 121,450,1,3 },{ 125,450,2,3 },{ 137,450,2,3 },{ 149,450,2,3 },{ 155,450,2,3 },{ 160,450,2,3 },{ 166,450,2,3 },{ 170,450,2,3 },
            { 178,450,2,3 },{ 183,450,2,3 },{ 190,450,2,3 },{ 195,450,2,3 },{ 410,450,2,3 },{ 414,450,2,3 },{ 419,450,2,3 },{ 423,450,2,3 },
            { 441,450,2,3 },{ 445,450,2,3 },{ 450,450,2,3 },{ 454,450,2,3 },{ 460,450,2,3 },{ 467,450,2,3 },{ 472,450,5,3 },{ 484,450,2,3 },
            { 488,450,2,3 },{ 506,450,2,3 },{ 515,450,2,3 },{ 520,450,2,3 },{ 527,450,2,3 },{ 538,450,2,3 },{ 549,450,2,3 },{ 558,450,2,3 },
            { 563,450,2,3 },{ 570,450,2,3 },{ 39,451,1,3 },{ 53,451,1,3 },{ 69,451,2,3 },{ 90,451,2,3 },{ 101,451,2,3 },{ 107,451,5,3 },
            { 114,451,2,3 },{ 121,451,2,3 },{ 125,451,2,3 },{ 137,451,1,3 },{ 149,451,2,3 },{ 156,451,2,3 },{ 160,451,2,3 },{ 166,451,2,3 },
            { 170,451,2,3 },{ 178,451,2,3 },{ 183,451,2,3 },{ 190,451,2,3 },{ 195,451,2,3 },{ 410,451,2,3 },{ 414,451,2,3 },{ 419,451,1,3 },
            { 423,451,2,3 },{ 441,451,2,3 },{ 445,451,2,3 },{ 450,451,1,3 },{ 454,451,2,3 },{ 460,451,2,3 },{ 467,451,2,3 },{ 473,451,6,3 },
            { 484,451,2,3 },{ 488,451,2,3 },{ 506,451,2,3 },{ 515,451,2,3 },{ 520,451,2,3 },{ 527,451,2,3 },{ 538,451,1,3 },{ 549,451,2,3 },
            { 558,451,2,3 },{ 563,451,2,3 },{ 570,451,2,3 },{ 39,452,1,3 },{ 53,452,1,3 },{ 67,452,3,3 },{ 90,452,2,3 },{ 101,452,2,3 },
            { 106,452,3,3 },{ 114,452,2,3 },{ 121,452,2,3 },{ 125,452,2,3 },{ 137,452,1,3 },{ 149,452,2,3 },{ 156,452,2,3 },{ 160,452,2,3 },
            { 166,452,2,3 },{ 170,452,2,3 },{ 178,452,2,3 },{ 183,452,2,3 },{ 190,452,2,3 },{ 195,452,2,3 },{ 410,452,2,3 },{ 415,452,2,3 },
            { 418,452,2,3 },{ 423,452,2,3 },{ 441,452,2,3 },{ 446,452,2,3 },{ 449,452,2,3 },{ 454,452,2,3 },{ 460,452,2,3 },{ 467,452,2,3 },
            { 476,452,4,3 },{ 484,452,2,3 },{ 488,452,2,3 },{ 506,452,2,3 },{ 515,452,2,3 },{ 520,452,2,3 },{ 527,452,2,3 },{ 538,452,1,3 },
            { 549,452,2,3 },{ 558,452,2,3 },{ 563,452,2,3 },{ 570,452,2,3 },{ 39,453,1,3 },{ 52,453,2,3 },{ 66,453,3,3 },{ 90,453,2,3 },
            { 101,453,2,3 },{ 106,453,2,3 },{ 114,453,2,3 },{ 122,453,1,3 },{ 124,453,2,3 },{ 136,453,2,3 },{ 149,453,2,3 },{ 157,453,2,3 },
            { 160,453,2,3 },{ 166,453,2,3 },{ 170,453,2,3 },{ 178,453,2,3 },{ 183,453,2,3 },{ 190,453,2,3 },{ 195,453,2,3 },{ 410,453,2,3 },
            { 415,453,2,3 },{ 418,453,2,3 },{ 423,453,2,3 },{ 441,453,2,3 },{ 446,453,2,3 },{ 449,453,2,3 },{ 454,453,2,3 },{ 460,453,2,3 },
            { 467,453,2,3 },{ 478,453,2,3 },{ 484,453,2,3 },{ 488,453,2,3 },{ 506,453,2,3 },{ 515,453,2,3 },{ 520,453,2,3 },{ 527,453,2,3 },
            { 537,453,2,3 },{ 549,453,2,3 },{ 558,453,2,3 },{ 563,453,2,3 },{ 570,453,2,3 },{ 39,454,1,3 },{ 52,454,2,3 },{ 65,454,3,3 },
            { 90,454,2,3 },{ 100,454,2,3 },{ 106,454,2,3 },{ 114,454,2,3 },{ 122,454,4,3 },{ 136,454,2,3 },{ 149,454,2,3 },{ 157,454,5,3 },
            { 166,454,2,3 },{ 170,454,2,3 },{ 178,454,2,3 },{ 183,454,2,3 },{ 190,454,2,3 },{ 195,454,2,3 },{ 410,454,2,3 },{ 415,454,4,3 },
            { 423,454,2,3 },{ 441,454,2,3 },{ 446,454,4,3 },{ 454,454,2,3 },{ 460,454,2,3 },{ 467,454,2,3 },{ 471,454,2,3 },{ 479,454,1,3 },
            { 484,454,2,3 },{ 488,454,3,3 },{ 496,454,2,3 },{ 506,454,3,3 },{ 514,454,2,3 },{ 520,454,2,3 },{ 527,454,2,3 },{ 537,454,2,3 },
            { 549,454,3,3 },{ 557,454,2,3 },{ 563,454,2,3 },{ 570,454,2,3 },{ 39,455,1,3 },{ 52,455,1,3 },{ 65,455,2,3 },{ 90,455,2,3 },
            { 99,455,3,3 },{ 106,455,3,3 },{ 113,455,3,3 },{ 122,455,4,3 },{ 136,455,1,3 },{ 149,455,2,3 },{ 158,455,4,3 },{ 166,455,2,3 },
            { 171,455,2,3 },{ 177,455,3,3 },{ 183,455,2,3 },{ 190,455,2,3 },{ 195,455,2,3 },{ 410,455,2,3 },{ 416,455,3,3 },{ 423,455,2,3 },
            { 441,455,2,3 },{ 447,455,3,3 },{ 454,455,2,3 },{ 460,455,3,3 },{ 466,455,3,3 },{ 471,455,3,3 },{ 478,455,2,3 },{ 484,455,2,3 },
            { 489,455,2,3 },{ 495,455,3,3 },{ 507,455,3,3 },{ 513,455,3,3 },{ 520,455,2,3 },{ 527,455,2,3 },{ 537,455,1,3 },{ 550,455,3,3 },
            { 556,455,3,3 },{ 563,455,2,3 },{ 570,455,2,3 },{ 39,456,1,3 },{ 52,456,1,3 },{ 64,456,10,3 },{ 90,456,11,3 },{ 107,456,9,3 },
            { 123,456,2,3 },{ 136,456,1,3 },{ 149,456,2,3 },{ 159,456,3,3 },{ 166,456,2,3 },{ 171,456,9,3 },{ 183,456,2,3 },{ 190,456,2,3 },
            { 195,456,4,3 },{ 410,456,2,3 },{ 416,456,3,3 },{ 423,456,2,3 },{ 441,456,2,3 },{ 447,456,3,3 },{ 454,456,2,3 },{ 460,456,9,3 },
            { 472,456,7,3 },{ 484,456,2,3 },{ 490,456,7,3 },{ 508,456,7,3 },{ 520,456,2,3 },{ 527,456,2,3 },{ 537,456,1,3 },{ 551,456,7,3 },
            { 563,456,2,3 },{ 570,456,2,3 },{ 39,457,1,3 },{ 51,457,2,3 },{ 64,457,10,3 },{ 90,457,9,3 },{ 108,457,4,3 },{ 115,457,2,3 },
            { 123,457,2,3 },{ 135,457,2,3 },{ 149,457,2,3 },{ 159,457,3,3 },{ 166,457,2,3 },{ 173,457,3,3 },{ 178,457,2,3 },{ 183,457,2,3 },
            { 190,457,2,3 },{ 196,457,3,3 },{ 410,457,2,3 },{ 416,457,2,3 },{ 423,457,2,3 },{ 441,457,2,3 },{ 447,457,2,3 },{ 454,457,2,3 },
            { 462,457,3,3 },{ 467,457,2,3 },{ 473,457,5,3 },{ 484,457,2,3 },{ 491,457,5,3 },{ 509,457,5,3 },{ 520,457,2,3 },{ 527,457,2,3 },
            { 536,457,2,3 },{ 552,457,5,3 },{ 563,457,2,3 },{ 570,457,2,3 },{ 123,458,2,3 },{ 178,458,2,3 },{ 122,459,2,3 },{ 170,459,2,3 },
            { 178,459,2,3 },{ 122,460,2,3 },{ 170,460,3,3 },{ 177,460,2,3 },{ 119,461,4,3 },{ 171,461,8,3 },{ 120,462,2,3 },{ 172,462,5,3 },
            { 34,488,10,3 },{ 63,488,10,3 },{ 119,488,1,3 },{ 410,488,12,3 },{ 461,488,12,3 },{ 487,488,2,3 },{ 493,488,1,3 },{ 34,489,12,3 },
            { 63,489,12,3 },{ 118,489,2,3 },{ 410,489,12,3 },{ 461,489,12,3 },{ 487,489,2,3 },{ 492,489,2,3 },{ 34,490,2,3 },{ 44,490,2,3 },
            { 63,490,2,3 },{ 73,490,2,3 },{ 118,490,2,3 },{ 410,490,2,3 },{ 461,490,2,3 },{ 492,490,2,3 },{ 34,491,2,3 },{ 45,491,2,3 },
            { 63,491,2,3 },{ 74,491,2,3 },{ 118,491,2,3 },{ 410,491,2,3 },{ 461,491,2,3 },{ 492,491,2,3 },{ 34,492,2,3 },{ 45,492,2,3 },
            { 63,492,2,3 },{ 74,492,2,3 },{ 82,492,5,3 },{ 94,492,5,3 },{ 107,492,5,3 },{ 116,492,6,3 },{ 410,492,2,3 },{ 426,492,5,3 },
            { 439,492,5,3 },{ 461,492,2,3 },{ 475,492,2,3 },{ 482,492,2,3 },{ 487,492,2,3 },{ 490,492,6,3 },{ 34,493,2,3 },{ 44,493,3,3 },
            { 63,493,2,3 },{ 73,493,3,3 },{ 81,493,7,3 },{ 93,493,7,3 },{ 106,493,7,3 },{ 116,493,6,3 },{ 410,493,2,3 },{ 425,493,7,3 },
            { 438,493,7,3 },{ 461,493,2,3 },{ 475,493,2,3 },{ 482,493,2,3 },{ 487,493,2,3 },{ 490,493,6,3 },{ 34,494,2,3 },{ 44,494,2,3 },
            { 63,494,2,3 },{ 73,494,2,3 },{ 80,494,2,3 },{ 86,494,3,3 },{ 92,494,2,3 },{ 98,494,3,3 },{ 105,494,2,3 },{ 111,494,3,3 },
            { 118,494,2,3 },{ 410,494,2,3 },{ 424,494,2,3 },{ 430,494,3,3 },{ 437,494,3,3 },{ 443,494,3,3 },{ 461,494,2,3 },{ 476,494,2,3 },
            { 481,494,2,3 },{ 487,494,2,3 },{ 492,494,2,3 },{ 34,495,12,3 },{ 63,495,12,3 },{ 80,495,2,3 },{ 87,495,2,3 },{ 92,495,2,3 },
            { 105,495,2,3 },{ 112,495,2,3 },{ 118,495,2,3 },{ 410,495,11,3 },{ 424,495,2,3 },{ 436,495,3,3 },{ 444,495,2,3 },{ 461,495,11,3 },
            { 477,495,2,3 },{ 480,495,2,3 },{ 487,495,2,3 },{ 492,495,2,3 },{ 34,496,10,3 },{ 63,496,10,3 },{ 79,496,2,3 },{ 88,496,2,3 },
            { 92,496,3,3 },{ 104,496,2,3 },{ 113,496,2,3 },{ 118,496,2,3 },{ 410,496,11,3 },{ 424,496,3,3 },{ 436,496,2,3 },{ 461,496,11,3 },
            { 477,496,5,3 },{ 487,496,2,3 },{ 492,496,2,3 },{ 34,497,2,3 },{ 40,497,3,3 },{ 63,497,2,3 },{ 69,497,3,3 },{ 79,497,11,3 },
            { 93,497,5,3 },{ 104,497,11,3 },{ 118,497,2,3 },{ 410,497,2,3 },{ 425,497,5,3 },{ 436,497,2,3 },{ 461,497,2,3 },{ 478,497,3,3 },
            { 487,497,2,3 },{ 492,497,2,3 },{ 34,498,2,3 },{ 41,498,3,3 },{ 63,498,2,3 },{ 70,498,3,3 },{ 79,498,11,3 },{ 94,498,6,3 },
            { 104,498,11,3 },{ 118,498,2,3 },{ 410,498,2,3 },{ 426,498,6,3 },{ 436,498,2,3 },{ 461,498,2,3 },{ 478,498,3,3 },{ 487,498,2,3 },
            { 492,498,2,3 },{ 34,499,2,3 },{ 42,499,3,3 },{ 63,499,2,3 },{ 71,499,3,3 },{ 79,499,2,3 },{ 97,499,4,3 },{ 104,499,2,3 },
            { 118,499,2,3 },{ 410,499,2,3 },{ 429,499,4,3 },{ 436,499,2,3 },{ 461,499,2,3 },{ 478,499,3,3 },{ 487,499,2,3 },{ 492,499,2,3 },
            { 34,500,2,3 },{ 43,500,2,3 },{ 63,500,2,3 },{ 72,500,2,3 },{ 79,500,2,3 },{ 99,500,2,3 },{ 104,500,2,3 },{ 118,500,2,3 },
            { 410,500,2,3 },{ 431,500,2,3 },{ 436,500,2,3 },{ 461,500,2,3 },{ 477,500,2,3 },{ 480,500,2,3 },{ 487,500,2,3 },{ 492,500,2,3 },
            { 34,501,2,3 },{ 43,501,3,3 },{ 63,501,2,3 },{ 72,501,3,3 },{ 80,501,2,3 },{ 88,501,2,3 },{ 92,501,2,3 },{ 100,501,1,3 },
            { 105,501,2,3 },{ 113,501,2,3 },{ 118,501,2,3 },{ 410,501,2,3 },{ 424,501,2,3 },{ 432,501,1,3 },{ 436,501,3,3 },{ 444,501,2,3 },
            { 461,501,2,3 },{ 476,501,2,3 },{ 481,501,2,3 },{ 487,501,2,3 },{ 492,501,2,3 },{ 34,502,2,3 },{ 44,502,2,3 },{ 63,502,2,3 },
            { 73,502,2,3 },{ 80,502,3,3 },{ 87,502,2,3 },{ 92,502,3,3 },{ 99,502,2,3 },{ 105,502,3,3 },{ 112,502,2,3 },{ 118,502,2,3 },
            { 410,502,2,3 },{ 424,502,3,3 },{ 431,502,2,3 },{ 437,502,2,3 },{ 443,502,3,3 },{ 461,502,2,3 },{ 476,502,2,3 },{ 481,502,2,3 },
            { 487,502,2,3 },{ 492,502,2,3 },{ 34,503,2,3 },{ 45,503,2,3 },{ 63,503,2,3 },{ 74,503,2,3 },{ 81,503,7,3 },{ 93,503,7,3 },
            { 106,503,7,3 },{ 118,503,4,3 },{ 410,503,12,3 },{ 425,503,7,3 },{ 438,503,7,3 },{ 461,503,12,3 },{ 475,503,2,3 },{ 482,503,2,3 },
            { 487,503,2,3 },{ 492,503,4,3 },{ 34,504,2,3 },{ 45,504,3,3 },{ 63,504,2,3 },{ 74,504,3,3 },{ 82,504,5,3 },{ 94,504,5,3 },
            { 107,504,5,3 },{ 119,504,3,3 },{ 410,504,12,3 },{ 426,504,5,3 },{ 439,504,5,3 },{ 461,504,12,3 },{ 475,504,2,3 },{ 483,504,2,3 },
            { 487,504,2,3 },{ 493,504,3,3 },
        };
        const glm::vec3 ink = glm::vec3(1.f, .92f, .73f) * glm::mix(1.f, .88f, nightBlend);
        for (float side : {1.f, -1.f}) {
            auto rect = [&](float x, float y, float w, float h, glm::vec3 color) {
                const float z = side * .107f;
                quad(point(side * x, y, z), point(side * (x + w), y, z), point(side * (x + w), y - h, z), point(side * x, y - h, z), color);
                };
            for (const auto& r : inkRuns) {
                const float x = -.94f + 1.88f * r.x / 768.f, y = 2.30f - 1.33f * r.y / 560.f;
                rect(x, y, 1.88f * r.w / 768.f, 1.33f / 560.f, glm::mix(wood, ink, r.a / 3.f));
            }
        }
        }
        GLint prog, vao, vbo, sr, dr, sa, da, er, ea; GLboolean write;
        glGetIntegerv(GL_CURRENT_PROGRAM, &prog);glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &vbo);
        glGetIntegerv(GL_BLEND_SRC_RGB, &sr);glGetIntegerv(GL_BLEND_DST_RGB, &dr);glGetIntegerv(GL_BLEND_SRC_ALPHA, &sa);glGetIntegerv(GL_BLEND_DST_ALPHA, &da);glGetIntegerv(GL_BLEND_EQUATION_RGB, &er);glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &ea);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &write);GLboolean depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND), cull = glIsEnabled(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);glDisable(GL_CULL_FACE);glDisable(GL_BLEND);
        glUseProgram(decorProgram);glBindVertexArray(signVAO);glBindBuffer(GL_ARRAY_BUFFER, signVBO);
        glUniformMatrix4fv(glGetUniformLocation(decorProgram, "view"), 1, GL_FALSE, glm::value_ptr(*ctx.view));glUniformMatrix4fv(glGetUniformLocation(decorProgram, "projection"), 1, GL_FALSE, glm::value_ptr(*ctx.projection));glUniform1i(glGetUniformLocation(decorProgram, "sprite"), 0);
        if(rebuild)glBufferData(GL_ARRAY_BUFFER, mesh.size() * sizeof(Vertex), mesh.data(), GL_STATIC_DRAW);glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(mesh.size()));
        glDepthMask(write);if (!depth)glDisable(GL_DEPTH_TEST);if (cull)glEnable(GL_CULL_FACE);if (blend)glEnable(GL_BLEND);
        glBlendFuncSeparate(sr, dr, sa, da);glBlendEquationSeparate(er, ea);glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER, vbo);glUseProgram(prog);
    }


    void resetParticles() {
        snowWasEnabled = false;
        resetShake();
        randomEngine.seed(SnowSeed);
        particles.resize(SnowCount);
        snowVertices.resize(SnowCount);
        shed.clear();shedBudget = 0.f;
        surfaceShakeRecovery = 0.f;
        std::fill(shakeSurfaceLoss.begin(), shakeSurfaceLoss.end(), 0.f);
        std::fill(shakeSurfaceCredit.begin(), shakeSurfaceCredit.end(), 0.f);
        snowWakeBudget = snowTurbulence = snowSwirl = snowUpdraft = 0.0f;
        for (auto& p : particles) {
            p = initialParticle();
            p.position.y = groundContactY(p.position.x, p.position.z);
            p.settled = true;
        }
    }
}

namespace Wonwoo {
    float snowSurfaceDepth() { return snowDepth; }

    void initialize(SceneState& state) {
        updateWindowTitle(state, accumulation, 1.f);
        std::cout << "[Wonwoo Snow V51] " << SnowCount << " flakes / accumulation ON / F6 preview\n";
        initializeSurfaces();
        initializeFlakes();
        initializeGlass();
        initializeTransition();
        initializeDecor();
        installInputGate();
        if (!surfaceProgram || !flakeProgram) {
            std::cerr << "[Snow V5] shader setup failed: surface=" << surfaceProgram << " flakes=" << flakeProgram << std::endl;
        }
        refreshVillageSurfaces(state.timeSeconds, state.firstPerson);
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
        snowFirstPerson = state.firstPerson;
        nightBlend = glm::clamp(nightBlend + (state.night ? 1.f : -1.f) * deltaTime * .25f, 0.f, 1.f);
        updateShakeInput(deltaTime, dt, !state.firstPerson);
        updateVillageSnow(state, dt);
        liftGroundSnow(dt);
        updateShed(dt);
        updateFrost(state, dt);
        // Ground accumulation and melting are gradual; integrate at 5 Hz instead
        // of scanning every ground cell and every object on every frame.
        static float pendingGrowth=0.f, pendingMelt=0.f;
        if (state.snowEnabled && accumulation && snowfallAge > SnowStartDelay && !rightWasDown)
            pendingGrowth += dt * glm::smoothstep(SnowStartDelay, 7.f, snowfallAge);
        pendingMelt += dt;
        if(pendingMelt>=.20f){
            if(pendingGrowth>0.f) growVisibleSnow(pendingGrowth);
            meltSnow(state,pendingMelt);
            pendingGrowth=0.f;pendingMelt=0.f;
        }
        updateWindowTitle(state, accumulation, dt);
        snowWasEnabled = state.snowEnabled;
        snowTurbulence = glm::max(snowTurbulence * std::exp(-.38f * dt), shakeStrength);
        snowUpdraft = glm::max(snowUpdraft * std::exp(-2.4f * dt), shakeStrength * .95f);
        const float desiredSwirl = shakeDirection * (1.2f + 2.2f * shakeStrength);
        snowSwirl += (desiredSwirl * shakeStrength - snowSwirl) * (1.0f - std::exp(-.46f * dt));
        if (state.snowEnabled) snowWakeBudget = glm::min(snowWakeBudget + dt * 260.0f, float(SnowCount));
        else snowWakeBudget = 0.0f;
        // Ground erosion is coupled to emitted flakes in liftGroundSnow().
        snowDepth = 0.0f;
        for (const auto& row : heights) for (float h : row) snowDepth = glm::max(snowDepth, h);
        const float t = state.timeSeconds;
        for (auto& p : particles) {
            const float floorY = groundContactY(p.position.x, p.position.z);
            if (p.settled) {
                if (!p.onObject)p.position.y = floorY;
                if (state.snowEnabled && !p.onObject && snowTurbulence > p.liftThreshold && randomFloat(0.0f, 1.0f) < glm::min(1.0f, dt * (2.2f + 7.5f * snowTurbulence))) {
                    const float r = glm::length(glm::vec2(p.position.x, p.position.z));
                    const glm::vec2 radial = r > .05f ? glm::vec2(p.position.x, p.position.z) / r : glm::vec2(std::cos(p.phase), std::sin(p.phase));
                    const glm::vec2 tangent(-radial.y, radial.x);
                    p.liftHeight = randomFloat(.24f, .94f);
                    p.drift = glm::vec3(tangent.x * randomFloat(.5f, 2.8f), randomFloat(1.4f, 5.2f) * p.liftHeight, tangent.y * randomFloat(.5f, 2.8f));
                    p.position.y += .05f; p.settled = false; p.onObject = false;
                }
                else if (state.snowEnabled && snowWakeBudget >= 1.0f) {
                    snowWakeBudget -= 1.0f; respawn(p);
                }
                continue;
            }
            const float radialLength = glm::length(glm::vec2(p.position.x, p.position.z));
            const glm::vec2 radial = radialLength > .04f ? glm::vec2(p.position.x, p.position.z) / radialLength : glm::vec2(std::cos(p.phase), std::sin(p.phase));
            const glm::vec2 tangent(-radial.y, radial.x);
            const float swirl = snowSwirl * radialLength * (.55f + .45f * glm::clamp(radialLength / SnowRadius, 0.0f, 1.0f));
            const float inward = glm::smoothstep(2.4f, 4.6f, radialLength) * (.55f * snowTurbulence + .35f * std::abs(snowSwirl));
            glm::vec3 target(tangent.x * swirl - radial.x * inward, 0.0f, tangent.y * swirl - radial.y * inward);
            const float heightFade = glm::clamp((SnowRadius * p.liftHeight - p.position.y) / glm::max(SnowRadius * p.liftHeight, .6f), 0.0f, 1.0f);
            target.y += snowUpdraft * 1.85f * heightFade;
            target += snowTurbulence * glm::vec3(.8f * std::sin(p.phase * 1.13f + t * 2.5f + p.position.y), .65f * std::cos(p.phase * .87f + t * 2.0f + p.position.x), .8f * std::cos(p.phase * 1.41f - t * 2.3f + p.position.y));
            target.x += .16f * std::sin(p.phase + 1.15f * t + p.position.y * .8f);
            target.z += .16f * std::cos(p.phase * .73f + .95f * t - p.position.y * .7f);
            p.drift += (target - p.drift) * (1.0f - std::exp(-p.drag * dt));
            const glm::vec3 before = p.position;
            p.position += (p.drift + glm::vec3(0, -p.fallSpeed, 0)) * dt;
            glm::vec3 contact;
            if (objectLanding(before, p.position, accumulation, &contact, !state.snowEnabled)) {
                if (state.snowEnabled)respawn(p);
                else { p.position = contact;p.drift = glm::vec3(0.f);p.settled = true;p.onObject = true; }
                continue;
            }
            const float distance = glm::length(p.position), bound = SnowRadius - .02f;
            if (distance > bound) {
                const glm::vec3 normal = p.position / distance;
                p.position = normal * (bound - .03f);
                const float outward = glm::dot(p.drift, normal);
                if (outward > 0.0f) p.drift -= 1.35f * outward * normal;
            }
            const float landedY = groundContactY(p.position.x, p.position.z);
            if (p.position.y <= landedY) {
                if (snowUpdraft >= .42f) { p.position.y = landedY + .02f;p.drift.y = std::abs(p.drift.y) * .45f + 1.2f * snowUpdraft;continue; }
                if (accumulation) deposit(p.position.x, p.position.z);
                if (state.snowEnabled) respawn(p);
                else { p.position.y = landedY;p.drift = glm::vec3(0);p.settled = true;p.liftThreshold = randomFloat(.08f, .72f); }
            }
        }
    }

    void onKey(SceneState& state, int key, int action) {
        if (action != GLFW_PRESS && action != GLFW_REPEAT) return;
        // Space is handled by the exterior shake input or Harim's first-person jump.
        if (key == GLFW_KEY_SPACE) return;
        if (key == GLFW_KEY_LEFT_BRACKET) state.domeAlpha = glm::max(.05f, state.domeAlpha - .05f);
        if (key == GLFW_KEY_RIGHT_BRACKET) state.domeAlpha = glm::min(.65f, state.domeAlpha + .05f);
        if (key == GLFW_KEY_F6 && action == GLFW_PRESS) {
            refreshVillageSurfaces(state.timeSeconds, state.firstPerson);
            previewSnow();
            surfaceShakeRecovery = 0.f;
            for (std::size_t i = 0; i < surfaceSnow.size(); ++i)
                surfaceSnow[i] = trainSnowCapacity(villageSurfaces[i]);
            std::fill(shakeSurfaceLoss.begin(), shakeSurfaceLoss.end(), 0.f);
            std::fill(shakeSurfaceCredit.begin(), shakeSurfaceCredit.end(), 0.f);
            for (auto& h : pendingSurfaceSnow)h = 0.f;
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
        if (!snowVAO) return;
        if (!context.program && !flakeProgram) return;

        snowVertices.clear();
        snowVertices.reserve(particles.size() + shed.size());
        const std::size_t activeFlakes = particles.size();
        //      .
        for (std::size_t i = 0; i < activeFlakes; ++i) {
            if (particles[i].settled || particles[i].onObject)continue;
            snowVertices.push_back(Vertex{ snowToViewWorld(particles[i].position,state.firstPerson),
                                    glm::vec3(0.0f, 1.0f, 0.0f),
                                    glm::vec2(particles[i].size * 1.6f * (state.firstPerson ? 1.f / VillageScale : 1.f), particles[i].phase + state.timeSeconds * (.4f + glm::length(particles[i].drift))) });
        }

        for (std::size_t i = 0;i < shed.size();++i) snowVertices.push_back(Vertex{ snowToViewWorld(shed[i].p,state.firstPerson),glm::vec3(0,1,0),glm::vec2((shed[i].fromStructure ? -shed[i].size : shed[i].size) * (state.firstPerson ? 1.f / VillageScale : 1.f),float(i) * 2.399963f + state.timeSeconds * .5f) });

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
            uploadVillageLights(flakeProgram, state);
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
        suppressLegacyTrainPuffs(context.program, decorProgram != 0 && !villageSurfaces.empty());
        if (context.program) {
            GLint previous = 0;glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
            glUseProgram(context.program);
            uploadVillageLights(context.program, state);
            glUniform1f(glGetUniformLocation(context.program, "villageNight"), nightBlend);
            glUseProgram(static_cast<GLuint>(previous));
        }
        renderTransition(state);
        renderSurfaces(context, state);
        renderDecor(context, state);
        renderVillageSign(context, state);
        renderContents(context, state);
        renderGlass(context, state);
    }

    void reset(SceneState& state) {
        state.snowmanPosition.y = 0.f;
        state.snowEnabled = false;
        snowDepth = 0.0f;
        for (auto& row : heights)for (auto& h : row)h = 0.f;
        roofSnow = 0.f;treeSnow = 0.f;slideTimer = 0.f;iceGrowth = 0.f;liftBudget = 0.f;shed.clear();shedBudget = 0.f;nightBlend = 0.f;snowMeshDirty = true;titleTimer = 1.f;
        frostAmount = 0.f;frostBrushNext = 0;for (auto& b : frostBrush)b = glm::vec4(0.f);
        accumulation = true;
        state.domeAlpha = .22f;
        for (auto& h : surfaceSnow)h = 0.f;
        for (auto& h : pendingSurfaceSnow)h = 0.f;
        snowfallAge = 0.f;
        resetParticles();
        // R  . VAO/VBO   .
        //       GPU 
        //   OpenGL    .
    }

} // namespace Wonwoo
