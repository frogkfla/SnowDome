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
    constexpr std::size_t SnowCount = 2000;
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
        previousMouseX = x;
        previousMouseY = y;
        shakeWasActive = active;
        rightWasDown = active;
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
    // A broad, uneven snow bank, in addition to individual landing deposits.
    void growVisibleSnow(float dt) {
        for (int z = 0; z < Grid; ++z) for (int x = 0; x < Grid; ++x) {
            float wx = x * Cell - FloorHalf, wz = z * Cell - FloorHalf;
            if (wx * wx + wz * wz > 4.55f * 4.55f || groundBlocked(wx, wz)) continue;
            float mound = .5f + .5f * std::sin(wx * 2.4f) * std::cos(wz * 2.1f);
            float cap = .08f + .30f * mound * mound;
            for (const auto& o : villageSurfaces) {
                if (o.group != 2 || o.cone)continue;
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
            float wx = x * Cell - FloorHalf, wz = z * Cell - FloorHalf;
            float heat = 0.f;
            if (state.houseLight) for (int i = 0;i < 6;++i) { float a = 6.2831853f * i / 6.f;float r = (Village::HomeRadius - .8f) * VillageScale;float dx = wx - std::sin(a) * r, dz = wz - std::cos(a) * r;heat += std::exp(-8.f * (dx * dx + dz * dz)); }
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

    constexpr int GroundGrid = 100; // Reduce per-frame ground mesh cost by about 75%.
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
            float r=length(delta), q=r/max(vLightPos[i].w,.001);
            if(q>=1.0) continue;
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
  vec3 d=vLightPos[i].xyz-world;float r=length(d),range=vLightPos[i].w;if(r>=range) continue;vec3 L=d/max(r,.001);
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
        // Compute each grid point once, then share heights and normals between triangles.
        constexpr int side = GroundGrid + 1;
        const float groundWidth = state.firstPerson ? 34.0f : 9.4f;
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
        glBindVertexArray(va);glBindBuffer(GL_ARRAY_BUFFER, bu);
    }
    void renderDecor(const RenderContext& ctx, const SceneState& state) {
        if (!decorProgram || !ctx.view || !ctx.projection)return;
        std::vector<Vertex> solid, translucent, sky, smoke, glow, bulbCore;
        auto add = [](std::vector<Vertex>& out, glm::vec3 p, glm::vec3 c, float a, float size = 1.f) {out.push_back(Vertex{ p,c,glm::vec2(size,a) });};
        // Snow caps follow the actual cone/box meshes in current main.cpp.
        const float worldScale = state.firstPerson ? 1.f / VillageScale : 1.f;
        auto emit = [&](glm::vec3 p, glm::vec3 c) {add(solid, snowToViewWorld(p, state.firstPerson), c, 1.f);};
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
                constexpr int segments = 48, rings = 10;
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
                        const auto p = glm::mix(foliageVertex(j, k0), foliageVertex(j, k1), ring - k0);
                        rx = p.x;rz = p.z;base = o.scale.y * p.y;
                        // The top envelope also handles small overhangs between adjacent rings.
                        const float top = foliageTop(glm::vec2(rx, rz));
                        if (top > -99.f)base = glm::max(base, o.scale.y * top);
                    }
                    const bool centerTree = o.group == 1 && i >= 6 && i < 13;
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
                    for (auto p : { root + glm::vec3(.008f * std::cos(b),0,.008f * std::sin(b)),root + glm::vec3(.008f * std::cos(d),0,.008f * std::sin(d)),root - glm::vec3(0,len,0) })add(translucent, snowToViewWorld(p, state.firstPerson), col, .72f);
                }
            }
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
        glDisable(GL_BLEND);glDepthMask(GL_TRUE);draw(solid, GL_TRIANGLES, 0);
        glEnable(GL_BLEND);glBlendEquation(GL_FUNC_ADD);glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);glDepthMask(GL_FALSE);draw(sky, GL_POINTS, 3);draw(translucent, GL_TRIANGLES, 0);draw(smoke, GL_POINTS, 2);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);draw(glow, GL_POINTS, 1);draw(bulbCore, GL_POINTS, 1);
        glDepthMask(write);glBlendFuncSeparate(sr, dr, sa, da);glBlendEquationSeparate(er, ea);if (!blend)glDisable(GL_BLEND);if (cull)glEnable(GL_CULL_FACE);if (!point)glDisable(GL_PROGRAM_POINT_SIZE);glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER, vbo);glUseProgram(prog);
    }

    // World-space wooden village sign, with fixed geometry and depth testing.
    void renderVillageSign(const RenderContext& ctx, const SceneState& state) {
        if (!decorProgram || !ctx.view || !ctx.projection) return;
        std::vector<Vertex> mesh;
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
            { 150,80,7,1 },{ 320,80,8,1 },{ 348,80,8,1 },{ 72,81,1,2 },{ 73,81,12,3 },{ 93,81,5,3 },{ 98,81,1,1 },{ 106,81,1,2 },{ 107,81,7,3 },{ 114,81,1,1 },
            { 123,81,1,2 },{ 124,81,4,3 },{ 147,81,1,1 },{ 148,81,1,2 },{ 149,81,10,3 },{ 159,81,2,2 },{ 161,81,1,1 },{ 169,81,1,2 },{ 170,81,16,3 },{ 186,81,2,2 },
            { 188,81,1,1 },{ 319,81,1,1 },{ 320,81,8,3 },{ 328,81,1,1 },{ 347,81,1,2 },{ 348,81,7,3 },{ 355,81,1,2 },{ 72,82,12,3 },{ 84,82,1,2 },{ 92,82,1,2 },
            { 93,82,5,3 },{ 98,82,1,1 },{ 106,82,8,3 },{ 114,82,1,1 },{ 122,82,1,1 },{ 123,82,5,3 },{ 128,82,1,1 },{ 145,82,1,1 },{ 146,82,6,3 },{ 152,82,3,2 },
            { 155,82,8,3 },{ 169,82,21,3 },{ 190,82,1,2 },{ 191,82,1,1 },{ 319,82,1,1 },{ 320,82,3,2 },{ 323,82,5,3 },{ 328,82,1,2 },{ 346,82,1,1 },{ 347,82,4,3 },
            { 351,82,4,2 },{ 355,82,1,1 },{ 72,83,2,1 },{ 74,83,1,2 },{ 75,83,7,3 },{ 82,83,2,1 },{ 92,83,6,3 },{ 98,83,1,2 },{ 106,83,3,1 },{ 109,83,2,3 },
            { 111,83,3,1 },{ 122,83,1,2 },{ 123,83,5,3 },{ 128,83,1,2 },{ 144,83,1,1 },{ 145,83,4,3 },{ 149,83,1,2 },{ 157,83,1,2 },{ 158,83,5,3 },{ 169,83,3,1 },
            { 172,83,1,2 },{ 173,83,6,3 },{ 179,83,5,1 },{ 184,83,1,2 },{ 185,83,7,3 },{ 192,83,1,2 },{ 323,83,6,3 },{ 346,83,5,3 },{ 351,83,1,1 },{ 74,84,1,1 },
            { 75,84,7,3 },{ 91,84,1,2 },{ 92,84,6,3 },{ 98,84,1,2 },{ 108,84,1,2 },{ 109,84,1,3 },{ 110,84,1,2 },{ 121,84,1,1 },{ 122,84,6,3 },{ 128,84,1,2 },
            { 143,84,1,1 },{ 144,84,4,3 },{ 148,84,1,1 },{ 158,84,1,1 },{ 159,84,3,3 },{ 162,84,1,2 },{ 172,84,7,3 },{ 186,84,1,2 },{ 187,84,6,3 },{ 193,84,1,2 },
            { 322,84,1,1 },{ 323,84,6,3 },{ 329,84,1,1 },{ 345,84,1,2 },{ 346,84,5,3 },{ 351,84,1,1 },{ 74,85,1,1 },{ 75,85,7,3 },{ 91,85,7,3 },{ 98,85,1,2 },
            { 108,85,2,3 },{ 110,85,1,1 },{ 121,85,8,3 },{ 143,85,4,3 },{ 147,85,1,2 },{ 159,85,1,2 },{ 160,85,2,3 },{ 162,85,1,2 },{ 172,85,7,3 },{ 187,85,1,2 },
            { 188,85,6,3 },{ 194,85,1,1 },{ 322,85,1,1 },{ 323,85,2,3 },{ 325,85,1,2 },{ 326,85,3,3 },{ 329,85,1,1 },{ 344,85,1,1 },{ 345,85,6,3 },{ 75,86,7,3 },
            { 90,86,1,2 },{ 91,86,8,3 },{ 107,86,1,2 },{ 108,86,1,3 },{ 109,86,1,2 },{ 120,86,1,2 },{ 121,86,8,3 },{ 129,86,1,1 },{ 142,86,1,2 },{ 143,86,4,3 },
            { 147,86,1,1 },{ 159,86,1,1 },{ 160,86,2,3 },{ 162,86,1,1 },{ 171,86,1,1 },{ 172,86,6,3 },{ 178,86,1,2 },{ 187,86,1,1 },{ 188,86,7,3 },{ 322,86,1,2 },
            { 323,86,1,3 },{ 324,86,2,2 },{ 326,86,3,3 },{ 329,86,1,2 },{ 344,86,2,3 },{ 346,86,1,1 },{ 347,86,3,3 },{ 350,86,1,2 },{ 75,87,7,3 },{ 82,87,1,1 },
            { 90,87,9,3 },{ 107,87,2,3 },{ 109,87,1,1 },{ 119,87,1,1 },{ 120,87,9,3 },{ 129,87,1,1 },{ 142,87,5,3 },{ 147,87,1,1 },{ 159,87,1,1 },{ 160,87,2,3 },
            { 171,87,1,1 },{ 172,87,6,3 },{ 178,87,1,2 },{ 188,87,7,3 },{ 195,87,1,1 },{ 322,87,1,2 },{ 323,87,1,3 },{ 324,87,1,2 },{ 325,87,1,1 },{ 326,87,4,3 },
            { 343,87,1,2 },{ 344,87,1,3 },{ 345,87,1,2 },{ 346,87,1,1 },{ 347,87,3,3 },{ 350,87,1,2 },{ 75,88,7,3 },{ 82,88,1,1 },{ 89,88,1,2 },{ 90,88,9,3 },
            { 106,88,1,2 },{ 107,88,1,3 },{ 108,88,1,2 },{ 119,88,1,2 },{ 120,88,1,3 },{ 121,88,2,2 },{ 123,88,6,3 },{ 129,88,1,2 },{ 141,88,1,1 },{ 142,88,5,3 },
            { 147,88,1,2 },{ 171,88,1,2 },{ 172,88,6,3 },{ 178,88,1,1 },{ 188,88,1,2 },{ 189,88,6,3 },{ 195,88,1,2 },{ 322,88,2,3 },{ 324,88,1,1 },{ 326,88,4,3 },
            { 330,88,1,1 },{ 342,88,1,2 },{ 343,88,1,3 },{ 344,88,1,2 },{ 346,88,1,1 },{ 347,88,3,3 },{ 350,88,1,1 },{ 365,88,1,1 },{ 366,88,5,2 },{ 371,88,1,1 },
            { 380,88,5,1 },{ 395,88,4,1 },{ 410,88,1,1 },{ 411,88,6,2 },{ 417,88,1,1 },{ 75,89,1,2 },{ 76,89,6,3 },{ 82,89,1,2 },{ 89,89,2,3 },{ 91,89,1,1 },
            { 92,89,7,3 },{ 99,89,1,1 },{ 106,89,2,3 },{ 108,89,1,1 },{ 118,89,1,1 },{ 119,89,2,3 },{ 121,89,2,1 },{ 123,89,7,3 },{ 141,89,1,2 },{ 142,89,6,3 },
            { 148,89,1,2 },{ 171,89,1,2 },{ 172,89,6,3 },{ 188,89,1,2 },{ 189,89,6,3 },{ 195,89,1,2 },{ 321,89,1,1 },{ 322,89,2,3 },{ 326,89,1,2 },{ 327,89,3,3 },
            { 330,89,1,2 },{ 341,89,1,1 },{ 342,89,2,3 },{ 346,89,1,2 },{ 347,89,3,3 },{ 350,89,1,1 },{ 363,89,1,1 },{ 364,89,9,3 },{ 373,89,1,2 },{ 379,89,1,1 },
            { 380,89,5,3 },{ 385,89,1,1 },{ 394,89,1,2 },{ 395,89,4,3 },{ 399,89,1,1 },{ 408,89,1,1 },{ 409,89,10,3 },{ 419,89,1,1 },{ 75,90,1,2 },{ 76,90,6,3 },
            { 82,90,1,2 },{ 88,90,1,2 },{ 89,90,2,3 },{ 92,90,1,2 },{ 93,90,6,3 },{ 99,90,1,1 },{ 105,90,1,2 },{ 106,90,1,3 },{ 107,90,1,2 },{ 118,90,2,3 },
            { 120,90,1,2 },{ 122,90,1,1 },{ 123,90,7,3 },{ 141,90,1,2 },{ 142,90,8,3 },{ 150,90,1,2 },{ 151,90,1,1 },{ 171,90,7,3 },{ 188,90,1,2 },{ 189,90,7,3 },
            { 321,90,1,1 },{ 322,90,2,3 },{ 326,90,1,1 },{ 327,90,4,3 },{ 341,90,2,3 },{ 343,90,1,1 },{ 346,90,4,3 },{ 361,90,1,1 },{ 362,90,4,3 },{ 366,90,2,1 },
            { 369,90,1,1 },{ 370,90,1,2 },{ 371,90,3,3 },{ 374,90,1,2 },{ 379,90,1,1 },{ 380,90,1,2 },{ 381,90,4,3 },{ 385,90,1,1 },{ 394,90,2,2 },{ 396,90,3,3 },
            { 406,90,1,1 },{ 407,90,3,3 },{ 410,90,1,2 },{ 411,90,2,1 },{ 414,90,2,1 },{ 416,90,4,3 },{ 420,90,1,1 },{ 75,91,1,2 },{ 76,91,6,3 },{ 82,91,1,2 },
            { 88,91,2,3 },{ 90,91,1,1 },{ 92,91,1,2 },{ 93,91,6,3 },{ 99,91,1,2 },{ 105,91,2,3 },{ 107,91,1,1 },{ 117,91,1,2 },{ 118,91,2,3 },{ 123,91,7,3 },
            { 130,91,1,1 },{ 141,91,1,2 },{ 142,91,11,3 },{ 153,91,2,2 },{ 155,91,1,1 },{ 170,91,1,1 },{ 171,91,6,3 },{ 177,91,1,2 },{ 188,91,1,2 },{ 189,91,7,3 },
            { 321,91,1,2 },{ 322,91,1,3 },{ 323,91,1,2 },{ 327,91,4,3 },{ 331,91,1,1 },{ 340,91,1,2 },{ 341,91,1,3 },{ 342,91,1,2 },{ 346,91,3,3 },{ 349,91,1,2 },
            { 360,91,1,1 },{ 361,91,3,3 },{ 364,91,1,2 },{ 371,91,1,1 },{ 372,91,3,3 },{ 375,91,1,2 },{ 382,91,3,3 },{ 385,91,1,2 },{ 396,91,2,3 },{ 398,91,1,2 },
            { 405,91,1,1 },{ 406,91,3,3 },{ 409,91,1,2 },{ 417,91,4,3 },{ 75,92,1,1 },{ 76,92,7,3 },{ 87,92,1,2 },{ 88,92,2,3 },{ 92,92,1,2 },{ 93,92,6,3 },
            { 99,92,1,2 },{ 104,92,1,2 },{ 105,92,1,3 },{ 106,92,1,2 },{ 116,92,1,1 },{ 117,92,2,3 },{ 119,92,1,1 },{ 123,92,7,3 },{ 130,92,1,1 },{ 141,92,1,2 },
            { 142,92,15,3 },{ 157,92,1,2 },{ 158,92,1,1 },{ 170,92,1,1 },{ 171,92,6,3 },{ 177,92,1,2 },{ 188,92,7,3 },{ 195,92,1,2 },{ 321,92,1,2 },{ 322,92,1,3 },
            { 323,92,1,2 },{ 327,92,1,2 },{ 328,92,3,3 },{ 331,92,1,2 },{ 339,92,1,1 },{ 340,92,2,3 },{ 345,92,1,1 },{ 346,92,3,3 },{ 349,92,1,2 },{ 359,92,1,1 },
            { 360,92,3,3 },{ 363,92,1,2 },{ 372,92,1,2 },{ 373,92,3,3 },{ 382,92,4,3 },{ 395,92,1,1 },{ 396,92,2,3 },{ 398,92,1,2 },{ 404,92,1,1 },{ 405,92,3,3 },
            { 408,92,1,2 },{ 417,92,1,2 },{ 418,92,3,3 },{ 421,92,1,1 },{ 75,93,1,1 },{ 76,93,7,3 },{ 87,93,2,3 },{ 89,93,1,1 },{ 92,93,1,1 },{ 93,93,6,3 },
            { 99,93,1,2 },{ 104,93,2,3 },{ 106,93,1,1 },{ 116,93,1,2 },{ 117,93,1,3 },{ 118,93,1,2 },{ 123,93,1,2 },{ 124,93,6,3 },{ 130,93,1,2 },{ 141,93,1,1 },
            { 142,93,17,3 },{ 159,93,1,2 },{ 170,93,1,2 },{ 171,93,6,3 },{ 177,93,1,1 },{ 188,93,7,3 },{ 195,93,1,2 },{ 321,93,2,3 },{ 323,93,1,1 },{ 327,93,1,1 },
            { 328,93,4,3 },{ 339,93,2,3 },{ 341,93,1,1 },{ 345,93,1,1 },{ 346,93,3,3 },{ 349,93,1,1 },{ 359,93,4,3 },{ 372,93,1,1 },{ 373,93,3,3 },{ 376,93,1,1 },
            { 382,93,1,2 },{ 383,93,3,3 },{ 395,93,1,2 },{ 396,93,2,3 },{ 398,93,1,1 },{ 404,93,4,3 },{ 417,93,1,1 },{ 418,93,3,3 },{ 421,93,1,1 },{ 75,94,1,1 },
            { 76,94,7,3 },{ 86,94,1,2 },{ 87,94,2,3 },{ 92,94,1,1 },{ 93,94,7,3 },{ 103,94,1,2 },{ 104,94,1,3 },{ 105,94,1,2 },{ 115,94,1,1 },{ 116,94,2,3 },
            { 118,94,1,1 },{ 123,94,1,1 },{ 124,94,7,3 },{ 142,94,1,2 },{ 143,94,17,3 },{ 160,94,1,2 },{ 170,94,1,2 },{ 171,94,6,3 },{ 187,94,1,1 },{ 188,94,7,3 },
            { 195,94,1,2 },{ 320,94,1,1 },{ 321,94,2,3 },{ 323,94,1,1 },{ 328,94,4,3 },{ 338,94,1,2 },{ 339,94,1,3 },{ 340,94,1,2 },{ 345,94,1,2 },{ 346,94,3,3 },
            { 349,94,1,1 },{ 358,94,1,2 },{ 359,94,3,3 },{ 362,94,1,1 },{ 372,94,1,1 },{ 373,94,3,3 },{ 376,94,1,2 },{ 382,94,1,1 },{ 383,94,3,3 },{ 386,94,1,1 },
            { 395,94,2,3 },{ 397,94,1,2 },{ 403,94,1,2 },{ 404,94,3,3 },{ 407,94,1,2 },{ 417,94,1,2 },{ 418,94,3,3 },{ 421,94,1,1 },{ 76,95,7,3 },{ 83,95,1,1 },
            { 86,95,2,3 },{ 88,95,1,1 },{ 92,95,1,1 },{ 93,95,7,3 },{ 103,95,2,3 },{ 105,95,1,1 },{ 115,95,2,3 },{ 117,95,1,2 },{ 123,95,1,1 },{ 124,95,7,3 },
            { 143,95,1,1 },{ 144,95,17,3 },{ 170,95,7,3 },{ 187,95,1,1 },{ 188,95,7,3 },{ 195,95,1,1 },{ 320,95,1,1 },{ 321,95,2,3 },{ 328,95,4,3 },{ 332,95,1,1 },
            { 337,95,1,1 },{ 338,95,2,3 },{ 345,95,1,2 },{ 346,95,3,3 },{ 358,95,4,3 },{ 372,95,1,1 },{ 373,95,3,3 },{ 376,95,1,2 },{ 382,95,1,1 },{ 383,95,3,3 },
            { 386,95,1,2 },{ 394,95,1,1 },{ 395,95,2,3 },{ 397,95,1,1 },{ 403,95,4,3 },{ 417,95,4,3 },{ 76,96,7,3 },{ 83,96,1,1 },{ 85,96,1,2 },{ 86,96,1,3 },
            { 87,96,1,2 },{ 93,96,7,3 },{ 102,96,1,2 },{ 103,96,1,3 },{ 104,96,1,2 },{ 114,96,1,2 },{ 115,96,2,3 },{ 124,96,7,3 },{ 131,96,1,1 },{ 145,96,1,1 },
            { 146,96,1,2 },{ 147,96,14,3 },{ 161,96,1,1 },{ 169,96,1,1 },{ 170,96,6,3 },{ 176,96,1,2 },{ 187,96,1,2 },{ 188,96,7,3 },{ 320,96,1,2 },{ 321,96,1,3 },
            { 322,96,1,2 },{ 328,96,1,2 },{ 329,96,3,3 },{ 332,96,1,2 },{ 337,96,2,3 },{ 339,96,1,1 },{ 345,96,4,3 },{ 357,96,1,1 },{ 358,96,3,3 },{ 361,96,1,2 },
            { 372,96,1,1 },{ 373,96,3,3 },{ 376,96,1,2 },{ 383,96,3,3 },{ 386,96,1,2 },{ 394,96,1,2 },{ 395,96,2,3 },{ 402,96,1,1 },{ 403,96,3,3 },{ 406,96,1,2 },
            { 416,96,1,2 },{ 417,96,3,3 },{ 420,96,1,2 },{ 76,97,7,3 },{ 83,97,2,1 },{ 85,97,2,3 },{ 87,97,1,1 },{ 93,97,7,3 },{ 100,97,2,1 },{ 102,97,2,3 },
            { 104,97,1,1 },{ 113,97,1,1 },{ 114,97,2,3 },{ 116,97,1,1 },{ 124,97,1,2 },{ 125,97,6,3 },{ 131,97,1,2 },{ 148,97,1,1 },{ 149,97,2,2 },{ 151,97,10,3 },
            { 161,97,1,2 },{ 169,97,1,1 },{ 170,97,6,3 },{ 176,97,1,2 },{ 187,97,7,3 },{ 194,97,1,2 },{ 320,97,1,2 },{ 321,97,1,3 },{ 322,97,1,2 },{ 328,97,1,1 },
            { 329,97,4,3 },{ 336,97,1,2 },{ 337,97,1,3 },{ 338,97,1,2 },{ 344,97,1,1 },{ 345,97,3,3 },{ 348,97,1,2 },{ 357,97,1,2 },{ 358,97,3,3 },{ 361,97,1,1 },
            { 372,97,1,1 },{ 373,97,3,3 },{ 376,97,1,2 },{ 383,97,1,2 },{ 384,97,3,3 },{ 393,97,1,1 },{ 394,97,2,3 },{ 396,97,1,2 },{ 402,97,1,2 },{ 403,97,3,3 },
            { 406,97,1,2 },{ 414,97,1,2 },{ 415,97,4,3 },{ 419,97,1,2 },{ 76,98,1,2 },{ 77,98,6,3 },{ 83,98,2,2 },{ 85,98,1,3 },{ 86,98,1,2 },{ 93,98,7,3 },
            { 100,98,1,1 },{ 101,98,1,2 },{ 102,98,1,3 },{ 103,98,1,2 },{ 113,98,18,3 },{ 131,98,1,2 },{ 152,98,1,1 },{ 153,98,1,2 },{ 154,98,7,3 },{ 161,98,1,2 },
            { 169,98,1,2 },{ 170,98,6,3 },{ 176,98,1,1 },{ 186,98,1,1 },{ 187,98,7,3 },{ 194,98,1,1 },{ 320,98,2,3 },{ 322,98,1,1 },{ 329,98,4,3 },{ 333,98,1,1 },
            { 335,98,1,1 },{ 336,98,2,3 },{ 344,98,1,1 },{ 345,98,3,3 },{ 348,98,1,1 },{ 357,98,4,3 },{ 372,98,1,2 },{ 373,98,3,3 },{ 376,98,1,2 },{ 383,98,1,2 },
            { 384,98,3,3 },{ 387,98,1,1 },{ 393,98,1,2 },{ 394,98,2,3 },{ 396,98,1,1 },{ 402,98,4,3 },{ 406,98,1,1 },{ 410,98,1,1 },{ 411,98,2,2 },{ 413,98,5,3 },
            { 418,98,1,2 },{ 76,99,1,2 },{ 77,99,6,3 },{ 83,99,1,2 },{ 84,99,2,3 },{ 86,99,1,1 },{ 93,99,1,2 },{ 94,99,6,3 },{ 100,99,1,2 },{ 101,99,2,3 },
            { 103,99,1,1 },{ 112,99,1,1 },{ 113,99,19,3 },{ 154,99,1,1 },{ 155,99,6,3 },{ 161,99,1,1 },{ 169,99,1,2 },{ 170,99,6,3 },{ 176,99,1,1 },{ 186,99,1,2 },
            { 187,99,6,3 },{ 193,99,1,2 },{ 320,99,2,3 },{ 322,99,1,1 },{ 329,99,1,2 },{ 330,99,3,3 },{ 333,99,1,2 },{ 335,99,2,3 },{ 337,99,1,1 },{ 344,99,1,2 },
            { 345,99,3,3 },{ 348,99,1,1 },{ 357,99,4,3 },{ 372,99,1,2 },{ 373,99,3,3 },{ 376,99,1,1 },{ 383,99,1,1 },{ 384,99,3,3 },{ 387,99,1,1 },{ 392,99,1,1 },
            { 393,99,2,3 },{ 395,99,1,2 },{ 402,99,14,3 },{ 416,99,1,2 },{ 417,99,1,1 },{ 76,100,1,1 },{ 77,100,8,3 },{ 85,100,1,2 },{ 93,100,1,2 },{ 94,100,8,3 },
            { 102,100,1,2 },{ 112,100,2,3 },{ 114,100,1,2 },{ 115,100,10,1 },{ 125,100,7,3 },{ 132,100,1,1 },{ 139,100,1,1 },{ 140,100,2,2 },{ 155,100,1,2 },{ 156,100,5,3 },
            { 161,100,1,1 },{ 169,100,7,3 },{ 186,100,7,3 },{ 193,100,1,1 },{ 319,100,1,1 },{ 320,100,2,3 },{ 329,100,1,1 },{ 330,100,4,3 },{ 334,100,1,2 },{ 335,100,1,3 },
            { 336,100,1,2 },{ 344,100,1,2 },{ 345,100,3,3 },{ 356,100,1,1 },{ 357,100,3,3 },{ 360,100,1,2 },{ 372,100,4,3 },{ 384,100,3,3 },{ 387,100,1,2 },{ 392,100,3,3 },
            { 395,100,1,1 },{ 401,100,1,1 },{ 402,100,9,3 },{ 411,100,2,2 },{ 413,100,2,1 },{ 76,101,1,1 },{ 77,101,8,3 },{ 85,101,1,1 },{ 93,101,1,2 },{ 94,101,8,3 },
            { 102,101,1,1 },{ 111,101,1,2 },{ 112,101,2,3 },{ 125,101,7,3 },{ 132,101,1,1 },{ 139,101,1,2 },{ 140,101,2,3 },{ 155,101,1,2 },{ 156,101,5,3 },{ 169,101,6,3 },
            { 175,101,1,2 },{ 185,101,1,2 },{ 186,101,6,3 },{ 192,101,1,2 },{ 319,101,1,2 },{ 320,101,1,3 },{ 321,101,1,2 },{ 330,101,6,3 },{ 344,101,4,3 },{ 356,101,1,1 },
            { 357,101,3,3 },{ 360,101,1,2 },{ 371,101,1,1 },{ 372,101,3,3 },{ 375,101,1,2 },{ 384,101,3,3 },{ 387,101,1,2 },{ 391,101,1,2 },{ 392,101,2,3 },{ 394,101,1,2 },
            { 401,101,1,1 },{ 402,101,3,3 },{ 405,101,1,2 },{ 406,101,1,1 },{ 76,102,1,1 },{ 77,102,7,3 },{ 84,102,1,2 },{ 93,102,1,1 },{ 94,102,7,3 },{ 101,102,1,2 },
            { 110,102,1,1 },{ 111,102,2,3 },{ 113,102,1,1 },{ 125,102,1,2 },{ 126,102,6,3 },{ 132,102,1,2 },{ 139,102,1,2 },{ 140,102,2,3 },{ 142,102,1,1 },{ 155,102,5,3 },
            { 160,102,1,2 },{ 168,102,1,1 },{ 169,102,6,3 },{ 175,102,1,2 },{ 184,102,1,1 },{ 185,102,6,3 },{ 191,102,1,2 },{ 319,102,1,2 },{ 320,102,1,3 },{ 321,102,1,2 },
            { 330,102,1,2 },{ 331,102,4,3 },{ 335,102,1,1 },{ 343,102,1,1 },{ 344,102,3,3 },{ 347,102,1,2 },{ 356,102,1,1 },{ 357,102,3,3 },{ 360,102,1,2 },{ 371,102,1,2 },
            { 372,102,3,3 },{ 375,102,1,1 },{ 384,102,1,2 },{ 385,102,3,3 },{ 390,102,1,1 },{ 391,102,3,3 },{ 401,102,1,1 },{ 402,102,3,3 },{ 405,102,1,2 },{ 77,103,7,3 },
            { 84,103,1,1 },{ 93,103,1,1 },{ 94,103,7,3 },{ 101,103,1,1 },{ 110,103,2,3 },{ 112,103,1,2 },{ 125,103,1,2 },{ 126,103,7,3 },{ 139,103,3,3 },{ 142,103,1,2 },
            { 154,103,1,1 },{ 155,103,5,3 },{ 168,103,1,2 },{ 169,103,6,3 },{ 175,103,1,1 },{ 183,103,1,1 },{ 184,103,6,3 },{ 190,103,1,2 },{ 319,103,2,3 },{ 321,103,1,1 },
            { 330,103,1,1 },{ 331,103,3,3 },{ 334,103,1,2 },{ 343,103,1,1 },{ 344,103,3,3 },{ 347,103,1,1 },{ 357,103,3,3 },{ 360,103,1,2 },{ 371,103,3,3 },{ 374,103,1,2 },
            { 384,103,1,2 },{ 385,103,3,3 },{ 388,103,2,1 },{ 390,103,3,3 },{ 393,103,1,1 },{ 402,103,3,3 },{ 405,103,1,2 },{ 77,104,6,3 },{ 83,104,1,2 },{ 94,104,6,3 },
            { 100,104,1,2 },{ 109,104,1,1 },{ 110,104,2,3 },{ 125,104,1,1 },{ 126,104,7,3 },{ 139,104,4,3 },{ 143,104,1,1 },{ 154,104,5,3 },{ 159,104,1,1 },{ 168,104,1,2 },
            { 169,104,6,3 },{ 175,104,1,1 },{ 182,104,1,2 },{ 183,104,6,3 },{ 189,104,1,2 },{ 319,104,2,3 },{ 321,104,1,1 },{ 331,104,3,2 },{ 343,104,1,2 },{ 344,104,3,3 },
            { 347,104,1,1 },{ 357,104,4,3 },{ 370,104,1,2 },{ 371,104,3,3 },{ 374,104,1,1 },{ 384,104,1,1 },{ 385,104,3,3 },{ 388,104,1,2 },{ 389,104,3,3 },{ 392,104,1,1 },
            { 402,104,4,3 },{ 416,104,2,2 },{ 418,104,1,1 },{ 77,105,6,3 },{ 83,105,1,1 },{ 94,105,6,3 },{ 100,105,1,1 },{ 107,105,2,1 },{ 109,105,2,3 },{ 111,105,1,2 },
            { 112,105,2,1 },{ 124,105,2,1 },{ 126,105,7,3 },{ 133,105,3,1 },{ 138,105,1,1 },{ 139,105,5,3 },{ 144,105,1,2 },{ 152,105,1,1 },{ 153,105,5,3 },{ 158,105,1,1 },
            { 165,105,3,1 },{ 168,105,7,3 },{ 175,105,5,1 },{ 180,105,1,2 },{ 181,105,7,3 },{ 188,105,1,1 },{ 318,105,1,1 },{ 319,105,2,3 },{ 343,105,1,2 },{ 344,105,3,3 },
            { 357,105,1,2 },{ 358,105,3,3 },{ 361,105,1,1 },{ 369,105,1,1 },{ 370,105,3,3 },{ 373,105,1,1 },{ 385,105,6,3 },{ 391,105,1,2 },{ 402,105,1,2 },{ 403,105,3,3 },
            { 406,105,1,1 },{ 415,105,1,2 },{ 416,105,2,3 },{ 77,106,1,2 },{ 78,106,4,3 },{ 82,106,1,2 },{ 94,106,5,3 },{ 99,106,1,2 },{ 106,106,1,2 },{ 107,106,7,3 },
            { 114,106,1,1 },{ 123,106,1,2 },{ 124,106,11,3 },{ 135,106,1,2 },{ 138,106,1,1 },{ 139,106,8,3 },{ 147,106,4,2 },{ 151,106,6,3 },{ 157,106,1,1 },{ 164,106,1,2 },
            { 165,106,20,3 },{ 185,106,1,2 },{ 186,106,1,1 },{ 318,106,1,2 },{ 319,106,2,3 },{ 343,106,4,3 },{ 358,106,4,3 },{ 368,106,1,1 },{ 369,106,3,3 },{ 372,106,1,1 },
            { 385,106,5,3 },{ 390,106,1,2 },{ 403,106,4,3 },{ 414,106,1,2 },{ 415,106,2,3 },{ 417,106,1,1 },{ 77,107,1,2 },{ 78,107,4,3 },{ 82,107,1,1 },{ 94,107,1,2 },
            { 95,107,4,3 },{ 106,107,1,2 },{ 107,107,7,3 },{ 114,107,1,1 },{ 123,107,12,3 },{ 135,107,1,2 },{ 140,107,1,1 },{ 141,107,1,2 },{ 142,107,12,3 },{ 154,107,1,2 },
            { 155,107,1,1 },{ 164,107,1,2 },{ 165,107,16,3 },{ 181,107,2,2 },{ 183,107,1,1 },{ 314,107,1,1 },{ 315,107,9,3 },{ 324,107,1,1 },{ 339,107,1,2 },{ 340,107,10,3 },
            { 350,107,1,1 },{ 359,107,4,3 },{ 363,107,1,2 },{ 364,107,2,1 },{ 366,107,1,2 },{ 367,107,4,3 },{ 371,107,1,1 },{ 385,107,1,2 },{ 386,107,3,3 },{ 389,107,1,2 },
            { 404,107,4,3 },{ 408,107,1,2 },{ 409,107,3,1 },{ 412,107,1,2 },{ 413,107,3,3 },{ 416,107,1,1 },{ 144,108,4,1 },{ 148,108,1,2 },{ 149,108,4,1 },{ 314,108,1,2 },
            { 315,108,9,3 },{ 339,108,11,3 },{ 360,108,1,2 },{ 361,108,8,3 },{ 369,108,1,1 },{ 385,108,1,1 },{ 386,108,2,3 },{ 388,108,1,2 },{ 405,108,1,2 },{ 406,108,8,3 },
            { 414,108,1,2 },{ 362,109,2,1 },{ 364,109,1,2 },{ 365,109,3,1 },{ 407,109,2,1 },{ 409,109,1,2 },{ 410,109,3,1 },{ 82,133,7,1 },{ 320,133,12,1 },{ 79,134,1,1 },
            { 80,134,1,2 },{ 81,134,10,3 },{ 91,134,2,2 },{ 93,134,1,1 },{ 320,134,1,2 },{ 321,134,11,3 },{ 332,134,1,1 },{ 77,135,1,1 },{ 78,135,6,3 },{ 84,135,3,2 },
            { 87,135,8,3 },{ 320,135,1,1 },{ 321,135,4,2 },{ 325,135,3,3 },{ 328,135,4,2 },{ 76,136,1,1 },{ 77,136,4,3 },{ 81,136,1,2 },{ 89,136,1,2 },{ 90,136,5,3 },
            { 324,136,1,2 },{ 325,136,3,3 },{ 328,136,1,1 },{ 75,137,1,1 },{ 76,137,4,3 },{ 80,137,1,1 },{ 90,137,1,1 },{ 91,137,3,3 },{ 94,137,1,2 },{ 324,137,4,3 },
            { 75,138,4,3 },{ 79,138,1,2 },{ 91,138,1,2 },{ 92,138,2,3 },{ 94,138,1,2 },{ 324,138,4,3 },{ 74,139,1,2 },{ 75,139,4,3 },{ 79,139,1,1 },{ 91,139,1,1 },
            { 92,139,2,3 },{ 94,139,1,1 },{ 323,139,1,1 },{ 324,139,3,3 },{ 327,139,1,2 },{ 74,140,5,3 },{ 79,140,1,1 },{ 91,140,1,1 },{ 92,140,2,3 },{ 323,140,1,1 },
            { 324,140,3,3 },{ 327,140,1,1 },{ 73,141,1,1 },{ 74,141,5,3 },{ 79,141,1,2 },{ 101,141,8,1 },{ 112,141,1,1 },{ 113,141,4,2 },{ 117,141,1,1 },{ 134,141,2,1 },
            { 136,141,6,2 },{ 142,141,1,1 },{ 157,141,1,1 },{ 158,141,6,2 },{ 164,141,2,1 },{ 179,141,1,1 },{ 180,141,5,2 },{ 185,141,2,1 },{ 323,141,1,2 },{ 324,141,3,3 },
            { 327,141,1,1 },{ 334,141,7,1 },{ 350,141,3,1 },{ 359,141,7,1 },{ 369,141,1,1 },{ 370,141,4,2 },{ 374,141,1,1 },{ 382,141,4,2 },{ 386,141,1,1 },{ 397,141,7,1 },
            { 407,141,1,1 },{ 408,141,4,2 },{ 412,141,1,1 },{ 73,142,1,2 },{ 74,142,6,3 },{ 80,142,1,2 },{ 100,142,1,2 },{ 101,142,8,3 },{ 109,142,2,1 },{ 111,142,8,3 },
            { 119,142,1,2 },{ 132,142,1,1 },{ 133,142,11,3 },{ 144,142,1,1 },{ 154,142,1,1 },{ 155,142,1,2 },{ 156,142,11,3 },{ 167,142,1,2 },{ 168,142,1,1 },{ 176,142,1,1 },
            { 177,142,1,2 },{ 178,142,10,3 },{ 188,142,1,1 },{ 323,142,1,2 },{ 324,142,3,3 },{ 334,142,6,3 },{ 340,142,1,2 },{ 349,142,1,1 },{ 350,142,3,3 },{ 353,142,1,1 },
            { 359,142,7,3 },{ 368,142,1,2 },{ 369,142,7,3 },{ 380,142,1,2 },{ 381,142,7,3 },{ 388,142,1,1 },{ 396,142,1,1 },{ 397,142,6,3 },{ 403,142,1,2 },{ 405,142,1,1 },
            { 406,142,8,3 },{ 414,142,1,1 },{ 73,143,1,2 },{ 74,143,8,3 },{ 82,143,1,2 },{ 83,143,1,1 },{ 100,143,9,3 },{ 109,143,1,1 },{ 110,143,10,3 },{ 120,143,1,2 },
            { 130,143,1,1 },{ 131,143,13,3 },{ 153,143,1,2 },{ 154,143,6,3 },{ 160,143,1,2 },{ 161,143,3,1 },{ 164,143,4,3 },{ 168,143,1,2 },{ 175,143,1,2 },{ 176,143,5,3 },
            { 181,143,2,1 },{ 183,143,1,2 },{ 184,143,5,3 },{ 189,143,1,2 },{ 323,143,4,3 },{ 333,143,1,1 },{ 334,143,2,2 },{ 336,143,4,3 },{ 340,143,1,1 },{ 349,143,1,1 },
            { 350,143,3,3 },{ 359,143,3,2 },{ 362,143,4,3 },{ 367,143,1,2 },{ 368,143,2,3 },{ 370,143,1,2 },{ 371,143,5,3 },{ 376,143,1,2 },{ 379,143,1,2 },{ 380,143,9,3 },
            { 396,143,1,1 },{ 397,143,2,2 },{ 399,143,4,3 },{ 403,143,1,1 },{ 404,143,1,2 },{ 405,143,2,3 },{ 407,143,1,2 },{ 408,143,2,1 },{ 410,143,1,2 },{ 411,143,4,3 },
            { 415,143,1,1 },{ 73,144,1,2 },{ 74,144,11,3 },{ 85,144,2,2 },{ 87,144,1,1 },{ 102,144,1,1 },{ 103,144,7,3 },{ 110,144,1,2 },{ 111,144,1,1 },{ 113,144,1,1 },
            { 114,144,1,2 },{ 115,144,6,3 },{ 121,144,1,1 },{ 129,144,1,1 },{ 130,144,5,3 },{ 135,144,3,1 },{ 138,144,6,3 },{ 152,144,1,2 },{ 153,144,5,3 },{ 158,144,1,2 },
            { 165,144,3,3 },{ 168,144,1,2 },{ 174,144,1,2 },{ 175,144,5,3 },{ 184,144,1,2 },{ 185,144,5,3 },{ 190,144,1,1 },{ 322,144,1,1 },{ 323,144,3,3 },{ 326,144,1,2 },
            { 336,144,1,1 },{ 337,144,3,3 },{ 340,144,1,1 },{ 349,144,1,2 },{ 350,144,3,3 },{ 362,144,3,3 },{ 365,144,3,2 },{ 368,144,1,1 },{ 372,144,1,1 },{ 373,144,4,3 },
            { 378,144,1,2 },{ 379,144,1,3 },{ 380,144,1,1 },{ 385,144,1,2 },{ 386,144,3,3 },{ 389,144,1,1 },{ 399,144,1,1 },{ 400,144,3,3 },{ 403,144,1,2 },{ 404,144,1,3 },
            { 405,144,1,1 },{ 411,144,1,1 },{ 412,144,4,3 },{ 73,145,1,2 },{ 74,145,15,3 },{ 89,145,1,2 },{ 90,145,1,1 },{ 102,145,1,2 },{ 103,145,6,3 },{ 109,145,1,2 },
            { 115,145,7,3 },{ 128,145,1,2 },{ 129,145,4,3 },{ 133,145,1,2 },{ 138,145,5,3 },{ 143,145,1,2 },{ 151,145,1,2 },{ 152,145,5,3 },{ 157,145,1,2 },{ 165,145,1,1 },
            { 166,145,2,3 },{ 168,145,1,1 },{ 173,145,1,2 },{ 174,145,5,3 },{ 179,145,1,1 },{ 184,145,1,2 },{ 185,145,5,3 },{ 190,145,1,2 },{ 322,145,1,1 },{ 323,145,3,3 },
            { 326,145,1,1 },{ 336,145,1,2 },{ 337,145,3,3 },{ 349,145,3,3 },{ 352,145,1,2 },{ 362,145,4,3 },{ 366,145,1,2 },{ 373,145,1,2 },{ 374,145,3,3 },{ 377,145,1,2 },
            { 378,145,1,3 },{ 385,145,1,1 },{ 386,145,3,3 },{ 389,145,1,1 },{ 399,145,1,2 },{ 400,145,4,3 },{ 404,145,1,1 },{ 412,145,1,2 },{ 413,145,3,3 },{ 416,145,1,1 },
            { 73,146,1,1 },{ 74,146,17,3 },{ 91,146,1,2 },{ 102,146,1,2 },{ 103,146,6,3 },{ 115,146,1,2 },{ 116,146,6,3 },{ 122,146,1,1 },{ 127,146,1,1 },{ 128,146,4,3 },
            { 132,146,1,2 },{ 138,146,5,3 },{ 143,146,1,2 },{ 150,146,1,2 },{ 151,146,6,3 },{ 165,146,1,1 },{ 166,146,2,3 },{ 168,146,1,1 },{ 172,146,1,2 },{ 173,146,6,3 },
            { 184,146,1,2 },{ 185,146,6,3 },{ 322,146,1,2 },{ 323,146,3,3 },{ 326,146,1,1 },{ 336,146,1,2 },{ 337,146,2,3 },{ 339,146,1,2 },{ 349,146,3,3 },{ 352,146,1,1 },
            { 361,146,1,1 },{ 362,146,4,3 },{ 373,146,1,1 },{ 374,146,4,3 },{ 378,146,1,1 },{ 386,146,3,3 },{ 389,146,1,2 },{ 399,146,1,2 },{ 400,146,3,3 },{ 403,146,1,2 },
            { 412,146,1,1 },{ 413,146,3,3 },{ 416,146,1,2 },{ 74,147,1,2 },{ 75,147,17,3 },{ 92,147,1,2 },{ 102,147,6,3 },{ 108,147,1,2 },{ 115,147,1,2 },{ 116,147,6,3 },
            { 122,147,1,1 },{ 126,147,1,1 },{ 127,147,5,3 },{ 137,147,1,1 },{ 138,147,5,3 },{ 143,147,1,1 },{ 150,147,6,3 },{ 156,147,1,2 },{ 166,147,2,3 },{ 172,147,6,3 },
            { 178,147,1,2 },{ 184,147,1,2 },{ 185,147,5,3 },{ 190,147,1,2 },{ 322,147,1,2 },{ 323,147,3,3 },{ 336,147,3,3 },{ 339,147,1,2 },{ 348,147,1,1 },{ 349,147,3,3 },
            { 352,147,1,1 },{ 361,147,1,1 },{ 362,147,3,3 },{ 365,147,1,1 },{ 373,147,1,1 },{ 374,147,3,3 },{ 377,147,1,2 },{ 386,147,3,3 },{ 389,147,1,1 },{ 399,147,4,3 },
            { 413,147,4,3 },{ 75,148,1,1 },{ 76,148,17,3 },{ 102,148,6,3 },{ 108,148,1,1 },{ 115,148,1,2 },{ 116,148,6,3 },{ 122,148,1,1 },{ 126,148,5,3 },{ 131,148,1,2 },
            { 137,148,1,1 },{ 138,148,5,3 },{ 149,148,1,2 },{ 150,148,6,3 },{ 156,148,1,1 },{ 171,148,1,2 },{ 172,148,6,3 },{ 178,148,1,1 },{ 184,148,6,3 },{ 190,148,1,1 },
            { 322,148,4,3 },{ 336,148,3,3 },{ 339,148,1,1 },{ 348,148,1,1 },{ 349,148,3,3 },{ 361,148,1,2 },{ 362,148,3,3 },{ 373,148,1,1 },{ 374,148,3,3 },{ 377,148,1,1 },
            { 385,148,1,1 },{ 386,148,3,3 },{ 389,148,1,1 },{ 399,148,3,3 },{ 402,148,1,2 },{ 413,148,4,3 },{ 77,149,1,1 },{ 78,149,1,2 },{ 79,149,14,3 },{ 93,149,1,1 },
            { 101,149,1,1 },{ 102,149,6,3 },{ 115,149,1,2 },{ 116,149,6,3 },{ 122,149,1,1 },{ 125,149,1,1 },{ 126,149,5,3 },{ 137,149,1,2 },{ 138,149,5,3 },{ 149,149,7,3 },
            { 171,149,7,3 },{ 183,149,1,2 },{ 184,149,6,3 },{ 322,149,3,3 },{ 325,149,1,2 },{ 335,149,1,1 },{ 336,149,3,3 },{ 339,149,1,1 },{ 348,149,1,2 },{ 349,149,3,3 },
            { 361,149,3,3 },{ 364,149,1,2 },{ 373,149,1,2 },{ 374,149,3,3 },{ 385,149,1,1 },{ 386,149,3,3 },{ 398,149,1,1 },{ 399,149,3,3 },{ 402,149,1,1 },{ 413,149,4,3 },
            { 80,150,1,1 },{ 81,150,2,2 },{ 83,150,10,3 },{ 93,150,1,2 },{ 101,150,1,2 },{ 102,150,6,3 },{ 115,150,7,3 },{ 122,150,1,1 },{ 125,150,6,3 },{ 137,150,5,3 },
            { 142,150,1,2 },{ 148,150,1,1 },{ 149,150,7,3 },{ 170,150,1,1 },{ 171,150,7,3 },{ 182,150,1,2 },{ 183,150,6,3 },{ 321,150,1,1 },{ 322,150,3,3 },{ 325,150,1,1 },
            { 335,150,1,1 },{ 336,150,3,3 },{ 348,150,1,2 },{ 349,150,2,3 },{ 351,150,1,2 },{ 361,150,3,3 },{ 364,150,1,1 },{ 373,150,1,2 },{ 374,150,2,3 },{ 376,150,1,2 },
            { 385,150,1,2 },{ 386,150,3,3 },{ 398,150,1,2 },{ 399,150,3,3 },{ 413,150,4,3 },{ 84,151,1,1 },{ 85,151,1,2 },{ 86,151,7,3 },{ 93,151,1,2 },{ 101,151,1,2 },
            { 102,151,5,3 },{ 107,151,1,2 },{ 115,151,7,3 },{ 124,151,1,1 },{ 125,151,5,3 },{ 130,151,1,2 },{ 137,151,5,3 },{ 142,151,1,2 },{ 148,151,1,1 },{ 149,151,6,3 },
            { 155,151,1,2 },{ 170,151,1,1 },{ 171,151,6,3 },{ 177,151,1,2 },{ 178,151,2,1 },{ 180,151,1,2 },{ 181,151,6,3 },{ 187,151,1,2 },{ 321,151,1,2 },{ 322,151,3,3 },
            { 325,151,1,1 },{ 335,151,1,2 },{ 336,151,3,3 },{ 348,151,3,3 },{ 351,151,1,1 },{ 360,151,1,1 },{ 361,151,3,3 },{ 364,151,1,1 },{ 373,151,3,3 },{ 376,151,1,2 },
            { 385,151,1,2 },{ 386,151,2,3 },{ 388,151,1,2 },{ 398,151,1,2 },{ 399,151,2,3 },{ 401,151,1,2 },{ 412,151,1,1 },{ 413,151,3,3 },{ 416,151,1,2 },{ 86,152,1,1 },
            { 87,152,6,3 },{ 93,152,1,1 },{ 101,152,6,3 },{ 107,152,1,1 },{ 114,152,1,1 },{ 115,152,6,3 },{ 121,152,1,2 },{ 124,152,1,2 },{ 125,152,5,3 },{ 130,152,1,1 },
            { 136,152,1,1 },{ 137,152,5,3 },{ 142,152,1,1 },{ 148,152,1,2 },{ 149,152,6,3 },{ 155,152,1,1 },{ 170,152,1,2 },{ 171,152,13,3 },{ 184,152,1,2 },{ 185,152,1,1 },
            { 321,152,1,2 },{ 322,152,3,3 },{ 335,152,3,3 },{ 338,152,1,2 },{ 347,152,1,1 },{ 348,152,3,3 },{ 351,152,1,1 },{ 360,152,1,1 },{ 361,152,3,3 },{ 372,152,1,1 },
            { 373,152,3,3 },{ 376,152,1,1 },{ 385,152,3,3 },{ 388,152,1,2 },{ 398,152,3,3 },{ 401,152,1,2 },{ 412,152,1,1 },{ 413,152,3,3 },{ 416,152,1,2 },{ 71,153,1,1 },
            { 72,153,2,2 },{ 87,153,1,2 },{ 88,153,5,3 },{ 93,153,1,1 },{ 101,153,6,3 },{ 107,153,1,1 },{ 114,153,1,2 },{ 115,153,6,3 },{ 121,153,1,2 },{ 124,153,1,2 },
            { 125,153,5,3 },{ 130,153,1,1 },{ 136,153,1,1 },{ 137,153,5,3 },{ 142,153,1,1 },{ 148,153,1,2 },{ 149,153,6,3 },{ 155,153,1,1 },{ 170,153,1,2 },{ 171,153,6,3 },
            { 177,153,4,2 },{ 181,153,2,1 },{ 321,153,4,3 },{ 335,153,3,3 },{ 338,153,1,1 },{ 347,153,1,1 },{ 348,153,3,3 },{ 360,153,1,2 },{ 361,153,3,3 },{ 372,153,1,1 },
            { 373,153,3,3 },{ 385,153,3,3 },{ 388,153,1,1 },{ 398,153,3,3 },{ 401,153,1,1 },{ 412,153,1,2 },{ 413,153,3,3 },{ 416,153,1,1 },{ 71,154,1,2 },{ 72,154,2,3 },
            { 87,154,1,2 },{ 88,154,5,3 },{ 100,154,1,1 },{ 101,154,6,3 },{ 107,154,1,1 },{ 114,154,7,3 },{ 124,154,6,3 },{ 136,154,1,2 },{ 137,154,5,3 },{ 148,154,1,2 },
            { 149,154,6,3 },{ 155,154,1,1 },{ 170,154,1,2 },{ 171,154,6,3 },{ 321,154,3,3 },{ 324,154,1,2 },{ 334,154,1,1 },{ 335,154,3,3 },{ 338,154,1,1 },{ 347,154,1,2 },
            { 348,154,3,3 },{ 360,154,1,2 },{ 361,154,2,3 },{ 363,154,1,2 },{ 372,154,1,2 },{ 373,154,3,3 },{ 384,154,1,1 },{ 385,154,3,3 },{ 388,154,1,1 },{ 397,154,1,1 },
            { 398,154,3,3 },{ 401,154,1,1 },{ 412,154,4,3 },{ 71,155,1,2 },{ 72,155,2,3 },{ 74,155,1,1 },{ 87,155,5,3 },{ 92,155,1,2 },{ 100,155,1,2 },{ 101,155,6,3 },
            { 107,155,1,1 },{ 113,155,1,1 },{ 114,155,6,3 },{ 120,155,1,2 },{ 124,155,6,3 },{ 136,155,5,3 },{ 141,155,1,2 },{ 148,155,1,2 },{ 149,155,6,3 },{ 155,155,1,1 },
            { 164,155,3,3 },{ 170,155,1,2 },{ 171,155,6,3 },{ 186,155,1,1 },{ 187,155,2,2 },{ 189,155,1,1 },{ 320,155,1,1 },{ 321,155,3,3 },{ 324,155,1,2 },{ 334,155,1,1 },
            { 335,155,3,3 },{ 338,155,1,1 },{ 347,155,3,3 },{ 350,155,1,2 },{ 360,155,3,3 },{ 363,155,1,2 },{ 372,155,1,2 },{ 373,155,2,3 },{ 375,155,1,2 },{ 384,155,1,2 },
            { 385,155,3,3 },{ 397,155,1,1 },{ 398,155,3,3 },{ 401,155,1,1 },{ 411,155,1,1 },{ 412,155,3,3 },{ 415,155,1,2 },{ 71,156,3,3 },{ 74,156,1,2 },{ 86,156,1,1 },
            { 87,156,5,3 },{ 100,156,1,2 },{ 101,156,6,3 },{ 107,156,1,1 },{ 113,156,1,2 },{ 114,156,6,3 },{ 124,156,6,3 },{ 135,156,1,2 },{ 136,156,5,3 },{ 141,156,1,2 },
            { 148,156,1,1 },{ 149,156,6,3 },{ 155,156,1,1 },{ 163,156,1,1 },{ 164,156,2,3 },{ 166,156,1,1 },{ 170,156,1,1 },{ 171,156,6,3 },{ 177,156,1,1 },{ 186,156,3,3 },
            { 320,156,1,2 },{ 321,156,3,3 },{ 324,156,1,1 },{ 334,156,1,2 },{ 335,156,3,3 },{ 346,156,1,1 },{ 347,156,3,3 },{ 350,156,1,2 },{ 359,156,1,1 },{ 360,156,3,3 },
            { 363,156,1,1 },{ 372,156,3,3 },{ 375,156,1,2 },{ 384,156,1,2 },{ 385,156,2,3 },{ 387,156,1,2 },{ 397,156,1,2 },{ 398,156,3,3 },{ 401,156,1,1 },{ 411,156,4,3 },
            { 71,157,4,3 },{ 75,157,1,1 },{ 86,157,5,3 },{ 91,157,1,1 },{ 100,157,7,3 },{ 107,157,1,2 },{ 112,157,1,1 },{ 113,157,6,3 },{ 119,157,1,1 },{ 124,157,1,2 },
            { 125,157,5,3 },{ 130,157,1,1 },{ 134,157,1,1 },{ 135,157,6,3 },{ 141,157,1,1 },{ 149,157,6,3 },{ 155,157,1,2 },{ 163,157,2,3 },{ 165,157,1,2 },{ 171,157,6,3 },
            { 177,157,1,1 },{ 185,157,1,2 },{ 186,157,2,3 },{ 188,157,1,1 },{ 320,157,1,2 },{ 321,157,3,3 },{ 334,157,1,2 },{ 335,157,3,3 },{ 346,157,4,3 },{ 350,157,1,1 },
            { 359,157,1,1 },{ 360,157,3,3 },{ 372,157,3,3 },{ 375,157,1,1 },{ 384,157,3,3 },{ 387,157,1,2 },{ 397,157,4,3 },{ 401,157,1,2 },{ 410,157,1,1 },{ 411,157,3,3 },
            { 414,157,1,2 },{ 70,158,1,1 },{ 71,158,5,3 },{ 76,158,1,2 },{ 84,158,1,1 },{ 85,158,5,3 },{ 90,158,1,1 },{ 100,158,8,3 },{ 108,158,1,2 },{ 109,158,2,1 },
            { 111,158,1,2 },{ 112,158,6,3 },{ 118,158,1,2 },{ 124,158,1,1 },{ 125,158,6,3 },{ 131,158,2,1 },{ 133,158,1,2 },{ 134,158,7,3 },{ 141,158,2,1 },{ 149,158,1,1 },
            { 150,158,6,3 },{ 156,158,1,1 },{ 161,158,1,1 },{ 162,158,3,3 },{ 171,158,1,2 },{ 172,158,6,3 },{ 178,158,1,1 },{ 184,158,1,2 },{ 185,158,2,3 },{ 187,158,1,1 },
            { 320,158,4,3 },{ 334,158,1,1 },{ 335,158,3,3 },{ 338,158,1,1 },{ 345,158,1,2 },{ 346,158,4,3 },{ 359,158,1,2 },{ 360,158,3,3 },{ 371,158,1,1 },{ 372,158,3,3 },
            { 384,158,3,3 },{ 387,158,1,1 },{ 397,158,5,3 },{ 409,158,1,1 },{ 410,158,3,3 },{ 413,158,1,2 },{ 70,159,1,1 },{ 71,159,8,3 },{ 79,159,4,2 },{ 83,159,6,3 },
            { 89,159,1,1 },{ 99,159,1,1 },{ 100,159,6,3 },{ 106,159,1,1 },{ 107,159,10,3 },{ 117,159,1,1 },{ 125,159,1,2 },{ 126,159,8,3 },{ 134,159,2,2 },{ 136,159,7,3 },
            { 143,159,1,1 },{ 150,159,1,1 },{ 151,159,6,3 },{ 157,159,4,2 },{ 161,159,2,3 },{ 163,159,1,2 },{ 172,159,1,2 },{ 173,159,6,3 },{ 179,159,4,2 },{ 183,159,3,3 },
            { 186,159,1,1 },{ 320,159,3,3 },{ 323,159,1,2 },{ 334,159,1,1 },{ 335,159,4,3 },{ 339,159,1,1 },{ 343,159,1,1 },{ 344,159,1,3 },{ 345,159,2,2 },{ 347,159,3,3 },
            { 359,159,1,2 },{ 360,159,2,3 },{ 362,159,1,2 },{ 371,159,1,2 },{ 372,159,3,3 },{ 383,159,1,1 },{ 384,159,3,3 },{ 387,159,1,1 },{ 396,159,1,1 },{ 397,159,3,3 },
            { 400,159,1,2 },{ 401,159,1,3 },{ 402,159,1,2 },{ 408,159,1,1 },{ 409,159,4,3 },{ 72,160,1,1 },{ 73,160,1,2 },{ 74,160,12,3 },{ 86,160,1,2 },{ 87,160,1,1 },
            { 99,160,1,1 },{ 100,160,6,3 },{ 107,160,1,1 },{ 108,160,7,3 },{ 115,160,1,2 },{ 126,160,1,2 },{ 127,160,6,3 },{ 133,160,1,2 },{ 135,160,1,2 },{ 136,160,7,3 },
            { 143,160,1,1 },{ 151,160,1,1 },{ 152,160,1,2 },{ 153,160,9,3 },{ 162,160,1,1 },{ 173,160,1,1 },{ 174,160,1,2 },{ 175,160,9,3 },{ 184,160,1,2 },{ 319,160,1,1 },
            { 320,160,3,3 },{ 323,160,1,2 },{ 335,160,9,3 },{ 344,160,1,2 },{ 346,160,1,2 },{ 347,160,6,3 },{ 359,160,3,3 },{ 362,160,1,2 },{ 371,160,1,2 },{ 372,160,2,3 },
            { 374,160,1,2 },{ 383,160,1,1 },{ 384,160,6,3 },{ 390,160,1,1 },{ 396,160,1,1 },{ 397,160,3,3 },{ 401,160,1,2 },{ 402,160,2,3 },{ 404,160,3,2 },{ 407,160,4,3 },
            { 411,160,1,2 },{ 76,161,4,1 },{ 80,161,1,2 },{ 81,161,4,1 },{ 99,161,1,2 },{ 100,161,5,3 },{ 105,161,1,2 },{ 109,161,2,1 },{ 111,161,1,2 },{ 112,161,2,1 },
            { 128,161,4,1 },{ 154,161,3,1 },{ 157,161,1,2 },{ 158,161,2,1 },{ 176,161,2,1 },{ 178,161,2,2 },{ 180,161,2,1 },{ 319,161,1,2 },{ 320,161,3,3 },{ 323,161,1,1 },
            { 336,161,1,2 },{ 337,161,6,3 },{ 343,161,1,1 },{ 346,161,7,3 },{ 359,161,3,3 },{ 362,161,1,1 },{ 371,161,3,3 },{ 374,161,1,2 },{ 383,161,1,2 },{ 384,161,6,3 },
            { 396,161,1,2 },{ 397,161,3,3 },{ 402,161,1,2 },{ 403,161,7,3 },{ 410,161,1,1 },{ 99,162,6,3 },{ 105,162,1,2 },{ 319,162,1,2 },{ 320,162,3,3 },{ 337,162,2,1 },
            { 339,162,1,2 },{ 340,162,2,1 },{ 396,162,3,3 },{ 399,162,1,2 },{ 404,162,2,1 },{ 406,162,1,2 },{ 407,162,2,1 },{ 99,163,6,3 },{ 105,163,1,1 },{ 319,163,3,3 },
            { 322,163,1,2 },{ 396,163,3,3 },{ 399,163,1,1 },{ 98,164,1,1 },{ 99,164,6,3 },{ 309,164,2,2 },{ 311,164,1,1 },{ 318,164,1,1 },{ 319,164,3,3 },{ 322,164,1,1 },
            { 395,164,1,1 },{ 396,164,3,3 },{ 399,164,1,1 },{ 98,165,1,1 },{ 99,165,6,3 },{ 309,165,2,3 },{ 311,165,1,1 },{ 318,165,1,2 },{ 319,165,3,3 },{ 395,165,1,1 },
            { 396,165,3,3 },{ 98,166,1,2 },{ 99,166,5,3 },{ 104,166,1,2 },{ 309,166,2,3 },{ 311,166,1,2 },{ 317,166,1,1 },{ 318,166,3,3 },{ 321,166,1,1 },{ 395,166,1,2 },
            { 396,166,3,3 },{ 98,167,6,3 },{ 104,167,1,2 },{ 308,167,1,1 },{ 309,167,3,3 },{ 312,167,1,1 },{ 316,167,1,1 },{ 317,167,3,3 },{ 320,167,1,2 },{ 395,167,1,2 },
            { 396,167,2,3 },{ 398,167,1,2 },{ 98,168,6,2 },{ 104,168,1,1 },{ 308,168,1,1 },{ 309,168,10,3 },{ 319,168,1,2 },{ 395,168,3,3 },{ 398,168,1,2 },{ 309,169,1,1 },
            { 310,169,1,2 },{ 311,169,5,3 },{ 316,169,2,2 },{ 394,169,1,1 },{ 395,169,3,3 },{ 398,169,1,1 },{ 317,186,11,1 },{ 338,186,9,1 },{ 349,186,1,1 },{ 350,186,1,2 },
            { 351,186,1,1 },{ 72,187,1,2 },{ 73,187,12,3 },{ 93,187,1,1 },{ 94,187,7,3 },{ 101,187,1,2 },{ 317,187,1,2 },{ 318,187,9,3 },{ 327,187,1,2 },{ 338,187,8,3 },
            { 346,187,1,1 },{ 348,187,1,1 },{ 349,187,3,3 },{ 352,187,1,1 },{ 72,188,12,3 },{ 84,188,1,2 },{ 93,188,1,1 },{ 94,188,7,3 },{ 101,188,1,2 },{ 317,188,3,2 },
            { 320,188,4,3 },{ 324,188,3,2 },{ 327,188,1,1 },{ 338,188,3,2 },{ 341,188,2,3 },{ 343,188,3,2 },{ 348,188,1,2 },{ 349,188,3,3 },{ 352,188,1,1 },{ 72,189,2,1 },
            { 74,189,1,2 },{ 75,189,7,3 },{ 82,189,2,1 },{ 94,189,2,1 },{ 96,189,1,2 },{ 97,189,2,3 },{ 99,189,2,1 },{ 320,189,4,3 },{ 324,189,1,1 },{ 340,189,1,2 },
            { 341,189,1,3 },{ 342,189,1,2 },{ 348,189,1,2 },{ 349,189,3,3 },{ 74,190,1,1 },{ 75,190,7,3 },{ 82,190,1,1 },{ 95,190,1,1 },{ 96,190,2,3 },{ 98,190,1,1 },
            { 320,190,4,3 },{ 324,190,1,2 },{ 340,190,2,3 },{ 342,190,1,1 },{ 349,190,2,2 },{ 75,191,7,3 },{ 82,191,1,1 },{ 95,191,1,2 },{ 96,191,1,3 },{ 97,191,1,2 },
            { 320,191,1,2 },{ 321,191,3,3 },{ 324,191,1,2 },{ 339,191,1,2 },{ 340,191,1,3 },{ 341,191,1,2 },{ 75,192,1,2 },{ 76,192,6,3 },{ 82,192,1,2 },{ 94,192,1,1 },
            { 95,192,2,3 },{ 97,192,1,1 },{ 320,192,1,1 },{ 321,192,4,3 },{ 338,192,1,1 },{ 339,192,2,3 },{ 75,193,1,2 },{ 76,193,7,3 },{ 94,193,2,3 },{ 96,193,1,2 },
            { 320,193,1,1 },{ 321,193,4,3 },{ 338,193,2,3 },{ 340,193,1,2 },{ 75,194,1,1 },{ 76,194,7,3 },{ 93,194,1,2 },{ 94,194,2,3 },{ 321,194,4,3 },{ 325,194,1,1 },
            { 337,194,1,1 },{ 338,194,2,3 },{ 345,194,6,1 },{ 365,194,1,1 },{ 366,194,6,2 },{ 372,194,1,1 },{ 381,194,5,1 },{ 396,194,3,1 },{ 406,194,4,1 },{ 76,195,7,3 },
            { 83,195,1,1 },{ 92,195,1,1 },{ 93,195,2,3 },{ 95,195,1,1 },{ 321,195,4,3 },{ 325,195,1,1 },{ 337,195,2,3 },{ 339,195,1,1 },{ 344,195,1,2 },{ 345,195,6,3 },
            { 351,195,1,1 },{ 363,195,1,1 },{ 364,195,10,3 },{ 374,195,1,1 },{ 380,195,1,2 },{ 381,195,5,3 },{ 395,195,1,1 },{ 396,195,2,3 },{ 398,195,1,2 },{ 405,195,1,2 },
            { 406,195,4,3 },{ 410,195,1,1 },{ 76,196,7,3 },{ 83,196,1,2 },{ 92,196,1,2 },{ 93,196,1,3 },{ 94,196,1,2 },{ 321,196,1,2 },{ 322,196,3,3 },{ 325,196,1,2 },
            { 336,196,1,2 },{ 337,196,1,3 },{ 338,196,1,2 },{ 344,196,3,2 },{ 347,196,4,3 },{ 361,196,1,1 },{ 362,196,3,3 },{ 365,196,1,2 },{ 366,196,2,1 },{ 369,196,2,1 },
            { 371,196,4,3 },{ 375,196,1,1 },{ 380,196,2,2 },{ 382,196,4,3 },{ 395,196,1,2 },{ 396,196,3,3 },{ 405,196,3,2 },{ 408,196,2,3 },{ 410,196,1,1 },{ 76,197,1,2 },
            { 77,197,6,3 },{ 83,197,1,2 },{ 91,197,1,1 },{ 92,197,2,3 },{ 94,197,1,1 },{ 321,197,1,2 },{ 322,197,4,3 },{ 335,197,1,1 },{ 336,197,2,3 },{ 338,197,1,1 },
            { 347,197,1,2 },{ 348,197,3,3 },{ 360,197,1,1 },{ 361,197,3,3 },{ 364,197,1,2 },{ 372,197,4,3 },{ 382,197,1,1 },{ 383,197,3,3 },{ 386,197,1,1 },{ 394,197,1,1 },
            { 395,197,4,3 },{ 407,197,1,1 },{ 408,197,2,3 },{ 76,198,1,1 },{ 77,198,7,3 },{ 91,198,2,3 },{ 93,198,1,2 },{ 321,198,1,1 },{ 322,198,4,3 },{ 335,198,1,2 },
            { 336,198,1,3 },{ 337,198,1,2 },{ 347,198,1,2 },{ 348,198,2,3 },{ 350,198,1,2 },{ 359,198,1,1 },{ 360,198,3,3 },{ 363,198,1,2 },{ 372,198,1,2 },{ 373,198,3,3 },
            { 376,198,1,1 },{ 382,198,1,1 },{ 383,198,3,3 },{ 386,198,1,1 },{ 394,198,1,2 },{ 395,198,4,3 },{ 399,198,1,1 },{ 407,198,1,2 },{ 408,198,1,3 },{ 409,198,1,2 },
            { 76,199,1,1 },{ 77,199,7,3 },{ 84,199,1,1 },{ 90,199,1,2 },{ 91,199,2,3 },{ 322,199,4,3 },{ 326,199,1,1 },{ 334,199,1,1 },{ 335,199,2,3 },{ 347,199,3,3 },
            { 350,199,1,1 },{ 359,199,4,3 },{ 372,199,1,1 },{ 373,199,3,3 },{ 376,199,1,1 },{ 383,199,3,3 },{ 386,199,1,1 },{ 393,199,1,1 },{ 394,199,5,3 },{ 399,199,1,1 },
            { 407,199,2,3 },{ 409,199,1,1 },{ 77,200,7,3 },{ 84,200,1,1 },{ 89,200,1,1 },{ 90,200,2,3 },{ 92,200,1,1 },{ 322,200,4,3 },{ 326,200,1,1 },{ 334,200,2,3 },
            { 336,200,1,1 },{ 346,200,1,1 },{ 347,200,3,3 },{ 350,200,1,1 },{ 358,200,1,2 },{ 359,200,3,3 },{ 362,200,1,2 },{ 372,200,1,2 },{ 373,200,3,3 },{ 376,200,1,1 },
            { 383,200,3,3 },{ 386,200,1,2 },{ 393,200,1,2 },{ 394,200,1,3 },{ 395,200,1,2 },{ 396,200,3,3 },{ 399,200,1,1 },{ 406,200,1,1 },{ 407,200,2,3 },{ 77,201,1,2 },
            { 78,201,6,3 },{ 84,201,1,2 },{ 89,201,1,2 },{ 90,201,1,3 },{ 91,201,1,2 },{ 322,201,1,2 },{ 323,201,3,3 },{ 326,201,1,2 },{ 333,201,1,2 },{ 334,201,2,3 },
            { 346,201,1,1 },{ 347,201,3,3 },{ 358,201,4,3 },{ 372,201,4,3 },{ 383,201,3,3 },{ 386,201,1,2 },{ 392,201,1,1 },{ 393,201,1,3 },{ 394,201,1,2 },{ 396,201,3,3 },
            { 399,201,1,2 },{ 406,201,1,2 },{ 407,201,1,3 },{ 408,201,1,2 },{ 77,202,1,2 },{ 78,202,7,3 },{ 88,202,1,1 },{ 89,202,2,3 },{ 322,202,1,2 },{ 323,202,3,3 },
            { 326,202,1,2 },{ 333,202,2,3 },{ 335,202,1,1 },{ 346,202,1,2 },{ 347,202,3,3 },{ 357,202,1,1 },{ 358,202,3,3 },{ 361,202,1,2 },{ 371,202,1,2 },{ 372,202,3,3 },
            { 375,202,1,2 },{ 383,202,1,2 },{ 384,202,3,3 },{ 392,202,1,2 },{ 393,202,1,3 },{ 394,202,1,1 },{ 396,202,3,3 },{ 399,202,1,2 },{ 406,202,2,3 },{ 408,202,1,1 },
            { 77,203,1,1 },{ 78,203,7,3 },{ 88,203,2,3 },{ 90,203,1,2 },{ 322,203,1,1 },{ 323,203,4,3 },{ 332,203,1,2 },{ 333,203,1,3 },{ 334,203,1,2 },{ 346,203,1,2 },
            { 347,203,2,3 },{ 349,203,1,2 },{ 357,203,1,2 },{ 358,203,3,3 },{ 361,203,1,2 },{ 369,203,1,2 },{ 370,203,4,3 },{ 374,203,1,2 },{ 383,203,1,2 },{ 384,203,3,3 },
            { 391,203,1,1 },{ 392,203,1,3 },{ 393,203,1,2 },{ 396,203,1,2 },{ 397,203,3,3 },{ 405,203,1,1 },{ 406,203,2,3 },{ 77,204,1,1 },{ 78,204,7,3 },{ 85,204,1,1 },
            { 87,204,1,2 },{ 88,204,2,3 },{ 322,204,1,1 },{ 323,204,4,3 },{ 327,204,1,1 },{ 331,204,1,1 },{ 332,204,2,3 },{ 346,204,3,3 },{ 349,204,1,2 },{ 357,204,4,3 },
            { 361,204,1,1 },{ 365,204,1,1 },{ 366,204,2,2 },{ 368,204,5,3 },{ 373,204,1,2 },{ 383,204,1,1 },{ 384,204,3,3 },{ 391,204,2,3 },{ 393,204,1,1 },{ 396,204,1,2 },
            { 397,204,3,3 },{ 405,204,2,3 },{ 407,204,1,2 },{ 78,205,7,3 },{ 85,205,2,1 },{ 87,205,2,3 },{ 89,205,1,1 },{ 323,205,4,3 },{ 327,205,1,1 },{ 331,205,1,2 },
            { 332,205,1,3 },{ 333,205,1,2 },{ 345,205,1,1 },{ 346,205,3,3 },{ 349,205,1,1 },{ 357,205,14,3 },{ 371,205,1,2 },{ 372,205,1,1 },{ 383,205,1,1 },{ 384,205,3,3 },
            { 387,205,1,1 },{ 390,205,1,1 },{ 391,205,1,3 },{ 392,205,1,2 },{ 396,205,1,2 },{ 397,205,3,3 },{ 404,205,1,1 },{ 405,205,2,3 },{ 407,205,1,1 },{ 78,206,1,2 },
            { 79,206,6,3 },{ 85,206,2,2 },{ 87,206,1,3 },{ 88,206,1,2 },{ 323,206,1,2 },{ 324,206,3,3 },{ 327,206,1,2 },{ 330,206,1,1 },{ 331,206,2,3 },{ 345,206,1,1 },
            { 346,206,3,3 },{ 356,206,1,1 },{ 357,206,9,3 },{ 366,206,2,2 },{ 368,206,2,1 },{ 383,206,1,1 },{ 384,206,3,3 },{ 387,206,1,1 },{ 390,206,2,3 },{ 392,206,1,1 },
            { 396,206,1,1 },{ 397,206,3,3 },{ 400,206,1,1 },{ 404,206,2,3 },{ 406,206,1,2 },{ 78,207,1,2 },{ 79,207,9,3 },{ 323,207,1,2 },{ 324,207,3,3 },{ 327,207,1,2 },
            { 330,207,2,3 },{ 332,207,1,1 },{ 345,207,1,2 },{ 346,207,3,3 },{ 356,207,1,1 },{ 357,207,3,3 },{ 360,207,1,2 },{ 361,207,1,1 },{ 384,207,3,3 },{ 387,207,1,2 },
            { 389,207,1,1 },{ 390,207,1,3 },{ 391,207,1,2 },{ 396,207,1,1 },{ 397,207,3,3 },{ 400,207,1,1 },{ 403,207,1,2 },{ 404,207,2,3 },{ 406,207,1,1 },{ 78,208,1,1 },
            { 79,208,8,3 },{ 87,208,1,2 },{ 323,208,1,1 },{ 324,208,4,3 },{ 329,208,1,2 },{ 330,208,1,3 },{ 331,208,1,2 },{ 345,208,1,2 },{ 346,208,2,3 },{ 348,208,1,2 },
            { 356,208,1,1 },{ 357,208,3,3 },{ 360,208,1,2 },{ 384,208,3,3 },{ 387,208,1,2 },{ 389,208,2,3 },{ 397,208,3,3 },{ 400,208,1,2 },{ 402,208,1,1 },{ 403,208,2,3 },
            { 405,208,1,2 },{ 79,209,8,3 },{ 323,209,1,1 },{ 324,209,4,3 },{ 328,209,1,1 },{ 329,209,2,3 },{ 331,209,1,1 },{ 345,209,3,3 },{ 348,209,1,2 },{ 357,209,3,3 },
            { 360,209,1,2 },{ 384,209,1,2 },{ 385,209,2,3 },{ 387,209,2,2 },{ 389,209,1,3 },{ 390,209,1,2 },{ 397,209,3,3 },{ 400,209,1,2 },{ 401,209,1,1 },{ 402,209,3,3 },
            { 79,210,7,3 },{ 86,210,1,1 },{ 324,210,6,3 },{ 330,210,1,2 },{ 345,210,3,3 },{ 348,210,1,1 },{ 357,210,4,3 },{ 371,210,2,2 },{ 373,210,1,1 },{ 384,210,1,2 },
            { 385,210,5,3 },{ 397,210,7,3 },{ 404,210,1,1 },{ 79,211,1,2 },{ 80,211,5,3 },{ 85,211,1,2 },{ 324,211,6,3 },{ 344,211,1,1 },{ 345,211,3,3 },{ 357,211,1,2 },
            { 358,211,3,3 },{ 361,211,1,1 },{ 370,211,1,2 },{ 371,211,2,3 },{ 384,211,1,2 },{ 385,211,4,3 },{ 389,211,1,2 },{ 397,211,1,2 },{ 398,211,5,3 },{ 403,211,1,2 },
            { 79,212,1,1 },{ 80,212,5,3 },{ 324,212,1,2 },{ 325,212,4,3 },{ 329,212,1,2 },{ 344,212,1,2 },{ 345,212,3,3 },{ 358,212,4,3 },{ 369,212,1,2 },{ 370,212,2,3 },
            { 372,212,1,1 },{ 384,212,1,1 },{ 385,212,4,3 },{ 397,212,1,2 },{ 398,212,5,3 },{ 79,213,1,1 },{ 80,213,4,3 },{ 84,213,1,1 },{ 324,213,1,2 },{ 325,213,4,3 },
            { 344,213,1,2 },{ 345,213,6,3 },{ 359,213,4,3 },{ 363,213,1,2 },{ 364,213,3,1 },{ 367,213,1,2 },{ 368,213,3,3 },{ 371,213,1,1 },{ 384,213,1,1 },{ 385,213,3,3 },
            { 388,213,1,2 },{ 397,213,1,1 },{ 398,213,4,3 },{ 324,214,1,1 },{ 325,214,3,3 },{ 328,214,1,1 },{ 344,214,7,3 },{ 360,214,1,2 },{ 361,214,8,3 },{ 369,214,1,2 },
            { 385,214,3,3 },{ 397,214,1,1 },{ 398,214,3,3 },{ 401,214,1,1 },{ 362,215,2,1 },{ 364,215,1,2 },{ 365,215,3,1 },{ 326,239,1,1 },{ 327,239,2,2 },{ 329,239,4,3 },
            { 333,239,2,2 },{ 335,239,2,1 },{ 74,240,1,2 },{ 75,240,8,3 },{ 95,240,1,2 },{ 96,240,9,3 },{ 324,240,1,2 },{ 325,240,13,3 },{ 338,240,1,2 },{ 339,240,1,1 },
            { 74,241,9,3 },{ 83,241,1,2 },{ 95,241,1,2 },{ 96,241,8,3 },{ 104,241,1,2 },{ 322,241,1,1 },{ 323,241,4,3 },{ 327,241,1,2 },{ 328,241,1,1 },{ 332,241,2,1 },
            { 334,241,1,2 },{ 335,241,4,3 },{ 339,241,1,2 },{ 74,242,3,1 },{ 77,242,1,2 },{ 78,242,6,3 },{ 84,242,1,1 },{ 95,242,3,1 },{ 98,242,1,2 },{ 99,242,2,3 },
            { 101,242,3,1 },{ 321,242,1,1 },{ 322,242,3,3 },{ 325,242,1,2 },{ 335,242,1,2 },{ 336,242,3,3 },{ 339,242,1,2 },{ 77,243,8,3 },{ 98,243,1,2 },{ 99,243,2,3 },
            { 321,243,3,3 },{ 324,243,1,2 },{ 336,243,1,2 },{ 337,243,2,3 },{ 339,243,1,1 },{ 77,244,8,3 },{ 85,244,1,2 },{ 98,244,2,3 },{ 100,244,1,2 },{ 320,244,1,2 },
            { 321,244,3,3 },{ 336,244,1,1 },{ 337,244,2,3 },{ 339,244,1,1 },{ 76,245,1,1 },{ 77,245,9,3 },{ 86,245,1,1 },{ 98,245,2,3 },{ 100,245,1,1 },{ 320,245,3,3 },
            { 323,245,1,2 },{ 336,245,1,1 },{ 337,245,2,3 },{ 76,246,1,2 },{ 77,246,10,3 },{ 97,246,1,1 },{ 98,246,2,3 },{ 100,246,1,1 },{ 319,246,1,1 },{ 320,246,3,3 },
            { 323,246,1,1 },{ 336,246,1,1 },{ 337,246,2,2 },{ 76,247,1,2 },{ 77,247,10,3 },{ 87,247,1,2 },{ 97,247,1,1 },{ 98,247,2,3 },{ 319,247,1,1 },{ 320,247,3,3 },
            { 323,247,1,1 },{ 345,247,7,1 },{ 355,247,1,1 },{ 356,247,5,2 },{ 377,247,1,1 },{ 378,247,5,2 },{ 383,247,1,1 },{ 393,247,5,1 },{ 408,247,3,1 },{ 418,247,4,1 },
            { 76,248,2,3 },{ 78,248,2,2 },{ 80,248,8,3 },{ 88,248,1,1 },{ 97,248,1,2 },{ 98,248,2,3 },{ 319,248,1,2 },{ 320,248,3,3 },{ 323,248,1,2 },{ 345,248,1,2 },
            { 346,248,6,3 },{ 354,248,1,2 },{ 355,248,7,3 },{ 362,248,1,1 },{ 375,248,1,1 },{ 376,248,9,3 },{ 385,248,1,2 },{ 392,248,1,2 },{ 393,248,5,3 },{ 407,248,1,1 },
            { 408,248,2,3 },{ 410,248,1,2 },{ 417,248,1,2 },{ 418,248,4,3 },{ 422,248,1,1 },{ 76,249,2,3 },{ 78,249,1,1 },{ 80,249,9,3 },{ 97,249,2,3 },{ 99,249,1,2 },
            { 319,249,1,1 },{ 320,249,4,3 },{ 324,249,1,2 },{ 345,249,3,2 },{ 348,249,4,3 },{ 353,249,3,3 },{ 356,249,2,2 },{ 358,249,5,3 },{ 373,249,1,1 },{ 374,249,4,3 },
            { 378,249,2,1 },{ 381,249,1,1 },{ 382,249,1,2 },{ 383,249,3,3 },{ 386,249,1,2 },{ 392,249,2,2 },{ 394,249,4,3 },{ 407,249,1,2 },{ 408,249,3,3 },{ 417,249,3,2 },
            { 420,249,2,3 },{ 422,249,1,1 },{ 75,250,1,1 },{ 76,250,2,3 },{ 78,250,1,1 },{ 80,250,1,1 },{ 81,250,8,3 },{ 89,250,1,2 },{ 97,250,2,3 },{ 99,250,1,1 },
            { 319,250,1,1 },{ 320,250,6,3 },{ 326,250,1,1 },{ 348,250,3,3 },{ 351,250,3,2 },{ 354,250,1,1 },{ 359,250,1,2 },{ 360,250,3,3 },{ 363,250,1,1 },{ 372,250,1,1 },
            { 373,250,3,3 },{ 376,250,1,2 },{ 383,250,1,1 },{ 384,250,3,3 },{ 387,250,1,2 },{ 394,250,1,1 },{ 395,250,3,3 },{ 398,250,1,1 },{ 406,250,1,1 },{ 407,250,4,3 },
            { 419,250,1,1 },{ 420,250,2,3 },{ 75,251,1,2 },{ 76,251,2,3 },{ 81,251,1,2 },{ 82,251,8,3 },{ 90,251,1,1 },{ 96,251,1,1 },{ 97,251,2,3 },{ 99,251,1,1 },
            { 320,251,1,2 },{ 321,251,7,3 },{ 328,251,1,2 },{ 329,251,1,1 },{ 348,251,4,3 },{ 352,251,1,2 },{ 360,251,3,3 },{ 363,251,1,2 },{ 371,251,1,1 },{ 372,251,3,3 },
            { 375,251,1,2 },{ 384,251,1,2 },{ 385,251,3,3 },{ 394,251,1,1 },{ 395,251,3,3 },{ 398,251,1,1 },{ 406,251,1,2 },{ 407,251,4,3 },{ 411,251,1,1 },{ 419,251,1,2 },
            { 420,251,1,3 },{ 421,251,1,2 },{ 75,252,1,2 },{ 76,252,2,3 },{ 82,252,9,3 },{ 96,252,1,1 },{ 97,252,2,3 },{ 321,252,10,3 },{ 331,252,1,2 },{ 332,252,1,1 },
            { 347,252,1,1 },{ 348,252,4,3 },{ 360,252,3,3 },{ 363,252,1,2 },{ 371,252,4,3 },{ 384,252,1,1 },{ 385,252,3,3 },{ 388,252,1,1 },{ 395,252,3,3 },{ 398,252,1,1 },
            { 405,252,1,1 },{ 406,252,5,3 },{ 411,252,1,1 },{ 419,252,2,3 },{ 421,252,1,1 },{ 75,253,2,3 },{ 77,253,1,2 },{ 82,253,1,1 },{ 83,253,8,3 },{ 91,253,1,2 },
            { 96,253,1,2 },{ 97,253,2,3 },{ 322,253,1,2 },{ 323,253,11,3 },{ 334,253,1,1 },{ 347,253,1,1 },{ 348,253,3,3 },{ 351,253,1,1 },{ 360,253,3,3 },{ 363,253,1,2 },
            { 370,253,1,2 },{ 371,253,3,3 },{ 374,253,1,1 },{ 384,253,1,1 },{ 385,253,3,3 },{ 388,253,1,2 },{ 395,253,3,3 },{ 398,253,1,2 },{ 405,253,1,2 },{ 406,253,1,3 },
            { 407,253,1,2 },{ 408,253,3,3 },{ 411,253,1,1 },{ 418,253,1,1 },{ 419,253,2,3 },{ 75,254,2,3 },{ 77,254,1,1 },{ 83,254,1,2 },{ 84,254,8,3 },{ 92,254,1,1 },
            { 96,254,2,3 },{ 98,254,1,2 },{ 324,254,1,1 },{ 325,254,1,2 },{ 326,254,10,3 },{ 347,254,1,2 },{ 348,254,3,3 },{ 360,254,3,3 },{ 363,254,1,1 },{ 370,254,4,3 },
            { 384,254,1,1 },{ 385,254,3,3 },{ 388,254,1,2 },{ 395,254,3,3 },{ 398,254,1,2 },{ 404,254,1,1 },{ 405,254,1,3 },{ 406,254,1,2 },{ 408,254,3,3 },{ 411,254,1,2 },
            { 418,254,1,2 },{ 419,254,1,3 },{ 420,254,1,2 },{ 74,255,1,1 },{ 75,255,2,3 },{ 77,255,1,1 },{ 84,255,9,3 },{ 96,255,2,3 },{ 98,255,1,2 },{ 327,255,1,1 },
            { 328,255,1,2 },{ 329,255,8,3 },{ 347,255,1,2 },{ 348,255,2,3 },{ 350,255,1,2 },{ 359,255,1,1 },{ 360,255,3,3 },{ 363,255,1,1 },{ 369,255,1,1 },{ 370,255,3,3 },
            { 373,255,1,2 },{ 384,255,1,1 },{ 385,255,3,3 },{ 388,255,1,2 },{ 395,255,1,2 },{ 396,255,3,3 },{ 404,255,1,2 },{ 405,255,1,3 },{ 406,255,1,1 },{ 408,255,3,3 },
            { 411,255,1,2 },{ 418,255,2,3 },{ 420,255,1,1 },{ 74,256,1,1 },{ 75,256,2,3 },{ 84,256,1,1 },{ 85,256,8,3 },{ 93,256,1,2 },{ 95,256,1,1 },{ 96,256,2,3 },
            { 98,256,1,1 },{ 330,256,1,1 },{ 331,256,6,3 },{ 337,256,1,1 },{ 347,256,3,3 },{ 350,256,1,1 },{ 359,256,1,1 },{ 360,256,3,3 },{ 369,256,1,2 },{ 370,256,3,3 },
            { 373,256,1,1 },{ 384,256,1,1 },{ 385,256,3,3 },{ 388,256,1,2 },{ 395,256,1,2 },{ 396,256,3,3 },{ 403,256,1,1 },{ 404,256,1,3 },{ 405,256,1,2 },{ 408,256,1,2 },
            { 409,256,3,3 },{ 417,256,1,1 },{ 418,256,2,3 },{ 74,257,1,2 },{ 75,257,2,3 },{ 85,257,1,2 },{ 86,257,8,3 },{ 94,257,2,1 },{ 96,257,2,3 },{ 332,257,1,2 },
            { 333,257,4,3 },{ 337,257,1,2 },{ 346,257,1,1 },{ 347,257,3,3 },{ 350,257,1,1 },{ 359,257,1,2 },{ 360,257,3,3 },{ 369,257,4,3 },{ 384,257,1,2 },{ 385,257,3,3 },
            { 388,257,1,2 },{ 395,257,1,1 },{ 396,257,3,3 },{ 403,257,2,3 },{ 405,257,1,1 },{ 408,257,1,2 },{ 409,257,3,3 },{ 417,257,2,3 },{ 419,257,1,2 },{ 74,258,2,3 },
            { 76,258,1,2 },{ 86,258,8,3 },{ 94,258,2,2 },{ 96,258,2,3 },{ 333,258,1,2 },{ 334,258,3,3 },{ 337,258,1,2 },{ 346,258,1,1 },{ 347,258,3,3 },{ 359,258,1,2 },
            { 360,258,2,3 },{ 362,258,1,2 },{ 369,258,4,3 },{ 384,258,1,2 },{ 385,258,3,3 },{ 388,258,1,1 },{ 395,258,1,1 },{ 396,258,3,3 },{ 399,258,1,1 },{ 402,258,1,1 },
            { 403,258,1,3 },{ 404,258,1,2 },{ 408,258,1,2 },{ 409,258,3,3 },{ 416,258,1,1 },{ 417,258,2,3 },{ 419,258,1,1 },{ 74,259,2,3 },{ 76,259,1,1 },{ 86,259,1,1 },
            { 87,259,10,3 },{ 97,259,1,2 },{ 333,259,1,1 },{ 334,259,3,3 },{ 337,259,1,2 },{ 346,259,1,2 },{ 347,259,3,3 },{ 359,259,3,3 },{ 362,259,1,2 },{ 368,259,1,1 },
            { 369,259,3,3 },{ 372,259,1,2 },{ 384,259,4,3 },{ 395,259,1,1 },{ 396,259,3,3 },{ 399,259,1,1 },{ 402,259,2,3 },{ 404,259,1,1 },{ 408,259,1,1 },{ 409,259,3,3 },
            { 412,259,1,1 },{ 416,259,2,3 },{ 418,259,1,2 },{ 73,260,1,1 },{ 74,260,2,3 },{ 76,260,1,1 },{ 87,260,1,2 },{ 88,260,9,3 },{ 97,260,1,2 },{ 317,260,1,2 },
            { 318,260,1,3 },{ 319,260,1,1 },{ 333,260,1,1 },{ 334,260,3,3 },{ 337,260,1,2 },{ 346,260,1,2 },{ 347,260,2,3 },{ 349,260,1,2 },{ 358,260,1,1 },{ 359,260,3,3 },
            { 362,260,1,1 },{ 368,260,1,1 },{ 369,260,3,3 },{ 372,260,1,2 },{ 383,260,1,1 },{ 384,260,3,3 },{ 387,260,1,2 },{ 396,260,3,3 },{ 399,260,1,2 },{ 401,260,1,1 },
            { 402,260,1,3 },{ 403,260,1,2 },{ 408,260,1,1 },{ 409,260,3,3 },{ 412,260,1,1 },{ 415,260,1,2 },{ 416,260,2,3 },{ 418,260,1,1 },{ 73,261,1,1 },{ 74,261,2,3 },
            { 88,261,9,3 },{ 97,261,1,1 },{ 317,261,2,3 },{ 319,261,1,1 },{ 333,261,1,1 },{ 334,261,3,3 },{ 337,261,1,1 },{ 346,261,3,3 },{ 349,261,1,2 },{ 358,261,1,1 },
            { 359,261,3,3 },{ 368,261,1,1 },{ 369,261,3,3 },{ 372,261,1,2 },{ 383,261,1,2 },{ 384,261,3,3 },{ 387,261,1,1 },{ 396,261,3,3 },{ 399,261,1,2 },{ 401,261,2,3 },
            { 409,261,3,3 },{ 412,261,1,2 },{ 414,261,1,1 },{ 415,261,2,3 },{ 417,261,1,2 },{ 73,262,1,2 },{ 74,262,2,3 },{ 88,262,1,1 },{ 89,262,8,3 },{ 317,262,2,3 },
            { 319,262,1,1 },{ 333,262,1,2 },{ 334,262,3,3 },{ 345,262,1,1 },{ 346,262,3,3 },{ 349,262,1,1 },{ 358,262,1,2 },{ 359,262,3,3 },{ 369,262,3,3 },{ 372,262,1,2 },
            { 383,262,3,3 },{ 386,262,1,2 },{ 396,262,1,2 },{ 397,262,2,3 },{ 399,262,2,2 },{ 401,262,1,3 },{ 402,262,1,2 },{ 409,262,3,3 },{ 412,262,1,2 },{ 413,262,1,1 },
            { 414,262,3,3 },{ 73,263,2,3 },{ 75,263,1,2 },{ 89,263,1,2 },{ 90,263,7,3 },{ 316,263,1,1 },{ 317,263,2,3 },{ 319,263,1,2 },{ 332,263,1,1 },{ 333,263,3,3 },
            { 336,263,1,1 },{ 345,263,1,1 },{ 346,263,3,3 },{ 358,263,1,2 },{ 359,263,2,3 },{ 361,263,1,2 },{ 369,263,4,3 },{ 382,263,1,2 },{ 383,263,3,3 },{ 386,263,1,1 },
            { 396,263,1,2 },{ 397,263,5,3 },{ 409,263,7,3 },{ 416,263,1,1 },{ 70,264,3,1 },{ 73,264,2,3 },{ 75,264,1,2 },{ 76,264,2,1 },{ 90,264,6,3 },{ 96,264,1,2 },
            { 316,264,1,1 },{ 317,264,3,3 },{ 320,264,1,1 },{ 331,264,1,1 },{ 332,264,3,3 },{ 335,264,1,2 },{ 345,264,1,2 },{ 346,264,3,3 },{ 358,264,3,3 },{ 361,264,1,2 },
            { 369,264,1,2 },{ 370,264,3,3 },{ 373,264,1,1 },{ 381,264,1,1 },{ 382,264,3,3 },{ 385,264,1,1 },{ 396,264,1,2 },{ 397,264,4,3 },{ 401,264,1,2 },{ 409,264,1,2 },
            { 410,264,5,3 },{ 415,264,1,2 },{ 69,265,1,2 },{ 70,265,8,3 },{ 78,265,1,2 },{ 90,265,1,1 },{ 91,265,5,3 },{ 96,265,1,2 },{ 316,265,1,2 },{ 317,265,4,3 },
            { 321,265,1,1 },{ 330,265,1,2 },{ 331,265,3,3 },{ 334,265,1,2 },{ 345,265,1,2 },{ 346,265,2,3 },{ 348,265,1,2 },{ 358,265,3,3 },{ 361,265,1,1 },{ 370,265,4,3 },
            { 380,265,1,1 },{ 381,265,3,3 },{ 384,265,1,1 },{ 396,265,1,1 },{ 397,265,4,3 },{ 409,265,1,2 },{ 410,265,5,3 },{ 69,266,9,3 },{ 78,266,1,2 },{ 91,266,1,2 },
            { 92,266,4,3 },{ 96,266,1,1 },{ 316,266,1,2 },{ 317,266,6,3 },{ 323,266,2,2 },{ 325,266,1,1 },{ 326,266,3,2 },{ 329,266,4,3 },{ 333,266,1,2 },{ 345,266,3,3 },
            { 348,266,1,2 },{ 357,266,1,1 },{ 358,266,6,3 },{ 364,266,1,1 },{ 371,266,4,3 },{ 375,266,1,2 },{ 376,266,2,1 },{ 378,266,1,2 },{ 379,266,4,3 },{ 383,266,1,1 },
            { 396,266,1,1 },{ 397,266,3,3 },{ 400,266,1,2 },{ 409,266,1,1 },{ 410,266,4,3 },{ 318,267,1,1 },{ 319,267,1,2 },{ 320,267,11,3 },{ 331,267,1,2 },{ 345,267,3,3 },
            { 348,267,1,1 },{ 357,267,1,2 },{ 358,267,6,3 },{ 372,267,1,2 },{ 373,267,8,3 },{ 381,267,1,1 },{ 397,267,3,3 },{ 409,267,1,1 },{ 410,267,3,3 },{ 413,267,1,1 },
            { 321,268,3,1 },{ 324,268,2,2 },{ 326,268,3,1 },{ 374,268,2,1 },{ 376,268,1,2 },{ 377,268,3,1 },{ 350,291,7,2 },{ 450,291,1,1 },{ 451,291,6,2 },{ 457,291,1,1 },
            { 329,292,1,1 },{ 330,292,3,2 },{ 333,292,3,3 },{ 336,292,3,2 },{ 339,292,1,1 },{ 349,292,1,1 },{ 350,292,6,3 },{ 356,292,1,2 },{ 450,292,1,2 },{ 451,292,6,3 },
            { 457,292,1,1 },{ 73,293,26,3 },{ 99,293,1,2 },{ 327,293,1,2 },{ 328,293,13,3 },{ 341,293,1,2 },{ 342,293,1,1 },{ 350,293,3,1 },{ 353,293,3,3 },{ 356,293,1,1 },
            { 450,293,3,1 },{ 453,293,1,2 },{ 454,293,3,3 },{ 72,294,1,1 },{ 73,294,26,3 },{ 99,294,1,1 },{ 325,294,1,2 },{ 326,294,4,3 },{ 330,294,1,2 },{ 331,294,2,1 },
            { 335,294,2,1 },{ 337,294,1,2 },{ 338,294,6,3 },{ 344,294,1,1 },{ 352,294,1,1 },{ 353,294,3,3 },{ 356,294,1,1 },{ 453,294,1,2 },{ 454,294,2,3 },{ 456,294,1,2 },
            { 72,295,1,1 },{ 73,295,2,3 },{ 75,295,8,2 },{ 83,295,6,3 },{ 89,295,8,2 },{ 97,295,2,3 },{ 99,295,1,1 },{ 323,295,1,1 },{ 324,295,4,3 },{ 328,295,1,1 },
            { 338,295,1,1 },{ 339,295,5,3 },{ 344,295,1,1 },{ 352,295,1,1 },{ 353,295,3,3 },{ 453,295,3,3 },{ 456,295,1,2 },{ 72,296,1,2 },{ 73,296,1,3 },{ 74,296,1,2 },
            { 82,296,1,2 },{ 83,296,6,3 },{ 89,296,1,1 },{ 96,296,1,1 },{ 97,296,2,3 },{ 322,296,1,1 },{ 323,296,3,3 },{ 326,296,1,2 },{ 340,296,4,3 },{ 352,296,1,2 },
            { 353,296,3,3 },{ 453,296,3,3 },{ 456,296,1,1 },{ 72,297,1,2 },{ 73,297,1,3 },{ 74,297,1,2 },{ 82,297,7,3 },{ 96,297,1,2 },{ 97,297,2,3 },{ 321,297,1,1 },
            { 322,297,3,3 },{ 325,297,1,2 },{ 340,297,1,2 },{ 341,297,3,3 },{ 352,297,1,2 },{ 353,297,2,3 },{ 355,297,1,2 },{ 452,297,1,1 },{ 453,297,3,3 },{ 456,297,1,1 },
            { 72,298,2,3 },{ 74,298,1,1 },{ 81,298,1,1 },{ 82,298,6,3 },{ 88,298,1,2 },{ 96,298,1,2 },{ 97,298,1,3 },{ 98,298,1,2 },{ 320,298,1,1 },{ 321,298,3,3 },
            { 324,298,1,2 },{ 340,298,1,1 },{ 341,298,2,3 },{ 343,298,1,2 },{ 352,298,3,3 },{ 355,298,1,1 },{ 452,298,1,1 },{ 453,298,3,3 },{ 72,299,2,2 },{ 74,299,1,1 },
            { 81,299,1,1 },{ 82,299,6,3 },{ 88,299,1,2 },{ 96,299,2,2 },{ 98,299,1,1 },{ 320,299,1,2 },{ 321,299,3,3 },{ 324,299,1,1 },{ 341,299,2,3 },{ 343,299,1,2 },
            { 351,299,1,1 },{ 352,299,3,3 },{ 355,299,1,1 },{ 452,299,1,2 },{ 453,299,2,3 },{ 455,299,1,2 },{ 81,300,1,2 },{ 82,300,6,3 },{ 88,300,1,1 },{ 319,300,1,1 },
            { 320,300,3,3 },{ 323,300,1,2 },{ 341,300,2,3 },{ 343,300,1,1 },{ 351,300,1,1 },{ 352,300,3,3 },{ 371,300,1,1 },{ 372,300,7,2 },{ 379,300,1,1 },{ 390,300,1,1 },
            { 391,300,6,2 },{ 397,300,1,1 },{ 410,300,1,1 },{ 411,300,6,2 },{ 417,300,1,1 },{ 442,300,1,1 },{ 443,300,5,2 },{ 448,300,1,1 },{ 452,300,3,3 },{ 455,300,1,2 },
            { 469,300,1,1 },{ 470,300,5,2 },{ 475,300,1,1 },{ 486,300,7,1 },{ 496,300,1,1 },{ 497,300,4,2 },{ 501,300,1,1 },{ 509,300,4,2 },{ 513,300,1,1 },{ 530,300,1,1 },
            { 531,300,6,2 },{ 537,300,1,1 },{ 81,301,1,2 },{ 82,301,6,3 },{ 88,301,1,1 },{ 319,301,4,3 },{ 351,301,1,2 },{ 352,301,3,3 },{ 369,301,1,2 },{ 370,301,9,3 },
            { 379,301,1,1 },{ 388,301,1,1 },{ 389,301,10,3 },{ 399,301,1,2 },{ 400,301,1,1 },{ 408,301,1,1 },{ 409,301,10,3 },{ 419,301,1,2 },{ 420,301,1,1 },{ 441,301,1,2 },
            { 442,301,7,3 },{ 449,301,1,2 },{ 452,301,3,3 },{ 455,301,1,1 },{ 467,301,1,1 },{ 468,301,9,3 },{ 477,301,1,2 },{ 486,301,7,3 },{ 495,301,1,2 },{ 496,301,7,3 },
            { 507,301,1,2 },{ 508,301,7,3 },{ 515,301,1,1 },{ 528,301,1,1 },{ 529,301,10,3 },{ 539,301,1,1 },{ 81,302,7,3 },{ 318,302,1,1 },{ 319,302,3,3 },{ 322,302,1,2 },
            { 351,302,1,2 },{ 352,302,2,3 },{ 354,302,1,2 },{ 367,302,1,1 },{ 368,302,3,3 },{ 371,302,1,2 },{ 372,302,2,1 },{ 375,302,1,1 },{ 376,302,3,3 },{ 379,302,1,1 },
            { 387,302,1,2 },{ 388,302,2,3 },{ 390,302,1,2 },{ 391,302,2,1 },{ 395,302,1,1 },{ 396,302,1,2 },{ 397,302,3,3 },{ 400,302,1,2 },{ 407,302,1,2 },{ 408,302,2,3 },
            { 410,302,1,2 },{ 411,302,2,1 },{ 415,302,1,1 },{ 416,302,1,2 },{ 417,302,3,3 },{ 420,302,1,2 },{ 439,302,1,1 },{ 440,302,4,3 },{ 444,302,1,2 },{ 445,302,2,1 },
            { 447,302,1,2 },{ 448,302,2,3 },{ 450,302,1,2 },{ 451,302,1,1 },{ 452,302,3,3 },{ 455,302,1,1 },{ 465,302,1,1 },{ 466,302,4,3 },{ 470,302,2,1 },{ 473,302,1,1 },
            { 474,302,1,2 },{ 475,302,3,3 },{ 478,302,1,2 },{ 486,302,3,2 },{ 489,302,4,3 },{ 494,302,1,2 },{ 495,302,2,3 },{ 497,302,1,2 },{ 498,302,5,3 },{ 503,302,1,2 },
            { 506,302,1,2 },{ 507,302,9,3 },{ 526,302,1,1 },{ 527,302,3,3 },{ 530,302,1,2 },{ 531,302,2,1 },{ 534,302,2,1 },{ 536,302,4,3 },{ 540,302,1,1 },{ 81,303,7,3 },
            { 318,303,4,3 },{ 322,303,1,1 },{ 351,303,3,3 },{ 354,303,1,2 },{ 366,303,1,2 },{ 367,303,2,3 },{ 369,303,1,2 },{ 370,303,1,1 },{ 376,303,3,3 },{ 386,303,1,2 },
            { 387,303,2,3 },{ 389,303,1,2 },{ 397,303,1,2 },{ 398,303,2,3 },{ 400,303,1,1 },{ 406,303,1,2 },{ 407,303,2,3 },{ 409,303,1,2 },{ 417,303,1,2 },{ 418,303,2,3 },
            { 420,303,1,1 },{ 438,303,1,1 },{ 439,303,3,3 },{ 442,303,1,2 },{ 449,303,1,2 },{ 450,303,1,3 },{ 451,303,1,2 },{ 452,303,3,3 },{ 464,303,1,1 },{ 465,303,3,3 },
            { 468,303,1,2 },{ 475,303,1,1 },{ 476,303,3,3 },{ 479,303,1,2 },{ 489,303,3,3 },{ 492,303,3,2 },{ 495,303,1,1 },{ 499,303,1,1 },{ 500,303,4,3 },{ 505,303,1,2 },
            { 506,303,1,3 },{ 507,303,1,1 },{ 512,303,1,2 },{ 513,303,3,3 },{ 516,303,1,1 },{ 525,303,1,1 },{ 526,303,3,3 },{ 529,303,1,2 },{ 537,303,4,3 },{ 80,304,1,1 },
            { 81,304,6,3 },{ 87,304,1,2 },{ 317,304,1,1 },{ 318,304,4,3 },{ 350,304,1,1 },{ 351,304,3,3 },{ 354,304,1,1 },{ 365,304,3,3 },{ 368,304,1,2 },{ 375,304,1,1 },
            { 376,304,3,3 },{ 385,304,1,1 },{ 386,304,3,3 },{ 397,304,1,1 },{ 398,304,2,3 },{ 400,304,1,1 },{ 405,304,1,1 },{ 406,304,3,3 },{ 417,304,1,1 },{ 418,304,2,3 },
            { 420,304,1,1 },{ 437,304,1,1 },{ 438,304,3,3 },{ 441,304,1,2 },{ 450,304,5,3 },{ 463,304,1,1 },{ 464,304,3,3 },{ 467,304,1,2 },{ 476,304,1,2 },{ 477,304,3,3 },
            { 489,304,4,3 },{ 493,304,1,2 },{ 500,304,1,2 },{ 501,304,3,3 },{ 504,304,1,2 },{ 505,304,1,3 },{ 512,304,1,1 },{ 513,304,3,3 },{ 516,304,1,1 },{ 524,304,1,1 },
            { 525,304,3,3 },{ 528,304,1,2 },{ 537,304,1,2 },{ 538,304,3,3 },{ 541,304,1,1 },{ 80,305,1,2 },{ 81,305,6,3 },{ 87,305,1,1 },{ 317,305,1,1 },{ 318,305,4,3 },
            { 350,305,1,1 },{ 351,305,3,3 },{ 364,305,3,3 },{ 367,305,1,2 },{ 375,305,1,1 },{ 376,305,2,3 },{ 378,305,1,2 },{ 385,305,1,2 },{ 386,305,2,3 },{ 388,305,1,2 },
            { 398,305,2,3 },{ 405,305,1,2 },{ 406,305,2,3 },{ 408,305,1,2 },{ 418,305,2,3 },{ 437,305,1,2 },{ 438,305,3,3 },{ 450,305,1,2 },{ 451,305,3,3 },{ 454,305,1,2 },
            { 463,305,4,3 },{ 476,305,1,1 },{ 477,305,3,3 },{ 480,305,1,1 },{ 488,305,1,1 },{ 489,305,4,3 },{ 500,305,1,1 },{ 501,305,4,3 },{ 505,305,1,1 },{ 513,305,3,3 },
            { 516,305,1,2 },{ 524,305,4,3 },{ 537,305,1,1 },{ 538,305,3,3 },{ 541,305,1,1 },{ 80,306,1,2 },{ 81,306,6,3 },{ 87,306,1,1 },{ 317,306,1,2 },{ 318,306,3,3 },
            { 321,306,1,2 },{ 350,306,1,2 },{ 351,306,3,3 },{ 363,306,1,2 },{ 364,306,2,3 },{ 366,306,1,2 },{ 375,306,1,2 },{ 376,306,2,3 },{ 378,306,1,2 },{ 385,306,3,3 },
            { 388,306,1,2 },{ 398,306,2,1 },{ 405,306,3,3 },{ 408,306,1,2 },{ 418,306,2,1 },{ 436,306,1,1 },{ 437,306,3,3 },{ 440,306,1,2 },{ 450,306,1,1 },{ 451,306,3,3 },
            { 454,306,1,1 },{ 462,306,1,2 },{ 463,306,3,3 },{ 466,306,1,1 },{ 476,306,1,1 },{ 477,306,3,3 },{ 480,306,1,2 },{ 488,306,1,1 },{ 489,306,3,3 },{ 492,306,1,1 },
            { 500,306,1,1 },{ 501,306,3,3 },{ 504,306,1,2 },{ 513,306,3,3 },{ 516,306,1,1 },{ 523,306,1,2 },{ 524,306,3,3 },{ 527,306,1,2 },{ 537,306,1,2 },{ 538,306,3,3 },
            { 541,306,1,1 },{ 80,307,7,3 },{ 317,307,4,3 },{ 321,307,1,1 },{ 350,307,1,2 },{ 351,307,2,3 },{ 353,307,1,2 },{ 362,307,1,1 },{ 363,307,3,3 },{ 366,307,1,1 },
            { 375,307,3,3 },{ 378,307,1,1 },{ 385,307,4,3 },{ 389,307,1,1 },{ 405,307,4,3 },{ 409,307,1,1 },{ 436,307,4,3 },{ 450,307,1,1 },{ 451,307,3,3 },{ 454,307,1,1 },
            { 462,307,4,3 },{ 476,307,1,1 },{ 477,307,3,3 },{ 480,307,1,2 },{ 488,307,1,2 },{ 489,307,3,3 },{ 500,307,1,1 },{ 501,307,3,3 },{ 504,307,1,1 },{ 512,307,1,1 },
            { 513,307,3,3 },{ 516,307,1,1 },{ 523,307,4,3 },{ 537,307,4,3 },{ 80,308,7,3 },{ 317,308,4,3 },{ 321,308,1,1 },{ 333,308,1,1 },{ 334,308,8,3 },{ 342,308,1,2 },
            { 350,308,3,3 },{ 353,308,1,2 },{ 362,308,1,2 },{ 363,308,2,3 },{ 365,308,1,2 },{ 375,308,3,3 },{ 385,308,1,2 },{ 386,308,4,3 },{ 390,308,1,2 },{ 391,308,1,1 },
            { 405,308,1,2 },{ 406,308,4,3 },{ 410,308,1,2 },{ 411,308,1,1 },{ 435,308,1,1 },{ 436,308,3,3 },{ 439,308,1,2 },{ 450,308,1,1 },{ 451,308,3,3 },{ 461,308,1,1 },
            { 462,308,3,3 },{ 465,308,1,2 },{ 476,308,1,1 },{ 477,308,3,3 },{ 480,308,1,2 },{ 488,308,3,3 },{ 491,308,1,2 },{ 500,308,1,2 },{ 501,308,3,3 },{ 512,308,1,1 },
            { 513,308,3,3 },{ 522,308,1,1 },{ 523,308,3,3 },{ 526,308,1,2 },{ 536,308,1,2 },{ 537,308,3,3 },{ 540,308,1,2 },{ 79,309,1,1 },{ 80,309,6,3 },{ 86,309,1,2 },
            { 317,309,4,3 },{ 321,309,1,1 },{ 333,309,1,2 },{ 334,309,8,3 },{ 342,309,1,2 },{ 350,309,3,3 },{ 353,309,1,1 },{ 361,309,1,1 },{ 362,309,3,3 },{ 365,309,1,1 },
            { 374,309,1,1 },{ 375,309,3,3 },{ 385,309,1,1 },{ 386,309,7,3 },{ 393,309,1,2 },{ 394,309,1,1 },{ 405,309,1,1 },{ 406,309,7,3 },{ 413,309,1,2 },{ 414,309,1,1 },
            { 435,309,1,2 },{ 436,309,3,3 },{ 439,309,1,2 },{ 450,309,1,2 },{ 451,309,3,3 },{ 461,309,1,2 },{ 462,309,3,3 },{ 465,309,1,1 },{ 476,309,1,1 },{ 477,309,3,3 },
            { 480,309,1,2 },{ 488,309,3,3 },{ 491,309,1,1 },{ 500,309,1,2 },{ 501,309,2,3 },{ 503,309,1,2 },{ 512,309,1,2 },{ 513,309,3,3 },{ 522,309,1,2 },{ 523,309,3,3 },
            { 526,309,1,2 },{ 534,309,1,2 },{ 535,309,4,3 },{ 539,309,1,2 },{ 79,310,1,2 },{ 80,310,6,3 },{ 86,310,1,1 },{ 316,310,1,1 },{ 317,310,4,3 },{ 338,310,1,2 },
            { 339,310,3,3 },{ 342,310,1,1 },{ 349,310,1,1 },{ 350,310,3,3 },{ 361,310,1,2 },{ 362,310,3,3 },{ 374,310,1,1 },{ 375,310,2,3 },{ 377,310,1,2 },{ 386,310,1,1 },
            { 387,310,1,2 },{ 388,310,8,3 },{ 396,310,1,2 },{ 406,310,1,1 },{ 407,310,1,2 },{ 408,310,8,3 },{ 416,310,1,2 },{ 435,310,1,2 },{ 436,310,3,3 },{ 439,310,1,1 },
            { 450,310,1,2 },{ 451,310,2,3 },{ 453,310,1,2 },{ 461,310,4,3 },{ 476,310,1,2 },{ 477,310,3,3 },{ 480,310,1,2 },{ 487,310,1,1 },{ 488,310,3,3 },{ 491,310,1,1 },
            { 500,310,3,3 },{ 503,310,1,2 },{ 512,310,1,2 },{ 513,310,2,3 },{ 515,310,1,2 },{ 522,310,4,3 },{ 526,310,1,1 },{ 530,310,1,1 },{ 531,310,2,2 },{ 533,310,5,3 },
            { 538,310,1,2 },{ 79,311,1,2 },{ 80,311,6,3 },{ 86,311,1,1 },{ 317,311,4,3 },{ 338,311,1,2 },{ 339,311,3,3 },{ 342,311,1,1 },{ 349,311,1,2 },{ 350,311,3,3 },
            { 361,311,3,3 },{ 364,311,1,2 },{ 374,311,1,2 },{ 375,311,2,3 },{ 377,311,1,2 },{ 388,311,1,1 },{ 389,311,1,2 },{ 390,311,8,3 },{ 398,311,1,1 },{ 408,311,1,1 },
            { 409,311,1,2 },{ 410,311,8,3 },{ 418,311,1,1 },{ 435,311,4,3 },{ 450,311,3,3 },{ 453,311,1,1 },{ 461,311,4,3 },{ 476,311,1,2 },{ 477,311,3,3 },{ 480,311,1,1 },
            { 487,311,1,1 },{ 488,311,3,3 },{ 499,311,1,1 },{ 500,311,3,3 },{ 503,311,1,1 },{ 512,311,3,3 },{ 515,311,1,2 },{ 522,311,14,3 },{ 536,311,1,2 },{ 537,311,1,1 },
            { 79,312,7,3 },{ 317,312,4,3 },{ 338,312,4,3 },{ 349,312,1,2 },{ 350,312,2,3 },{ 352,312,1,2 },{ 360,312,1,1 },{ 361,312,3,3 },{ 364,312,1,1 },{ 374,312,1,2 },
            { 375,312,2,3 },{ 377,312,1,1 },{ 391,312,1,1 },{ 392,312,1,2 },{ 393,312,6,3 },{ 411,312,1,1 },{ 412,312,1,2 },{ 413,312,6,3 },{ 435,312,4,3 },{ 449,312,1,1 },
            { 450,312,3,3 },{ 453,312,1,1 },{ 460,312,1,1 },{ 461,312,3,3 },{ 464,312,1,2 },{ 476,312,4,3 },{ 487,312,1,2 },{ 488,312,3,3 },{ 499,312,1,1 },{ 500,312,3,3 },
            { 512,312,3,3 },{ 515,312,1,1 },{ 521,312,1,1 },{ 522,312,9,3 },{ 531,312,2,2 },{ 533,312,2,1 },{ 79,313,7,3 },{ 317,313,4,3 },{ 321,313,1,1 },{ 338,313,3,3 },
            { 341,313,1,2 },{ 349,313,3,3 },{ 352,313,1,2 },{ 360,313,1,1 },{ 361,313,3,3 },{ 364,313,1,1 },{ 374,313,3,3 },{ 394,313,1,2 },{ 395,313,4,3 },{ 399,313,1,1 },
            { 414,313,1,2 },{ 415,313,4,3 },{ 419,313,1,1 },{ 434,313,1,1 },{ 435,313,4,3 },{ 449,313,1,1 },{ 450,313,3,3 },{ 460,313,1,1 },{ 461,313,3,3 },{ 464,313,1,2 },
            { 475,313,1,1 },{ 476,313,3,3 },{ 479,313,1,2 },{ 487,313,1,2 },{ 488,313,2,3 },{ 490,313,1,2 },{ 499,313,1,2 },{ 500,313,3,3 },{ 511,313,1,1 },{ 512,313,3,3 },
            { 515,313,1,1 },{ 521,313,1,1 },{ 522,313,3,3 },{ 525,313,1,2 },{ 526,313,1,1 },{ 78,314,1,1 },{ 79,314,6,3 },{ 85,314,1,2 },{ 317,314,1,2 },{ 318,314,3,3 },
            { 321,314,1,1 },{ 337,314,1,1 },{ 338,314,3,3 },{ 341,314,1,2 },{ 349,314,3,3 },{ 352,314,1,1 },{ 360,314,1,2 },{ 361,314,3,3 },{ 373,314,1,1 },{ 374,314,3,3 },
            { 395,314,1,2 },{ 396,314,3,3 },{ 399,314,1,1 },{ 415,314,1,2 },{ 416,314,3,3 },{ 419,314,1,1 },{ 434,314,1,1 },{ 435,314,3,3 },{ 438,314,1,2 },{ 449,314,4,3 },
            { 460,314,1,1 },{ 461,314,3,3 },{ 464,314,1,2 },{ 475,314,1,2 },{ 476,314,3,3 },{ 479,314,1,1 },{ 487,314,3,3 },{ 490,314,1,2 },{ 499,314,1,2 },{ 500,314,2,3 },
            { 502,314,1,2 },{ 511,314,1,2 },{ 512,314,3,3 },{ 521,314,1,1 },{ 522,314,3,3 },{ 525,314,1,2 },{ 78,315,1,1 },{ 79,315,6,3 },{ 85,315,1,2 },{ 317,315,1,1 },
            { 318,315,4,3 },{ 337,315,1,1 },{ 338,315,3,3 },{ 341,315,1,1 },{ 348,315,1,1 },{ 349,315,3,3 },{ 352,315,1,1 },{ 360,315,1,2 },{ 361,315,3,3 },{ 373,315,1,2 },
            { 374,315,2,3 },{ 376,315,1,2 },{ 383,315,1,2 },{ 384,315,1,3 },{ 385,315,1,1 },{ 395,315,1,2 },{ 396,315,3,3 },{ 403,315,1,2 },{ 404,315,1,3 },{ 405,315,1,1 },
            { 415,315,1,2 },{ 416,315,3,3 },{ 435,315,4,3 },{ 448,315,1,1 },{ 449,315,3,3 },{ 452,315,1,2 },{ 461,315,3,3 },{ 464,315,1,2 },{ 475,315,3,3 },{ 478,315,1,2 },
            { 486,315,1,1 },{ 487,315,3,3 },{ 490,315,1,1 },{ 499,315,3,3 },{ 502,315,1,2 },{ 511,315,1,2 },{ 512,315,2,3 },{ 514,315,1,2 },{ 522,315,3,3 },{ 525,315,1,2 },
            { 78,316,1,2 },{ 79,316,6,3 },{ 85,316,1,1 },{ 318,316,1,2 },{ 319,316,3,3 },{ 322,316,1,1 },{ 337,316,1,2 },{ 338,316,3,3 },{ 341,316,1,1 },{ 348,316,1,2 },
            { 349,316,3,3 },{ 360,316,1,2 },{ 361,316,3,3 },{ 372,316,1,1 },{ 373,316,3,3 },{ 376,316,1,2 },{ 383,316,2,3 },{ 385,316,1,1 },{ 395,316,1,2 },{ 396,316,2,3 },
            { 398,316,1,2 },{ 403,316,2,3 },{ 405,316,1,1 },{ 415,316,1,2 },{ 416,316,2,3 },{ 418,316,1,2 },{ 435,316,4,3 },{ 448,316,1,2 },{ 449,316,3,3 },{ 452,316,1,2 },
            { 461,316,4,3 },{ 474,316,1,2 },{ 475,316,3,3 },{ 478,316,1,1 },{ 486,316,1,1 },{ 487,316,3,3 },{ 499,316,3,3 },{ 502,316,1,1 },{ 511,316,3,3 },{ 514,316,1,2 },
            { 522,316,4,3 },{ 536,316,2,2 },{ 538,316,1,1 },{ 75,317,3,1 },{ 78,317,7,3 },{ 85,317,3,1 },{ 319,317,4,3 },{ 323,317,1,1 },{ 336,317,1,1 },{ 337,317,4,3 },
            { 348,317,1,2 },{ 349,317,2,3 },{ 351,317,1,2 },{ 360,317,1,1 },{ 361,317,3,3 },{ 364,317,1,1 },{ 371,317,1,1 },{ 372,317,4,3 },{ 376,317,1,1 },{ 383,317,2,3 },
            { 385,317,1,2 },{ 395,317,3,3 },{ 398,317,1,1 },{ 403,317,2,3 },{ 405,317,1,2 },{ 415,317,3,3 },{ 418,317,1,1 },{ 435,317,1,2 },{ 436,317,3,3 },{ 439,317,1,2 },
            { 447,317,1,2 },{ 448,317,4,3 },{ 452,317,1,1 },{ 461,317,1,2 },{ 462,317,3,3 },{ 465,317,1,1 },{ 473,317,1,1 },{ 474,317,3,3 },{ 477,317,1,1 },{ 486,317,1,2 },
            { 487,317,3,3 },{ 498,317,1,1 },{ 499,317,3,3 },{ 511,317,3,3 },{ 514,317,1,1 },{ 522,317,1,2 },{ 523,317,3,3 },{ 526,317,1,1 },{ 535,317,1,2 },{ 536,317,2,3 },
            { 74,318,1,2 },{ 75,318,13,3 },{ 88,318,1,2 },{ 320,318,4,3 },{ 324,318,1,1 },{ 334,318,1,1 },{ 335,318,5,3 },{ 340,318,1,2 },{ 348,318,3,3 },{ 351,318,1,2 },
            { 361,318,4,3 },{ 365,318,1,1 },{ 370,318,1,1 },{ 371,318,1,3 },{ 372,318,1,2 },{ 373,318,3,3 },{ 376,318,1,1 },{ 382,318,1,1 },{ 383,318,3,3 },{ 386,318,1,1 },
            { 394,318,3,3 },{ 397,318,1,2 },{ 402,318,1,1 },{ 403,318,3,3 },{ 406,318,1,1 },{ 414,318,3,3 },{ 417,318,1,2 },{ 436,318,4,3 },{ 440,318,1,1 },{ 445,318,1,1 },
            { 446,318,1,2 },{ 447,318,1,3 },{ 448,318,1,2 },{ 449,318,3,3 },{ 462,318,4,3 },{ 472,318,1,1 },{ 473,318,3,3 },{ 476,318,1,1 },{ 486,318,1,2 },{ 487,318,2,3 },
            { 489,318,1,2 },{ 498,318,1,2 },{ 499,318,3,3 },{ 510,318,1,1 },{ 511,318,3,3 },{ 514,318,1,1 },{ 523,318,4,3 },{ 534,318,1,2 },{ 535,318,2,3 },{ 537,318,1,1 },
            { 74,319,1,2 },{ 75,319,13,3 },{ 88,319,1,1 },{ 321,319,1,2 },{ 322,319,4,3 },{ 326,319,6,2 },{ 332,319,6,3 },{ 338,319,1,2 },{ 339,319,1,1 },{ 348,319,6,3 },
            { 354,319,1,2 },{ 361,319,1,1 },{ 362,319,5,3 },{ 367,319,2,2 },{ 369,319,2,3 },{ 371,319,1,2 },{ 372,319,1,1 },{ 373,319,6,3 },{ 382,319,1,1 },{ 383,319,4,3 },
            { 387,319,1,2 },{ 388,319,4,1 },{ 392,319,1,2 },{ 393,319,3,3 },{ 396,319,1,2 },{ 402,319,1,1 },{ 403,319,4,3 },{ 407,319,1,2 },{ 408,319,4,1 },{ 412,319,1,2 },
            { 413,319,3,3 },{ 416,319,1,2 },{ 436,319,1,1 },{ 437,319,5,3 },{ 442,319,2,2 },{ 444,319,3,3 },{ 447,319,1,1 },{ 448,319,1,2 },{ 449,319,3,3 },{ 463,319,4,3 },
            { 467,319,1,2 },{ 468,319,2,1 },{ 470,319,1,2 },{ 471,319,4,3 },{ 475,319,1,1 },{ 486,319,3,3 },{ 489,319,1,2 },{ 498,319,1,2 },{ 499,319,2,3 },{ 501,319,1,2 },
            { 510,319,1,1 },{ 511,319,6,3 },{ 517,319,1,1 },{ 524,319,4,3 },{ 528,319,1,2 },{ 529,319,3,1 },{ 532,319,1,2 },{ 533,319,3,3 },{ 536,319,1,1 },{ 322,320,1,1 },
            { 323,320,1,2 },{ 324,320,11,3 },{ 335,320,1,2 },{ 336,320,1,1 },{ 347,320,1,1 },{ 348,320,6,3 },{ 354,320,1,2 },{ 362,320,1,1 },{ 363,320,7,3 },{ 370,320,1,1 },
            { 372,320,1,1 },{ 373,320,5,3 },{ 378,320,1,2 },{ 383,320,1,1 },{ 384,320,1,2 },{ 385,320,9,3 },{ 394,320,1,2 },{ 395,320,1,1 },{ 403,320,1,1 },{ 404,320,1,2 },
            { 405,320,9,3 },{ 414,320,1,2 },{ 415,320,1,1 },{ 437,320,1,1 },{ 438,320,7,3 },{ 445,320,1,2 },{ 448,320,1,2 },{ 449,320,2,3 },{ 451,320,1,2 },{ 464,320,1,2 },
            { 465,320,8,3 },{ 473,320,1,1 },{ 486,320,3,3 },{ 489,320,1,1 },{ 498,320,3,3 },{ 501,320,1,2 },{ 510,320,1,2 },{ 511,320,6,3 },{ 525,320,1,2 },{ 526,320,8,3 },
            { 534,320,1,2 },{ 325,321,3,1 },{ 328,321,1,2 },{ 329,321,4,1 },{ 364,321,2,1 },{ 366,321,1,2 },{ 367,321,2,1 },{ 386,321,3,1 },{ 389,321,2,2 },{ 391,321,2,1 },
            { 406,321,3,1 },{ 409,321,2,2 },{ 411,321,2,1 },{ 439,321,2,1 },{ 441,321,1,2 },{ 442,321,2,1 },{ 466,321,2,1 },{ 468,321,1,2 },{ 469,321,3,1 },{ 527,321,2,1 },
            { 529,321,1,2 },{ 530,321,3,1 },{ 505,344,1,1 },{ 506,344,6,2 },{ 83,345,7,1 },{ 145,345,7,1 },{ 320,345,15,1 },{ 417,345,3,1 },{ 434,345,7,1 },{ 454,345,10,1 },
            { 471,345,1,1 },{ 472,345,1,2 },{ 473,345,1,1 },{ 505,345,7,3 },{ 82,346,1,2 },{ 83,346,6,3 },{ 89,346,1,1 },{ 121,346,1,2 },{ 122,346,3,3 },{ 125,346,1,1 },
            { 140,346,2,1 },{ 142,346,1,2 },{ 143,346,11,3 },{ 154,346,1,2 },{ 155,346,1,1 },{ 319,346,1,1 },{ 320,346,16,3 },{ 336,346,1,2 },{ 337,346,1,1 },{ 416,346,1,1 },
            { 417,346,2,3 },{ 419,346,1,2 },{ 433,346,1,1 },{ 434,346,7,3 },{ 441,346,1,2 },{ 454,346,10,3 },{ 470,346,1,1 },{ 471,346,3,3 },{ 474,346,1,1 },{ 505,346,3,1 },
            { 508,346,3,3 },{ 511,346,1,2 },{ 80,347,1,2 },{ 81,347,8,3 },{ 89,347,1,1 },{ 120,347,1,1 },{ 121,347,3,3 },{ 124,347,1,2 },{ 140,347,6,3 },{ 146,347,3,2 },
            { 149,347,7,3 },{ 156,347,1,1 },{ 319,347,1,1 },{ 320,347,3,2 },{ 323,347,4,3 },{ 327,347,6,2 },{ 333,347,6,3 },{ 339,347,1,2 },{ 416,347,1,2 },{ 417,347,2,3 },
            { 419,347,1,1 },{ 433,347,1,1 },{ 434,347,3,2 },{ 437,347,5,3 },{ 454,347,4,2 },{ 458,347,2,3 },{ 460,347,4,2 },{ 470,347,1,2 },{ 471,347,3,3 },{ 474,347,1,1 },
            { 508,347,3,3 },{ 511,347,1,2 },{ 533,347,3,2 },{ 78,348,1,2 },{ 79,348,10,3 },{ 120,348,1,2 },{ 121,348,3,3 },{ 124,348,1,1 },{ 139,348,1,1 },{ 140,348,4,3 },
            { 144,348,1,1 },{ 149,348,1,1 },{ 150,348,7,3 },{ 157,348,1,1 },{ 323,348,4,3 },{ 334,348,1,1 },{ 335,348,1,2 },{ 336,348,5,3 },{ 415,348,1,1 },{ 416,348,2,3 },
            { 418,348,1,2 },{ 437,348,5,3 },{ 442,348,1,2 },{ 457,348,1,2 },{ 458,348,2,3 },{ 470,348,1,2 },{ 471,348,3,3 },{ 508,348,3,3 },{ 511,348,1,1 },{ 532,348,1,1 },
            { 533,348,3,3 },{ 76,349,1,1 },{ 77,349,4,3 },{ 81,349,1,1 },{ 82,349,7,3 },{ 119,349,1,1 },{ 120,349,3,3 },{ 123,349,1,2 },{ 139,349,1,1 },{ 140,349,3,3 },
            { 150,349,1,1 },{ 151,349,7,3 },{ 322,349,1,1 },{ 323,349,3,3 },{ 326,349,1,2 },{ 337,349,1,2 },{ 338,349,4,3 },{ 415,349,1,2 },{ 416,349,2,3 },{ 418,349,1,1 },
            { 436,349,1,1 },{ 437,349,6,3 },{ 443,349,1,1 },{ 457,349,1,2 },{ 458,349,1,3 },{ 459,349,1,2 },{ 471,349,2,2 },{ 507,349,1,1 },{ 508,349,3,3 },{ 532,349,1,2 },
            { 533,349,3,3 },{ 76,350,1,2 },{ 77,350,2,3 },{ 79,350,1,1 },{ 82,350,6,3 },{ 88,350,1,2 },{ 119,350,1,2 },{ 120,350,3,3 },{ 123,350,1,1 },{ 139,350,1,2 },
            { 140,350,2,3 },{ 142,350,1,1 },{ 151,350,7,3 },{ 158,350,1,1 },{ 322,350,1,1 },{ 323,350,3,3 },{ 326,350,1,1 },{ 338,350,1,2 },{ 339,350,3,3 },{ 342,350,1,2 },
            { 414,350,1,1 },{ 415,350,2,3 },{ 417,350,1,2 },{ 436,350,1,1 },{ 437,350,6,3 },{ 443,350,1,2 },{ 457,350,2,3 },{ 459,350,1,1 },{ 507,350,1,2 },{ 508,350,3,3 },
            { 532,350,1,2 },{ 533,350,2,3 },{ 535,350,1,2 },{ 76,351,1,3 },{ 77,351,1,1 },{ 81,351,1,1 },{ 82,351,6,3 },{ 88,351,1,1 },{ 118,351,1,1 },{ 119,351,3,3 },
            { 122,351,1,2 },{ 139,351,1,2 },{ 140,351,1,3 },{ 141,351,1,2 },{ 151,351,1,2 },{ 152,351,6,3 },{ 158,351,1,2 },{ 322,351,1,2 },{ 323,351,3,3 },{ 326,351,1,1 },
            { 339,351,4,3 },{ 343,351,1,1 },{ 414,351,1,2 },{ 415,351,2,3 },{ 417,351,1,1 },{ 436,351,1,2 },{ 437,351,1,3 },{ 438,351,2,2 },{ 440,351,4,3 },{ 444,351,1,1 },
            { 457,351,2,3 },{ 459,351,1,1 },{ 507,351,1,2 },{ 508,351,2,3 },{ 510,351,1,2 },{ 532,351,3,3 },{ 535,351,1,2 },{ 81,352,1,2 },{ 82,352,6,3 },{ 88,352,1,1 },
            { 118,352,1,2 },{ 119,352,3,3 },{ 122,352,1,1 },{ 139,352,2,2 },{ 141,352,1,1 },{ 151,352,1,2 },{ 152,352,6,3 },{ 158,352,1,2 },{ 322,352,1,2 },{ 323,352,3,3 },
            { 339,352,1,2 },{ 340,352,3,3 },{ 343,352,1,2 },{ 413,352,1,1 },{ 414,352,2,3 },{ 416,352,1,2 },{ 436,352,1,2 },{ 437,352,1,3 },{ 438,352,1,2 },{ 440,352,5,3 },
            { 456,352,1,1 },{ 457,352,2,3 },{ 507,352,3,3 },{ 510,352,1,2 },{ 532,352,3,3 },{ 535,352,1,1 },{ 81,353,1,2 },{ 82,353,6,3 },{ 117,353,1,1 },{ 118,353,3,3 },
            { 121,353,1,2 },{ 151,353,7,3 },{ 158,353,1,1 },{ 322,353,4,3 },{ 339,353,1,1 },{ 340,353,4,3 },{ 358,353,1,1 },{ 359,353,7,2 },{ 366,353,1,1 },{ 373,353,5,1 },
            { 413,353,1,2 },{ 414,353,2,3 },{ 416,353,1,1 },{ 436,353,2,3 },{ 438,353,1,1 },{ 440,353,1,1 },{ 441,353,4,3 },{ 445,353,1,2 },{ 456,353,1,1 },{ 457,353,2,3 },
            { 467,353,6,1 },{ 490,353,1,1 },{ 491,353,7,2 },{ 498,353,1,1 },{ 507,353,3,3 },{ 510,353,1,1 },{ 514,353,1,1 },{ 515,353,4,2 },{ 519,353,1,1 },{ 529,353,3,1 },
            { 532,353,3,3 },{ 535,353,7,1 },{ 81,354,7,3 },{ 117,354,1,2 },{ 118,354,3,3 },{ 121,354,1,1 },{ 151,354,7,3 },{ 158,354,1,1 },{ 321,354,1,1 },{ 322,354,3,3 },
            { 325,354,1,2 },{ 340,354,4,3 },{ 344,354,1,1 },{ 356,354,1,2 },{ 357,354,9,3 },{ 366,354,1,1 },{ 372,354,1,1 },{ 373,354,5,3 },{ 387,354,5,3 },{ 392,354,1,1 },
            { 412,354,1,1 },{ 413,354,2,3 },{ 415,354,1,2 },{ 435,354,1,1 },{ 436,354,2,3 },{ 438,354,1,1 },{ 441,354,5,3 },{ 456,354,1,2 },{ 457,354,1,3 },{ 458,354,1,2 },
            { 466,354,1,2 },{ 467,354,6,3 },{ 473,354,1,1 },{ 487,354,1,1 },{ 488,354,1,2 },{ 489,354,10,3 },{ 506,354,1,1 },{ 507,354,3,3 },{ 510,354,1,1 },{ 512,354,1,2 },
            { 513,354,7,3 },{ 520,354,1,2 },{ 528,354,1,2 },{ 529,354,12,3 },{ 541,354,1,2 },{ 81,355,6,3 },{ 87,355,1,2 },{ 116,355,1,1 },{ 117,355,3,3 },{ 120,355,1,2 },
            { 150,355,1,1 },{ 151,355,6,3 },{ 157,355,1,2 },{ 321,355,1,1 },{ 322,355,3,3 },{ 325,355,1,1 },{ 340,355,4,3 },{ 344,355,1,1 },{ 354,355,1,1 },{ 355,355,3,3 },
            { 358,355,1,2 },{ 359,355,2,1 },{ 362,355,1,1 },{ 363,355,3,3 },{ 366,355,1,1 },{ 372,355,1,1 },{ 373,355,1,2 },{ 374,355,4,3 },{ 378,355,1,1 },{ 387,355,5,3 },
            { 412,355,1,2 },{ 413,355,2,3 },{ 415,355,1,1 },{ 435,355,1,1 },{ 436,355,2,3 },{ 441,355,1,1 },{ 442,355,4,3 },{ 446,355,1,2 },{ 456,355,2,3 },{ 458,355,1,1 },
            { 466,355,3,2 },{ 469,355,4,3 },{ 486,355,1,2 },{ 487,355,3,3 },{ 490,355,1,2 },{ 491,355,2,1 },{ 494,355,1,1 },{ 495,355,1,2 },{ 496,355,3,3 },{ 506,355,1,2 },
            { 507,355,3,3 },{ 511,355,1,2 },{ 512,355,9,3 },{ 521,355,1,1 },{ 528,355,3,2 },{ 531,355,4,3 },{ 535,355,6,2 },{ 541,355,1,1 },{ 80,356,1,1 },{ 81,356,6,3 },
            { 87,356,1,2 },{ 116,356,1,2 },{ 117,356,3,3 },{ 120,356,1,1 },{ 150,356,1,2 },{ 151,356,6,3 },{ 157,356,1,1 },{ 321,356,1,2 },{ 322,356,3,3 },{ 325,356,1,1 },
            { 340,356,4,3 },{ 344,356,1,1 },{ 353,356,1,2 },{ 354,356,2,3 },{ 356,356,1,2 },{ 357,356,1,1 },{ 363,356,3,3 },{ 374,356,1,1 },{ 375,356,3,3 },{ 378,356,1,2 },
            { 389,356,3,3 },{ 411,356,1,1 },{ 412,356,2,3 },{ 414,356,1,2 },{ 435,356,1,2 },{ 436,356,1,3 },{ 437,356,1,2 },{ 442,356,1,2 },{ 443,356,4,3 },{ 447,356,1,1 },
            { 456,356,2,3 },{ 458,356,1,1 },{ 469,356,1,2 },{ 470,356,3,3 },{ 484,356,1,1 },{ 485,356,3,3 },{ 488,356,1,2 },{ 495,356,1,2 },{ 496,356,2,3 },{ 498,356,1,2 },
            { 506,356,1,2 },{ 507,356,2,3 },{ 509,356,2,2 },{ 511,356,1,3 },{ 512,356,1,1 },{ 517,356,1,2 },{ 518,356,3,3 },{ 521,356,1,2 },{ 531,356,3,3 },{ 534,356,1,2 },
            { 80,357,1,2 },{ 81,357,6,3 },{ 87,357,1,1 },{ 115,357,1,1 },{ 116,357,3,3 },{ 119,357,1,2 },{ 149,357,1,1 },{ 150,357,6,3 },{ 156,357,1,2 },{ 321,357,1,2 },
            { 322,357,3,3 },{ 340,357,4,3 },{ 344,357,1,1 },{ 352,357,3,3 },{ 355,357,1,2 },{ 362,357,1,1 },{ 363,357,3,3 },{ 375,357,3,3 },{ 378,357,1,2 },{ 389,357,2,3 },
            { 391,357,1,2 },{ 411,357,3,3 },{ 414,357,1,1 },{ 435,357,1,2 },{ 436,357,1,3 },{ 437,357,1,2 },{ 442,357,1,1 },{ 443,357,4,3 },{ 447,357,1,2 },{ 455,357,1,1 },
            { 456,357,2,3 },{ 469,357,1,2 },{ 470,357,2,3 },{ 472,357,1,2 },{ 483,357,1,1 },{ 484,357,3,3 },{ 487,357,1,1 },{ 495,357,3,3 },{ 498,357,1,2 },{ 506,357,5,3 },
            { 518,357,3,3 },{ 521,357,1,2 },{ 531,357,3,3 },{ 534,357,1,1 },{ 80,358,1,2 },{ 81,358,6,3 },{ 115,358,4,3 },{ 119,358,1,1 },{ 149,358,1,2 },{ 150,358,5,3 },
            { 155,358,1,2 },{ 321,358,4,3 },{ 339,358,1,1 },{ 340,358,4,3 },{ 344,358,1,1 },{ 351,358,3,3 },{ 354,358,1,2 },{ 362,358,1,1 },{ 363,358,2,3 },{ 365,358,1,2 },
            { 375,358,1,2 },{ 376,358,3,3 },{ 388,358,1,1 },{ 389,358,2,3 },{ 391,358,1,2 },{ 410,358,1,1 },{ 411,358,2,3 },{ 413,358,1,2 },{ 435,358,2,3 },{ 437,358,1,1 },
            { 443,358,1,2 },{ 444,358,4,3 },{ 448,358,1,1 },{ 455,358,1,1 },{ 456,358,2,3 },{ 469,358,3,3 },{ 472,358,1,1 },{ 482,358,1,1 },{ 483,358,3,3 },{ 486,358,1,1 },
            { 495,358,3,3 },{ 498,358,1,1 },{ 506,358,4,3 },{ 510,358,1,1 },{ 518,358,4,3 },{ 530,358,1,1 },{ 531,358,3,3 },{ 534,358,1,1 },{ 80,359,7,3 },{ 114,359,1,1 },
            { 115,359,3,3 },{ 118,359,1,2 },{ 148,359,1,2 },{ 149,359,5,3 },{ 154,359,1,2 },{ 320,359,1,1 },{ 321,359,3,3 },{ 324,359,1,2 },{ 339,359,1,1 },{ 340,359,4,3 },
            { 350,359,1,2 },{ 351,359,2,3 },{ 353,359,1,2 },{ 362,359,1,2 },{ 363,359,2,3 },{ 365,359,1,2 },{ 375,359,1,2 },{ 376,359,3,3 },{ 379,359,1,1 },{ 388,359,1,1 },
            { 389,359,2,3 },{ 391,359,1,1 },{ 410,359,3,3 },{ 413,359,1,1 },{ 435,359,2,3 },{ 437,359,1,1 },{ 444,359,5,3 },{ 455,359,1,2 },{ 456,359,1,3 },{ 457,359,1,2 },
            { 468,359,1,1 },{ 469,359,3,3 },{ 472,359,1,1 },{ 482,359,3,3 },{ 485,359,1,2 },{ 494,359,1,1 },{ 495,359,3,3 },{ 498,359,1,1 },{ 505,359,1,1 },{ 506,359,3,3 },
            { 509,359,1,2 },{ 518,359,3,3 },{ 521,359,1,2 },{ 530,359,1,2 },{ 531,359,3,3 },{ 80,360,6,3 },{ 86,360,1,2 },{ 114,360,4,3 },{ 147,360,1,1 },{ 148,360,5,3 },
            { 153,360,1,1 },{ 320,360,1,1 },{ 321,360,3,3 },{ 324,360,1,2 },{ 339,360,1,2 },{ 340,360,3,3 },{ 343,360,1,2 },{ 349,360,1,1 },{ 350,360,3,3 },{ 353,360,1,1 },
            { 362,360,3,3 },{ 365,360,1,1 },{ 375,360,1,1 },{ 376,360,3,3 },{ 379,360,1,1 },{ 388,360,1,2 },{ 389,360,2,3 },{ 409,360,1,1 },{ 410,360,2,3 },{ 412,360,1,2 },
            { 434,360,1,1 },{ 435,360,2,3 },{ 444,360,1,1 },{ 445,360,4,3 },{ 449,360,1,1 },{ 455,360,1,2 },{ 456,360,1,3 },{ 457,360,1,2 },{ 468,360,1,1 },{ 469,360,3,3 },
            { 481,360,1,2 },{ 482,360,3,3 },{ 494,360,1,2 },{ 495,360,3,3 },{ 505,360,1,1 },{ 506,360,3,3 },{ 509,360,1,1 },{ 518,360,3,3 },{ 521,360,1,2 },{ 530,360,1,2 },
            { 531,360,2,3 },{ 533,360,1,2 },{ 79,361,1,1 },{ 80,361,6,3 },{ 86,361,1,2 },{ 113,361,1,1 },{ 114,361,3,3 },{ 117,361,1,2 },{ 146,361,1,2 },{ 147,361,4,3 },
            { 151,361,1,2 },{ 320,361,1,2 },{ 321,361,3,3 },{ 324,361,1,1 },{ 339,361,1,2 },{ 340,361,3,3 },{ 343,361,1,2 },{ 349,361,1,2 },{ 350,361,2,3 },{ 352,361,1,2 },
            { 362,361,3,3 },{ 376,361,3,3 },{ 379,361,1,2 },{ 388,361,1,2 },{ 389,361,1,3 },{ 390,361,1,2 },{ 409,361,3,3 },{ 434,361,1,2 },{ 435,361,1,3 },{ 436,361,1,2 },
            { 445,361,5,3 },{ 455,361,2,3 },{ 457,361,1,1 },{ 468,361,1,2 },{ 469,361,3,3 },{ 481,361,3,3 },{ 484,361,1,1 },{ 494,361,1,2 },{ 495,361,2,3 },{ 497,361,1,2 },
            { 505,361,1,2 },{ 506,361,3,3 },{ 518,361,3,3 },{ 521,361,1,1 },{ 530,361,3,3 },{ 533,361,1,2 },{ 79,362,1,1 },{ 80,362,6,3 },{ 86,362,1,1 },{ 113,362,4,3 },
            { 145,362,1,2 },{ 146,362,4,3 },{ 150,362,1,1 },{ 320,362,1,2 },{ 321,362,3,3 },{ 339,362,4,3 },{ 343,362,1,1 },{ 348,362,1,1 },{ 349,362,3,3 },{ 352,362,1,1 },
            { 361,362,1,1 },{ 362,362,3,3 },{ 376,362,4,3 },{ 388,362,2,3 },{ 390,362,1,1 },{ 408,362,1,1 },{ 409,362,2,3 },{ 411,362,1,2 },{ 434,362,1,2 },{ 435,362,1,3 },
            { 436,362,1,2 },{ 445,362,1,1 },{ 446,362,4,3 },{ 450,362,1,2 },{ 454,362,1,1 },{ 455,362,2,3 },{ 468,362,1,2 },{ 469,362,2,3 },{ 471,362,1,2 },{ 480,362,1,2 },
            { 481,362,3,3 },{ 494,362,3,3 },{ 497,362,1,2 },{ 505,362,3,3 },{ 508,362,1,2 },{ 517,362,1,1 },{ 518,362,3,3 },{ 521,362,1,1 },{ 530,362,3,3 },{ 533,362,1,1 },
            { 79,363,1,2 },{ 80,363,6,3 },{ 86,363,1,1 },{ 112,363,1,1 },{ 113,363,3,3 },{ 116,363,1,2 },{ 143,363,1,1 },{ 144,363,4,3 },{ 148,363,1,2 },{ 320,363,4,3 },
            { 338,363,1,1 },{ 339,363,4,3 },{ 348,363,1,2 },{ 349,363,3,3 },{ 361,363,1,1 },{ 362,363,2,3 },{ 364,363,1,2 },{ 376,363,1,2 },{ 377,363,3,3 },{ 387,363,1,1 },
            { 388,363,2,3 },{ 390,363,1,1 },{ 408,363,3,3 },{ 434,363,2,3 },{ 436,363,1,1 },{ 446,363,1,2 },{ 447,363,4,3 },{ 451,363,1,1 },{ 454,363,1,1 },{ 455,363,2,3 },
            { 468,363,3,3 },{ 471,363,1,2 },{ 480,363,3,3 },{ 483,363,1,2 },{ 494,363,3,3 },{ 497,363,1,1 },{ 505,363,3,3 },{ 508,363,1,1 },{ 517,363,1,1 },{ 518,363,3,3 },
            { 529,363,1,1 },{ 530,363,3,3 },{ 533,363,1,1 },{ 79,364,7,3 },{ 112,364,4,3 },{ 142,364,1,2 },{ 143,364,3,3 },{ 146,364,1,2 },{ 320,364,3,3 },{ 323,364,1,2 },
            { 338,364,4,3 },{ 342,364,1,1 },{ 348,364,3,3 },{ 351,364,1,2 },{ 361,364,1,2 },{ 362,364,2,3 },{ 364,364,1,2 },{ 376,364,1,2 },{ 377,364,3,3 },{ 380,364,1,1 },
            { 387,364,1,2 },{ 388,364,2,3 },{ 407,364,1,1 },{ 408,364,2,3 },{ 410,364,1,2 },{ 434,364,2,3 },{ 436,364,1,1 },{ 446,364,1,1 },{ 447,364,4,3 },{ 451,364,1,2 },
            { 454,364,1,2 },{ 455,364,1,3 },{ 456,364,1,2 },{ 467,364,1,1 },{ 468,364,3,3 },{ 471,364,1,1 },{ 479,364,1,1 },{ 480,364,3,3 },{ 483,364,1,1 },{ 493,364,1,1 },
            { 494,364,3,3 },{ 497,364,1,1 },{ 504,364,1,1 },{ 505,364,3,3 },{ 508,364,1,1 },{ 517,364,1,2 },{ 518,364,3,3 },{ 529,364,1,1 },{ 530,364,3,3 },{ 79,365,6,3 },
            { 85,365,1,2 },{ 111,365,1,1 },{ 112,365,3,3 },{ 115,365,1,2 },{ 140,365,1,1 },{ 141,365,4,3 },{ 145,365,1,1 },{ 153,365,1,1 },{ 154,365,2,3 },{ 156,365,1,1 },
            { 319,365,1,1 },{ 320,365,3,3 },{ 323,365,1,2 },{ 337,365,1,1 },{ 338,365,4,3 },{ 347,365,1,1 },{ 348,365,3,3 },{ 351,365,1,1 },{ 361,365,1,2 },{ 362,365,2,3 },
            { 364,365,1,1 },{ 376,365,1,1 },{ 377,365,3,3 },{ 380,365,1,2 },{ 387,365,2,3 },{ 389,365,1,2 },{ 407,365,3,3 },{ 433,365,1,1 },{ 434,365,2,3 },{ 447,365,1,2 },
            { 448,365,4,3 },{ 452,365,1,1 },{ 454,365,1,2 },{ 455,365,1,3 },{ 456,365,1,2 },{ 467,365,1,1 },{ 468,365,3,3 },{ 479,365,1,2 },{ 480,365,3,3 },{ 493,365,1,2 },
            { 494,365,3,3 },{ 504,365,1,1 },{ 505,365,3,3 },{ 517,365,3,3 },{ 520,365,1,2 },{ 529,365,1,2 },{ 530,365,3,3 },{ 78,366,1,1 },{ 79,366,6,3 },{ 85,366,1,2 },
            { 111,366,4,3 },{ 139,366,1,2 },{ 140,366,3,3 },{ 143,366,1,1 },{ 153,366,1,1 },{ 154,366,2,3 },{ 319,366,1,2 },{ 320,366,3,3 },{ 323,366,1,1 },{ 337,366,4,3 },
            { 341,366,1,1 },{ 347,366,1,1 },{ 348,366,3,3 },{ 351,366,1,1 },{ 361,366,3,3 },{ 377,366,3,3 },{ 380,366,1,2 },{ 386,366,1,1 },{ 387,366,2,3 },{ 406,366,1,1 },
            { 407,366,2,3 },{ 409,366,1,2 },{ 433,366,1,2 },{ 434,366,2,3 },{ 448,366,5,3 },{ 454,366,2,3 },{ 456,366,1,1 },{ 467,366,1,2 },{ 468,366,3,3 },{ 479,366,1,2 },
            { 480,366,3,3 },{ 493,366,1,2 },{ 494,366,2,3 },{ 496,366,1,2 },{ 504,366,1,2 },{ 505,366,3,3 },{ 517,366,3,3 },{ 520,366,1,1 },{ 529,366,3,3 },{ 532,366,1,2 },
            { 78,367,1,1 },{ 79,367,6,3 },{ 85,367,1,1 },{ 110,367,1,1 },{ 111,367,3,3 },{ 114,367,1,2 },{ 137,367,1,2 },{ 138,367,3,3 },{ 141,367,1,2 },{ 153,367,1,2 },
            { 154,367,1,3 },{ 155,367,1,2 },{ 319,367,1,2 },{ 320,367,3,3 },{ 336,367,1,2 },{ 337,367,3,3 },{ 340,367,1,2 },{ 347,367,1,2 },{ 348,367,3,3 },{ 360,367,1,1 },
            { 361,367,3,3 },{ 377,367,4,3 },{ 386,367,1,2 },{ 387,367,1,3 },{ 388,367,1,2 },{ 406,367,3,3 },{ 433,367,1,2 },{ 434,367,1,3 },{ 435,367,1,2 },{ 448,367,1,2 },
            { 449,367,4,3 },{ 453,367,1,2 },{ 454,367,2,3 },{ 467,367,1,2 },{ 468,367,2,3 },{ 470,367,1,2 },{ 479,367,3,3 },{ 482,367,1,2 },{ 493,367,3,3 },{ 496,367,1,2 },
            { 504,367,3,3 },{ 507,367,1,2 },{ 516,367,1,1 },{ 517,367,3,3 },{ 520,367,1,1 },{ 529,367,3,3 },{ 532,367,1,1 },{ 78,368,1,2 },{ 79,368,6,3 },{ 85,368,1,1 },
            { 110,368,4,3 },{ 135,368,1,1 },{ 136,368,5,3 },{ 141,368,12,2 },{ 153,368,2,3 },{ 155,368,1,2 },{ 319,368,4,3 },{ 335,368,1,2 },{ 336,368,3,3 },{ 339,368,1,2 },
            { 347,368,1,2 },{ 348,368,3,3 },{ 360,368,1,2 },{ 361,368,2,3 },{ 363,368,1,2 },{ 377,368,1,2 },{ 378,368,3,3 },{ 381,368,1,1 },{ 385,368,1,1 },{ 386,368,2,3 },
            { 388,368,1,1 },{ 405,368,1,1 },{ 406,368,2,3 },{ 408,368,1,2 },{ 433,368,2,3 },{ 435,368,1,1 },{ 449,368,7,3 },{ 467,368,3,3 },{ 470,368,1,2 },{ 479,368,3,3 },
            { 482,368,1,2 },{ 492,368,1,2 },{ 493,368,3,3 },{ 496,368,1,1 },{ 504,368,3,3 },{ 507,368,1,1 },{ 516,368,1,1 },{ 517,368,3,3 },{ 528,368,1,1 },{ 529,368,3,3 },
            { 532,368,1,1 },{ 78,369,7,3 },{ 109,369,1,1 },{ 110,369,3,3 },{ 113,369,1,2 },{ 135,369,1,1 },{ 136,369,19,3 },{ 155,369,1,1 },{ 319,369,3,3 },{ 322,369,1,2 },
            { 333,369,1,1 },{ 334,369,1,2 },{ 335,369,3,3 },{ 338,369,1,2 },{ 347,369,1,2 },{ 348,369,3,3 },{ 359,369,1,1 },{ 360,369,3,3 },{ 363,369,1,2 },{ 377,369,1,1 },
            { 378,369,3,3 },{ 381,369,1,1 },{ 385,369,1,2 },{ 386,369,1,3 },{ 387,369,1,2 },{ 405,369,3,3 },{ 433,369,2,3 },{ 435,369,1,1 },{ 449,369,1,1 },{ 450,369,5,3 },
            { 455,369,1,2 },{ 467,369,3,3 },{ 470,369,1,1 },{ 479,369,1,2 },{ 480,369,3,3 },{ 491,369,1,1 },{ 492,369,4,3 },{ 496,369,1,1 },{ 503,369,1,1 },{ 504,369,3,3 },
            { 507,369,1,1 },{ 516,369,1,2 },{ 517,369,3,3 },{ 528,369,1,1 },{ 529,369,3,3 },{ 537,369,2,2 },{ 539,369,1,1 },{ 73,370,5,1 },{ 78,370,7,3 },{ 85,370,4,1 },
            { 109,370,4,3 },{ 135,370,1,2 },{ 136,370,19,3 },{ 155,370,1,1 },{ 318,370,1,1 },{ 319,370,3,3 },{ 322,370,1,2 },{ 332,370,1,2 },{ 333,370,4,3 },{ 337,370,1,1 },
            { 347,370,1,1 },{ 348,370,3,3 },{ 351,370,1,1 },{ 358,370,1,1 },{ 359,370,4,3 },{ 363,370,1,1 },{ 377,370,1,1 },{ 378,370,3,3 },{ 381,370,1,2 },{ 384,370,1,1 },
            { 385,370,2,3 },{ 387,370,1,1 },{ 404,370,1,1 },{ 405,370,2,3 },{ 407,370,1,2 },{ 432,370,1,1 },{ 433,370,2,3 },{ 450,370,1,2 },{ 451,370,4,3 },{ 455,370,1,2 },
            { 466,370,1,1 },{ 467,370,3,3 },{ 479,370,1,2 },{ 480,370,3,3 },{ 483,370,1,1 },{ 491,370,5,3 },{ 503,370,1,1 },{ 504,370,3,3 },{ 516,370,1,2 },{ 517,370,2,3 },
            { 519,370,1,2 },{ 528,370,1,2 },{ 529,370,3,3 },{ 536,370,1,1 },{ 537,370,2,3 },{ 539,370,1,1 },{ 72,371,1,1 },{ 73,371,16,3 },{ 89,371,1,2 },{ 108,371,1,1 },
            { 109,371,3,3 },{ 112,371,1,2 },{ 135,371,20,3 },{ 318,371,1,2 },{ 319,371,3,3 },{ 322,371,1,1 },{ 328,371,2,1 },{ 330,371,1,2 },{ 331,371,4,3 },{ 335,371,1,2 },
            { 348,371,4,3 },{ 352,371,1,1 },{ 357,371,1,1 },{ 358,371,1,3 },{ 359,371,1,2 },{ 360,371,3,3 },{ 363,371,1,1 },{ 378,371,4,3 },{ 384,371,2,3 },{ 386,371,1,2 },
            { 404,371,3,3 },{ 432,371,1,1 },{ 433,371,2,3 },{ 450,371,1,1 },{ 451,371,4,3 },{ 455,371,1,1 },{ 466,371,1,2 },{ 467,371,3,3 },{ 479,371,1,1 },{ 480,371,4,3 },
            { 489,371,1,1 },{ 490,371,1,3 },{ 491,371,2,2 },{ 493,371,2,3 },{ 495,371,1,2 },{ 503,371,1,2 },{ 504,371,3,3 },{ 516,371,3,3 },{ 519,371,1,2 },{ 528,371,1,1 },
            { 529,371,3,3 },{ 536,371,1,2 },{ 537,371,2,3 },{ 72,372,1,1 },{ 73,372,16,3 },{ 89,372,1,1 },{ 108,372,4,3 },{ 135,372,20,3 },{ 314,372,1,1 },{ 315,372,18,3 },
            { 333,372,1,2 },{ 334,372,1,1 },{ 348,372,1,1 },{ 349,372,5,3 },{ 354,372,2,2 },{ 356,372,2,3 },{ 358,372,1,2 },{ 359,372,1,1 },{ 360,372,6,3 },{ 378,372,1,2 },
            { 379,372,3,3 },{ 383,372,1,2 },{ 384,372,2,3 },{ 403,372,1,1 },{ 404,372,2,3 },{ 406,372,1,2 },{ 428,372,1,2 },{ 429,372,9,3 },{ 438,372,1,1 },{ 451,372,1,2 },
            { 452,372,3,3 },{ 455,372,1,1 },{ 466,372,1,2 },{ 467,372,6,3 },{ 480,372,1,2 },{ 481,372,4,3 },{ 485,372,3,2 },{ 488,372,2,3 },{ 490,372,1,2 },{ 492,372,3,3 },
            { 495,372,1,2 },{ 503,372,1,2 },{ 504,372,2,3 },{ 506,372,1,2 },{ 515,372,1,1 },{ 516,372,6,3 },{ 522,372,1,1 },{ 528,372,1,1 },{ 529,372,3,3 },{ 532,372,1,2 },
            { 533,372,2,1 },{ 535,372,1,2 },{ 536,372,2,3 },{ 538,372,1,1 },{ 107,373,1,1 },{ 108,373,3,3 },{ 111,373,1,2 },{ 314,373,1,2 },{ 315,373,13,3 },{ 328,373,2,2 },
            { 330,373,2,1 },{ 349,373,1,1 },{ 350,373,7,3 },{ 357,373,1,1 },{ 359,373,1,1 },{ 360,373,5,3 },{ 365,373,1,2 },{ 378,373,1,2 },{ 379,373,3,3 },{ 382,373,1,2 },
            { 383,373,2,3 },{ 385,373,1,1 },{ 403,373,3,3 },{ 428,373,1,2 },{ 429,373,9,3 },{ 438,373,1,1 },{ 452,373,3,3 },{ 466,373,7,3 },{ 481,373,1,1 },{ 482,373,7,3 },
            { 489,373,1,1 },{ 492,373,3,3 },{ 495,373,1,1 },{ 503,373,3,3 },{ 506,373,1,1 },{ 515,373,1,1 },{ 516,373,6,3 },{ 522,373,1,1 },{ 529,373,1,2 },{ 530,373,7,3 },
            { 537,373,1,1 },{ 107,374,4,3 },{ 351,374,2,1 },{ 353,374,1,2 },{ 354,374,2,1 },{ 378,374,1,1 },{ 379,374,5,3 },{ 384,374,1,2 },{ 402,374,1,2 },{ 403,374,2,3 },
            { 405,374,1,2 },{ 452,374,1,1 },{ 453,374,1,2 },{ 454,374,1,1 },{ 483,374,2,1 },{ 485,374,1,2 },{ 486,374,2,1 },{ 491,374,1,1 },{ 492,374,3,3 },{ 495,374,1,1 },
            { 531,374,1,1 },{ 532,374,2,2 },{ 534,374,2,1 },{ 106,375,1,1 },{ 107,375,3,3 },{ 110,375,1,2 },{ 379,375,5,3 },{ 402,375,3,3 },{ 491,375,1,2 },{ 492,375,3,3 },
            { 106,376,4,1 },{ 379,376,4,3 },{ 383,376,1,1 },{ 401,376,1,2 },{ 402,376,2,3 },{ 404,376,1,2 },{ 491,376,3,3 },{ 494,376,1,2 },{ 379,377,1,2 },{ 380,377,2,3 },
            { 382,377,1,2 },{ 401,377,3,2 },{ 478,377,2,3 },{ 490,377,1,1 },{ 491,377,3,3 },{ 369,378,2,2 },{ 378,378,1,1 },{ 379,378,2,3 },{ 381,378,1,2 },{ 478,378,2,3 },
            { 480,378,1,1 },{ 489,378,1,1 },{ 490,378,3,3 },{ 493,378,1,1 },{ 369,379,2,3 },{ 371,379,1,1 },{ 377,379,1,2 },{ 378,379,2,3 },{ 380,379,1,2 },{ 477,379,1,1 },
            { 478,379,2,3 },{ 480,379,1,2 },{ 488,379,1,1 },{ 489,379,3,3 },{ 492,379,1,2 },{ 369,380,3,3 },{ 372,380,3,1 },{ 375,380,1,2 },{ 376,380,3,3 },{ 379,380,1,2 },
            { 477,380,1,1 },{ 478,380,4,3 },{ 482,380,5,1 },{ 487,380,1,2 },{ 488,380,3,3 },{ 491,380,1,1 },{ 368,381,1,1 },{ 369,381,9,3 },{ 378,381,1,1 },{ 477,381,1,1 },
            { 478,381,1,2 },{ 479,381,10,3 },{ 489,381,1,2 },{ 369,382,1,1 },{ 370,382,5,2 },{ 375,382,2,1 },{ 480,382,2,1 },{ 482,382,4,2 },{ 486,382,2,1 },{ 382,397,1,1 },
            { 383,397,6,2 },{ 320,398,11,1 },{ 348,398,1,1 },{ 349,398,1,2 },{ 350,398,1,1 },{ 382,398,7,3 },{ 74,399,1,2 },{ 75,399,13,3 },{ 319,399,1,1 },{ 320,399,11,3 },
            { 347,399,1,1 },{ 348,399,3,3 },{ 351,399,1,1 },{ 382,399,3,1 },{ 385,399,3,3 },{ 388,399,1,2 },{ 74,400,14,3 },{ 319,400,1,1 },{ 320,400,3,2 },{ 323,400,4,3 },
            { 327,400,3,2 },{ 330,400,1,1 },{ 347,400,1,2 },{ 348,400,3,3 },{ 351,400,1,1 },{ 385,400,3,3 },{ 388,400,1,2 },{ 410,400,3,2 },{ 74,401,3,1 },{ 77,401,1,2 },
            { 78,401,6,3 },{ 84,401,4,1 },{ 323,401,4,3 },{ 347,401,1,2 },{ 348,401,3,3 },{ 385,401,3,3 },{ 388,401,1,1 },{ 409,401,1,1 },{ 410,401,3,3 },{ 77,402,7,3 },
            { 322,402,1,1 },{ 323,402,3,3 },{ 326,402,1,2 },{ 348,402,2,2 },{ 384,402,1,1 },{ 385,402,3,3 },{ 409,402,1,2 },{ 410,402,3,3 },{ 77,403,7,3 },{ 322,403,1,1 },
            { 323,403,3,3 },{ 326,403,1,1 },{ 384,403,1,2 },{ 385,403,3,3 },{ 409,403,1,2 },{ 410,403,2,3 },{ 412,403,1,2 },{ 76,404,1,1 },{ 77,404,6,3 },{ 83,404,1,2 },
            { 322,404,1,2 },{ 323,404,3,3 },{ 326,404,1,1 },{ 384,404,1,2 },{ 385,404,2,3 },{ 387,404,1,2 },{ 409,404,3,3 },{ 412,404,1,2 },{ 76,405,1,1 },{ 77,405,6,3 },
            { 83,405,1,2 },{ 322,405,1,2 },{ 323,405,3,3 },{ 384,405,3,3 },{ 387,405,1,2 },{ 409,405,3,3 },{ 412,405,1,1 },{ 76,406,1,2 },{ 77,406,6,3 },{ 83,406,1,1 },
            { 322,406,4,3 },{ 344,406,6,1 },{ 367,406,1,1 },{ 368,406,7,2 },{ 375,406,1,1 },{ 384,406,3,3 },{ 387,406,1,1 },{ 391,406,1,1 },{ 392,406,4,2 },{ 396,406,1,1 },
            { 406,406,3,1 },{ 409,406,3,3 },{ 412,406,7,1 },{ 427,406,1,1 },{ 428,406,6,2 },{ 434,406,1,1 },{ 76,407,1,2 },{ 77,407,6,3 },{ 321,407,1,1 },{ 322,407,3,3 },
            { 325,407,1,2 },{ 343,407,1,2 },{ 344,407,6,3 },{ 350,407,1,1 },{ 364,407,1,1 },{ 365,407,1,2 },{ 366,407,10,3 },{ 383,407,1,1 },{ 384,407,3,3 },{ 387,407,1,1 },
            { 389,407,1,2 },{ 390,407,7,3 },{ 397,407,1,2 },{ 405,407,1,2 },{ 406,407,12,3 },{ 418,407,1,2 },{ 425,407,1,1 },{ 426,407,10,3 },{ 436,407,1,2 },{ 437,407,1,1 },
            { 76,408,7,3 },{ 321,408,1,1 },{ 322,408,3,3 },{ 325,408,1,1 },{ 343,408,3,2 },{ 346,408,4,3 },{ 363,408,1,2 },{ 364,408,3,3 },{ 367,408,1,2 },{ 368,408,2,1 },
            { 371,408,1,1 },{ 372,408,1,2 },{ 373,408,3,3 },{ 383,408,1,2 },{ 384,408,3,3 },{ 388,408,1,2 },{ 389,408,9,3 },{ 398,408,1,1 },{ 405,408,3,2 },{ 408,408,4,3 },
            { 412,408,6,2 },{ 418,408,1,1 },{ 424,408,1,2 },{ 425,408,2,3 },{ 427,408,1,2 },{ 428,408,2,1 },{ 432,408,1,1 },{ 433,408,1,2 },{ 434,408,3,3 },{ 437,408,1,2 },
            { 75,409,1,1 },{ 76,409,6,3 },{ 82,409,1,2 },{ 321,409,1,2 },{ 322,409,3,3 },{ 325,409,1,1 },{ 346,409,1,2 },{ 347,409,3,3 },{ 361,409,1,1 },{ 362,409,3,3 },
            { 365,409,1,2 },{ 372,409,1,2 },{ 373,409,2,3 },{ 375,409,1,2 },{ 383,409,1,2 },{ 384,409,2,3 },{ 386,409,2,2 },{ 388,409,1,3 },{ 389,409,1,1 },{ 394,409,1,2 },
            { 395,409,3,3 },{ 398,409,1,2 },{ 408,409,3,3 },{ 411,409,1,2 },{ 423,409,1,2 },{ 424,409,2,3 },{ 426,409,1,2 },{ 434,409,1,2 },{ 435,409,2,3 },{ 437,409,1,1 },
            { 75,410,1,1 },{ 76,410,6,3 },{ 82,410,1,2 },{ 321,410,1,2 },{ 322,410,3,3 },{ 346,410,1,2 },{ 347,410,2,3 },{ 349,410,1,2 },{ 360,410,1,1 },{ 361,410,3,3 },
            { 364,410,1,1 },{ 372,410,3,3 },{ 375,410,1,2 },{ 383,410,5,3 },{ 395,410,3,3 },{ 398,410,1,2 },{ 408,410,3,3 },{ 411,410,1,1 },{ 422,410,1,1 },{ 423,410,3,3 },
            { 434,410,1,1 },{ 435,410,2,3 },{ 437,410,1,1 },{ 75,411,1,2 },{ 76,411,6,3 },{ 82,411,1,1 },{ 321,411,4,3 },{ 346,411,3,3 },{ 349,411,1,1 },{ 359,411,1,1 },
            { 360,411,3,3 },{ 363,411,1,1 },{ 372,411,3,3 },{ 375,411,1,1 },{ 383,411,4,3 },{ 387,411,1,1 },{ 395,411,4,3 },{ 407,411,1,1 },{ 408,411,3,3 },{ 411,411,1,1 },
            { 422,411,1,2 },{ 423,411,2,3 },{ 425,411,1,2 },{ 435,411,2,3 },{ 75,412,1,2 },{ 76,412,6,3 },{ 82,412,1,1 },{ 320,412,1,1 },{ 321,412,3,3 },{ 324,412,1,2 },
            { 345,412,1,1 },{ 346,412,3,3 },{ 349,412,1,1 },{ 359,412,3,3 },{ 362,412,1,2 },{ 371,412,1,1 },{ 372,412,3,3 },{ 375,412,1,1 },{ 382,412,1,1 },{ 383,412,3,3 },
            { 386,412,1,2 },{ 395,412,3,3 },{ 398,412,1,2 },{ 407,412,1,2 },{ 408,412,3,3 },{ 422,412,3,3 },{ 425,412,1,2 },{ 435,412,2,1 },{ 75,413,7,3 },{ 320,413,1,1 },
            { 321,413,3,3 },{ 324,413,1,2 },{ 345,413,1,1 },{ 346,413,3,3 },{ 358,413,1,2 },{ 359,413,3,3 },{ 371,413,1,2 },{ 372,413,3,3 },{ 382,413,1,1 },{ 383,413,3,3 },
            { 386,413,1,1 },{ 395,413,3,3 },{ 398,413,1,2 },{ 407,413,1,2 },{ 408,413,2,3 },{ 410,413,1,2 },{ 422,413,4,3 },{ 426,413,1,1 },{ 74,414,1,1 },{ 75,414,6,3 },
            { 81,414,1,2 },{ 320,414,1,2 },{ 321,414,3,3 },{ 324,414,1,1 },{ 345,414,1,2 },{ 346,414,3,3 },{ 358,414,3,3 },{ 361,414,1,1 },{ 371,414,1,2 },{ 372,414,2,3 },
            { 374,414,1,2 },{ 382,414,1,2 },{ 383,414,3,3 },{ 395,414,3,3 },{ 398,414,1,1 },{ 407,414,3,3 },{ 410,414,1,2 },{ 422,414,1,2 },{ 423,414,4,3 },{ 427,414,1,2 },
            { 428,414,1,1 },{ 74,415,1,1 },{ 75,415,6,3 },{ 81,415,1,2 },{ 320,415,1,2 },{ 321,415,3,3 },{ 345,415,1,2 },{ 346,415,2,3 },{ 348,415,1,2 },{ 357,415,1,2 },
            { 358,415,3,3 },{ 371,415,3,3 },{ 374,415,1,2 },{ 382,415,3,3 },{ 385,415,1,2 },{ 394,415,1,1 },{ 395,415,3,3 },{ 398,415,1,1 },{ 407,415,3,3 },{ 410,415,1,1 },
            { 422,415,1,1 },{ 423,415,7,3 },{ 430,415,1,2 },{ 431,415,1,1 },{ 74,416,1,2 },{ 75,416,6,3 },{ 81,416,1,1 },{ 320,416,4,3 },{ 345,416,3,3 },{ 348,416,1,2 },
            { 357,416,3,3 },{ 360,416,1,2 },{ 371,416,3,3 },{ 374,416,1,1 },{ 382,416,3,3 },{ 385,416,1,1 },{ 394,416,1,1 },{ 395,416,3,3 },{ 406,416,1,1 },{ 407,416,3,3 },
            { 410,416,1,1 },{ 423,416,1,1 },{ 424,416,1,2 },{ 425,416,8,3 },{ 433,416,1,2 },{ 74,417,1,2 },{ 75,417,6,3 },{ 81,417,1,1 },{ 320,417,3,3 },{ 323,417,1,2 },
            { 344,417,1,1 },{ 345,417,3,3 },{ 348,417,1,1 },{ 356,417,1,1 },{ 357,417,3,3 },{ 360,417,1,1 },{ 370,417,1,1 },{ 371,417,3,3 },{ 374,417,1,1 },{ 381,417,1,1 },
            { 382,417,3,3 },{ 385,417,1,1 },{ 394,417,1,2 },{ 395,417,3,3 },{ 406,417,1,1 },{ 407,417,3,3 },{ 425,417,1,1 },{ 426,417,1,2 },{ 427,417,8,3 },{ 435,417,1,1 },
            { 74,418,7,3 },{ 319,418,1,1 },{ 320,418,3,3 },{ 323,418,1,2 },{ 344,418,1,1 },{ 345,418,3,3 },{ 356,418,1,2 },{ 357,418,3,3 },{ 370,418,1,2 },{ 371,418,3,3 },
            { 381,418,1,1 },{ 382,418,3,3 },{ 394,418,3,3 },{ 397,418,1,2 },{ 406,418,1,2 },{ 407,418,3,3 },{ 428,418,1,1 },{ 429,418,1,2 },{ 430,418,6,3 },{ 74,419,6,3 },
            { 80,419,1,2 },{ 91,419,1,1 },{ 92,419,2,2 },{ 319,419,1,2 },{ 320,419,3,3 },{ 323,419,1,1 },{ 344,419,1,2 },{ 345,419,3,3 },{ 356,419,1,2 },{ 357,419,3,3 },
            { 370,419,1,2 },{ 371,419,2,3 },{ 373,419,1,2 },{ 381,419,1,2 },{ 382,419,3,3 },{ 394,419,3,3 },{ 397,419,1,1 },{ 406,419,3,3 },{ 409,419,1,2 },{ 431,419,1,2 },
            { 432,419,4,3 },{ 436,419,1,1 },{ 73,420,1,1 },{ 74,420,6,3 },{ 80,420,1,2 },{ 91,420,1,2 },{ 92,420,1,3 },{ 93,420,1,2 },{ 319,420,1,2 },{ 320,420,3,3 },
            { 336,420,2,3 },{ 338,420,1,1 },{ 344,420,1,2 },{ 345,420,2,3 },{ 347,420,1,2 },{ 356,420,3,3 },{ 359,420,1,2 },{ 370,420,3,3 },{ 373,420,1,2 },{ 381,420,3,3 },
            { 384,420,1,2 },{ 393,420,1,1 },{ 394,420,3,3 },{ 397,420,1,1 },{ 406,420,3,3 },{ 409,420,1,1 },{ 432,420,1,2 },{ 433,420,3,3 },{ 436,420,1,1 },{ 73,421,1,2 },
            { 74,421,6,3 },{ 80,421,1,1 },{ 91,421,2,3 },{ 93,421,1,1 },{ 319,421,4,3 },{ 336,421,2,3 },{ 338,421,1,1 },{ 344,421,3,3 },{ 347,421,1,2 },{ 356,421,3,3 },
            { 359,421,1,2 },{ 369,421,1,2 },{ 370,421,3,3 },{ 373,421,1,1 },{ 381,421,3,3 },{ 384,421,1,1 },{ 393,421,1,1 },{ 394,421,3,3 },{ 405,421,1,1 },{ 406,421,3,3 },
            { 409,421,1,1 },{ 420,421,1,2 },{ 421,421,1,3 },{ 422,421,1,1 },{ 432,421,1,2 },{ 433,421,3,3 },{ 73,422,1,2 },{ 74,422,6,3 },{ 80,422,1,1 },{ 91,422,2,3 },
            { 93,422,1,1 },{ 319,422,3,3 },{ 322,422,1,2 },{ 335,422,1,1 },{ 336,422,2,3 },{ 344,422,3,3 },{ 347,422,1,1 },{ 356,422,1,2 },{ 357,422,3,3 },{ 368,422,1,1 },
            { 369,422,4,3 },{ 373,422,1,1 },{ 380,422,1,1 },{ 381,422,3,3 },{ 384,422,1,1 },{ 393,422,1,2 },{ 394,422,3,3 },{ 405,422,1,1 },{ 406,422,3,3 },{ 414,422,2,2 },
            { 416,422,1,1 },{ 420,422,2,3 },{ 422,422,1,1 },{ 432,422,1,2 },{ 433,422,2,3 },{ 435,422,1,2 },{ 70,423,3,1 },{ 73,423,7,3 },{ 80,423,1,2 },{ 81,423,9,1 },
            { 90,423,1,2 },{ 91,423,2,3 },{ 318,423,1,1 },{ 319,423,3,3 },{ 322,423,1,2 },{ 335,423,1,1 },{ 336,423,2,3 },{ 343,423,1,1 },{ 344,423,3,3 },{ 356,423,1,2 },
            { 357,423,3,3 },{ 360,423,1,1 },{ 368,423,5,3 },{ 380,423,1,1 },{ 381,423,3,3 },{ 393,423,1,2 },{ 394,423,2,3 },{ 396,423,1,2 },{ 405,423,1,2 },{ 406,423,3,3 },
            { 413,423,1,1 },{ 414,423,2,3 },{ 416,423,1,1 },{ 420,423,2,3 },{ 422,423,1,2 },{ 432,423,3,3 },{ 435,423,1,1 },{ 69,424,1,2 },{ 70,424,23,3 },{ 318,424,1,2 },
            { 319,424,3,3 },{ 322,424,1,2 },{ 323,424,12,1 },{ 335,424,1,2 },{ 336,424,1,3 },{ 337,424,1,2 },{ 343,424,1,2 },{ 344,424,3,3 },{ 356,424,1,1 },{ 357,424,4,3 },
            { 366,424,1,1 },{ 367,424,1,3 },{ 368,424,2,2 },{ 370,424,2,3 },{ 372,424,1,2 },{ 380,424,1,2 },{ 381,424,3,3 },{ 393,424,3,3 },{ 396,424,1,2 },{ 405,424,1,1 },
            { 406,424,3,3 },{ 413,424,1,2 },{ 414,424,2,3 },{ 419,424,1,1 },{ 420,424,3,3 },{ 423,424,1,1 },{ 431,424,3,3 },{ 434,424,1,2 },{ 69,425,1,2 },{ 70,425,22,3 },
            { 92,425,1,2 },{ 314,425,1,1 },{ 315,425,22,3 },{ 337,425,1,2 },{ 343,425,1,2 },{ 344,425,6,3 },{ 357,425,1,2 },{ 358,425,4,3 },{ 362,425,3,2 },{ 365,425,2,3 },
            { 367,425,1,2 },{ 369,425,3,3 },{ 372,425,1,2 },{ 380,425,1,2 },{ 381,425,2,3 },{ 383,425,1,2 },{ 392,425,1,1 },{ 393,425,6,3 },{ 399,425,1,1 },{ 405,425,1,1 },
            { 406,425,3,3 },{ 409,425,1,2 },{ 410,425,2,1 },{ 412,425,1,2 },{ 413,425,2,3 },{ 415,425,1,1 },{ 419,425,1,1 },{ 420,425,4,3 },{ 424,425,1,2 },{ 425,425,4,1 },
            { 429,425,1,2 },{ 430,425,3,3 },{ 433,425,1,2 },{ 314,426,1,2 },{ 315,426,22,3 },{ 337,426,1,1 },{ 343,426,7,3 },{ 358,426,1,1 },{ 359,426,7,3 },{ 366,426,1,1 },
            { 369,426,3,3 },{ 372,426,1,1 },{ 380,426,3,3 },{ 383,426,1,1 },{ 392,426,1,1 },{ 393,426,6,3 },{ 399,426,1,1 },{ 406,426,1,2 },{ 407,426,7,3 },{ 414,426,1,1 },
            { 420,426,1,1 },{ 421,426,1,2 },{ 422,426,9,3 },{ 431,426,1,2 },{ 432,426,1,1 },{ 360,427,2,1 },{ 362,427,1,2 },{ 363,427,2,1 },{ 368,427,1,1 },{ 369,427,3,3 },
            { 372,427,1,1 },{ 408,427,1,1 },{ 409,427,2,2 },{ 411,427,2,1 },{ 423,427,3,1 },{ 426,427,2,2 },{ 428,427,2,1 },{ 368,428,1,2 },{ 369,428,3,3 },{ 368,429,3,3 },
            { 371,429,1,2 },{ 355,430,2,3 },{ 367,430,1,1 },{ 368,430,3,3 },{ 355,431,2,3 },{ 357,431,1,1 },{ 366,431,1,1 },{ 367,431,3,3 },{ 370,431,1,1 },{ 354,432,1,1 },
            { 355,432,2,3 },{ 357,432,1,2 },{ 365,432,1,1 },{ 366,432,3,3 },{ 369,432,1,2 },{ 354,433,1,1 },{ 355,433,4,3 },{ 359,433,5,1 },{ 364,433,1,2 },{ 365,433,3,3 },
            { 368,433,1,1 },{ 354,434,1,1 },{ 355,434,1,2 },{ 356,434,10,3 },{ 366,434,1,2 },{ 357,435,2,1 },{ 359,435,4,2 },{ 363,435,2,1 },{ 371,450,7,2 },{ 384,450,7,2 },
            { 110,451,7,1 },{ 320,451,23,1 },{ 370,451,1,1 },{ 371,451,6,3 },{ 377,451,1,2 },{ 383,451,1,1 },{ 384,451,6,3 },{ 390,451,1,2 },{ 74,452,1,2 },{ 75,452,23,3 },
            { 98,452,1,1 },{ 107,452,1,1 },{ 108,452,1,2 },{ 109,452,10,3 },{ 119,452,1,2 },{ 120,452,1,1 },{ 319,452,1,1 },{ 320,452,23,3 },{ 371,452,3,1 },{ 374,452,3,3 },
            { 377,452,1,1 },{ 384,452,3,1 },{ 387,452,3,3 },{ 390,452,1,1 },{ 74,453,24,3 },{ 105,453,1,1 },{ 106,453,1,2 },{ 107,453,5,3 },{ 112,453,3,2 },{ 115,453,5,3 },
            { 120,453,1,2 },{ 319,453,1,1 },{ 320,453,3,2 },{ 323,453,19,3 },{ 342,453,1,2 },{ 373,453,1,1 },{ 374,453,3,3 },{ 377,453,1,1 },{ 386,453,1,1 },{ 387,453,3,3 },
            { 390,453,1,1 },{ 74,454,3,1 },{ 77,454,1,2 },{ 78,454,6,3 },{ 84,454,12,2 },{ 96,454,2,3 },{ 104,454,1,2 },{ 105,454,5,3 },{ 110,454,1,1 },{ 116,454,1,2 },
            { 117,454,3,3 },{ 120,454,1,1 },{ 323,454,4,3 },{ 340,454,1,2 },{ 341,454,1,3 },{ 342,454,1,2 },{ 373,454,1,1 },{ 374,454,3,3 },{ 386,454,1,1 },{ 387,454,3,3 },
            { 77,455,7,3 },{ 95,455,1,2 },{ 96,455,1,3 },{ 97,455,1,2 },{ 103,455,1,2 },{ 104,455,4,3 },{ 108,455,1,2 },{ 117,455,1,2 },{ 118,455,2,3 },{ 120,455,1,1 },
            { 322,455,1,1 },{ 323,455,3,3 },{ 326,455,1,2 },{ 340,455,2,3 },{ 342,455,1,1 },{ 373,455,1,2 },{ 374,455,3,3 },{ 386,455,1,2 },{ 387,455,3,3 },{ 77,456,7,3 },
            { 95,456,2,3 },{ 97,456,1,2 },{ 102,456,1,2 },{ 103,456,5,3 },{ 117,456,1,1 },{ 118,456,2,3 },{ 322,456,1,1 },{ 323,456,3,3 },{ 326,456,1,1 },{ 340,456,2,3 },
            { 342,456,1,1 },{ 373,456,1,2 },{ 374,456,2,3 },{ 376,456,1,2 },{ 386,456,1,2 },{ 387,456,2,3 },{ 389,456,1,2 },{ 76,457,1,1 },{ 77,457,6,3 },{ 83,457,1,2 },
            { 95,457,2,3 },{ 97,457,1,1 },{ 101,457,1,1 },{ 102,457,5,3 },{ 107,457,1,1 },{ 118,457,2,1 },{ 322,457,1,2 },{ 323,457,3,3 },{ 326,457,1,1 },{ 339,457,1,1 },
            { 340,457,2,3 },{ 373,457,3,3 },{ 376,457,1,1 },{ 386,457,3,3 },{ 389,457,1,1 },{ 76,458,1,1 },{ 77,458,6,3 },{ 83,458,1,2 },{ 95,458,2,1 },{ 101,458,6,3 },
            { 322,458,1,2 },{ 323,458,3,3 },{ 372,458,1,1 },{ 373,458,3,3 },{ 376,458,1,1 },{ 385,458,1,1 },{ 386,458,3,3 },{ 389,458,1,1 },{ 76,459,1,2 },{ 77,459,6,3 },
            { 83,459,1,1 },{ 90,459,3,1 },{ 100,459,1,2 },{ 101,459,5,3 },{ 106,459,1,2 },{ 322,459,4,3 },{ 345,459,7,1 },{ 361,459,3,1 },{ 372,459,1,1 },{ 373,459,3,3 },
            { 385,459,1,1 },{ 386,459,3,3 },{ 413,459,1,1 },{ 414,459,6,2 },{ 420,459,1,1 },{ 428,459,7,1 },{ 438,459,1,1 },{ 439,459,5,2 },{ 460,459,1,1 },{ 461,459,5,2 },
            { 466,459,1,1 },{ 476,459,5,1 },{ 491,459,3,1 },{ 501,459,4,1 },{ 76,460,1,2 },{ 77,460,6,3 },{ 90,460,2,3 },{ 92,460,1,1 },{ 100,460,6,3 },{ 106,460,1,1 },
            { 321,460,1,1 },{ 322,460,3,3 },{ 325,460,1,2 },{ 335,460,1,2 },{ 336,460,1,3 },{ 337,460,1,2 },{ 345,460,6,3 },{ 351,460,1,2 },{ 360,460,1,1 },{ 361,460,3,3 },
            { 364,460,1,1 },{ 372,460,1,2 },{ 373,460,3,3 },{ 385,460,1,2 },{ 386,460,3,3 },{ 411,460,1,1 },{ 412,460,10,3 },{ 422,460,1,2 },{ 423,460,1,1 },{ 428,460,1,2 },
            { 429,460,6,3 },{ 437,460,1,2 },{ 438,460,7,3 },{ 445,460,1,1 },{ 458,460,1,1 },{ 459,460,9,3 },{ 468,460,1,2 },{ 475,460,1,2 },{ 476,460,5,3 },{ 490,460,1,1 },
            { 491,460,2,3 },{ 493,460,1,2 },{ 500,460,1,2 },{ 501,460,4,3 },{ 505,460,1,1 },{ 76,461,7,3 },{ 89,461,1,1 },{ 90,461,2,3 },{ 92,461,1,1 },{ 99,461,1,1 },
            { 100,461,6,3 },{ 108,461,1,1 },{ 109,461,2,2 },{ 111,461,1,3 },{ 112,461,2,2 },{ 114,461,2,1 },{ 321,461,1,1 },{ 322,461,3,3 },{ 325,461,1,1 },{ 335,461,1,2 },
            { 336,461,1,3 },{ 337,461,1,2 },{ 344,461,1,1 },{ 345,461,2,2 },{ 347,461,4,3 },{ 351,461,1,1 },{ 360,461,1,1 },{ 361,461,3,3 },{ 372,461,1,2 },{ 373,461,2,3 },
            { 375,461,1,2 },{ 385,461,1,2 },{ 386,461,2,3 },{ 388,461,1,2 },{ 410,461,1,2 },{ 411,461,2,3 },{ 413,461,1,2 },{ 414,461,2,1 },{ 418,461,1,1 },{ 419,461,1,2 },
            { 420,461,3,3 },{ 423,461,1,2 },{ 428,461,3,2 },{ 431,461,4,3 },{ 436,461,3,3 },{ 439,461,2,2 },{ 441,461,5,3 },{ 456,461,1,1 },{ 457,461,4,3 },{ 461,461,2,1 },
            { 464,461,1,1 },{ 465,461,1,2 },{ 466,461,3,3 },{ 469,461,1,2 },{ 475,461,2,2 },{ 477,461,4,3 },{ 490,461,1,2 },{ 491,461,3,3 },{ 500,461,3,2 },{ 503,461,2,3 },
            { 505,461,1,1 },{ 75,462,1,1 },{ 76,462,6,3 },{ 82,462,1,2 },{ 89,462,1,1 },{ 90,462,2,3 },{ 99,462,1,2 },{ 100,462,5,3 },{ 105,462,2,2 },{ 107,462,9,3 },
            { 116,462,1,2 },{ 321,462,1,2 },{ 322,462,3,3 },{ 325,462,1,1 },{ 335,462,2,3 },{ 337,462,1,1 },{ 347,462,1,1 },{ 348,462,3,3 },{ 351,462,1,1 },{ 360,462,1,2 },
            { 361,462,3,3 },{ 372,462,3,3 },{ 375,462,1,2 },{ 385,462,3,3 },{ 388,462,1,2 },{ 409,462,1,2 },{ 410,462,2,3 },{ 412,462,1,2 },{ 420,462,1,2 },{ 421,462,2,3 },
            { 423,462,1,1 },{ 431,462,3,3 },{ 434,462,3,2 },{ 437,462,1,1 },{ 442,462,1,2 },{ 443,462,3,3 },{ 446,462,1,1 },{ 455,462,1,1 },{ 456,462,3,3 },{ 459,462,1,2 },
            { 466,462,1,1 },{ 467,462,3,3 },{ 470,462,1,2 },{ 477,462,1,1 },{ 478,462,3,3 },{ 481,462,1,1 },{ 489,462,1,1 },{ 490,462,4,3 },{ 502,462,1,1 },{ 503,462,2,3 },
            { 75,463,1,1 },{ 76,463,16,3 },{ 99,463,9,3 },{ 108,463,3,1 },{ 111,463,6,3 },{ 117,463,1,2 },{ 321,463,1,2 },{ 322,463,3,3 },{ 325,463,10,2 },{ 335,463,2,3 },
            { 347,463,1,2 },{ 348,463,3,3 },{ 360,463,3,3 },{ 363,463,1,2 },{ 371,463,1,1 },{ 372,463,3,3 },{ 375,463,1,1 },{ 384,463,1,1 },{ 385,463,3,3 },{ 388,463,1,1 },
            { 408,463,1,1 },{ 409,463,3,3 },{ 420,463,1,1 },{ 421,463,2,3 },{ 423,463,1,1 },{ 431,463,4,3 },{ 435,463,1,2 },{ 443,463,3,3 },{ 446,463,1,2 },{ 454,463,1,1 },
            { 455,463,3,3 },{ 458,463,1,2 },{ 467,463,1,2 },{ 468,463,3,3 },{ 477,463,1,1 },{ 478,463,3,3 },{ 481,463,1,1 },{ 489,463,1,2 },{ 490,463,4,3 },{ 494,463,1,1 },
            { 502,463,1,2 },{ 503,463,1,3 },{ 504,463,1,2 },{ 75,464,1,2 },{ 76,464,15,3 },{ 91,464,1,2 },{ 98,464,1,1 },{ 99,464,8,3 },{ 111,464,1,1 },{ 112,464,6,3 },
            { 118,464,1,1 },{ 321,464,16,3 },{ 347,464,1,2 },{ 348,464,2,3 },{ 350,464,1,2 },{ 360,464,3,3 },{ 363,464,1,1 },{ 371,464,1,1 },{ 372,464,3,3 },{ 384,464,1,1 },
            { 385,464,3,3 },{ 408,464,1,2 },{ 409,464,2,3 },{ 411,464,1,2 },{ 421,464,2,3 },{ 430,464,1,1 },{ 431,464,4,3 },{ 443,464,3,3 },{ 446,464,1,2 },{ 454,464,4,3 },
            { 467,464,1,1 },{ 468,464,3,3 },{ 471,464,1,1 },{ 478,464,3,3 },{ 481,464,1,1 },{ 488,464,1,1 },{ 489,464,5,3 },{ 494,464,1,1 },{ 502,464,2,3 },{ 504,464,1,1 },
            { 75,465,1,2 },{ 76,465,6,3 },{ 82,465,7,2 },{ 89,465,2,3 },{ 91,465,1,2 },{ 98,465,1,2 },{ 99,465,7,3 },{ 106,465,1,1 },{ 112,465,6,3 },{ 118,465,1,2 },
            { 320,465,1,1 },{ 321,465,4,3 },{ 325,465,9,2 },{ 334,465,2,3 },{ 336,465,1,2 },{ 347,465,3,3 },{ 350,465,1,2 },{ 359,465,1,1 },{ 360,465,3,3 },{ 363,465,1,1 },
            { 371,465,1,2 },{ 372,465,3,3 },{ 384,465,1,2 },{ 385,465,3,3 },{ 408,465,3,3 },{ 411,465,1,2 },{ 421,465,2,1 },{ 430,465,1,1 },{ 431,465,3,3 },{ 434,465,1,1 },
            { 443,465,3,3 },{ 446,465,1,2 },{ 453,465,1,2 },{ 454,465,3,3 },{ 457,465,1,1 },{ 467,465,1,1 },{ 468,465,3,3 },{ 471,465,1,2 },{ 478,465,3,3 },{ 481,465,1,2 },
            { 488,465,1,2 },{ 489,465,1,3 },{ 490,465,1,2 },{ 491,465,3,3 },{ 494,465,1,1 },{ 501,465,1,1 },{ 502,465,2,3 },{ 75,466,7,3 },{ 89,466,2,3 },{ 91,466,1,1 },
            { 98,466,7,3 },{ 105,466,1,2 },{ 112,466,7,3 },{ 320,466,1,1 },{ 321,466,3,3 },{ 324,466,1,2 },{ 334,466,1,2 },{ 335,466,1,3 },{ 336,466,1,2 },{ 347,466,3,3 },
            { 350,466,1,1 },{ 359,466,1,1 },{ 360,466,3,3 },{ 371,466,1,2 },{ 372,466,2,3 },{ 374,466,1,2 },{ 384,466,1,2 },{ 385,466,2,3 },{ 387,466,1,2 },{ 408,466,4,3 },
            { 412,466,1,1 },{ 430,466,1,2 },{ 431,466,3,3 },{ 443,466,3,3 },{ 446,466,1,1 },{ 453,466,4,3 },{ 467,466,1,1 },{ 468,466,3,3 },{ 471,466,1,2 },{ 478,466,3,3 },
            { 481,466,1,2 },{ 487,466,1,1 },{ 488,466,1,3 },{ 489,466,1,2 },{ 491,466,3,3 },{ 494,466,1,2 },{ 501,466,1,2 },{ 502,466,1,3 },{ 503,466,1,2 },{ 74,467,1,1 },
            { 75,467,6,3 },{ 81,467,1,2 },{ 88,467,1,1 },{ 89,467,2,3 },{ 98,467,7,3 },{ 105,467,1,1 },{ 112,467,7,3 },{ 320,467,1,2 },{ 321,467,3,3 },{ 324,467,1,1 },
            { 334,467,2,3 },{ 336,467,1,1 },{ 346,467,1,1 },{ 347,467,3,3 },{ 350,467,1,1 },{ 359,467,1,2 },{ 360,467,3,3 },{ 371,467,3,3 },{ 374,467,1,2 },{ 384,467,3,3 },
            { 387,467,1,2 },{ 408,467,1,2 },{ 409,467,4,3 },{ 413,467,1,2 },{ 414,467,1,1 },{ 430,467,1,2 },{ 431,467,2,3 },{ 433,467,1,2 },{ 442,467,1,1 },{ 443,467,3,3 },
            { 446,467,1,1 },{ 452,467,1,1 },{ 453,467,3,3 },{ 456,467,1,2 },{ 467,467,1,1 },{ 468,467,3,3 },{ 471,467,1,2 },{ 478,467,1,2 },{ 479,467,3,3 },{ 487,467,1,2 },
            { 488,467,1,3 },{ 489,467,1,1 },{ 491,467,3,3 },{ 494,467,1,2 },{ 501,467,2,3 },{ 503,467,1,1 },{ 74,468,1,1 },{ 75,468,6,3 },{ 81,468,1,2 },{ 88,468,1,2 },
            { 89,468,2,3 },{ 98,468,7,3 },{ 105,468,1,1 },{ 112,468,7,3 },{ 320,468,1,2 },{ 321,468,3,3 },{ 333,468,1,1 },{ 334,468,2,3 },{ 336,468,1,1 },{ 346,468,1,1 },
            { 347,468,3,3 },{ 359,468,1,2 },{ 360,468,2,3 },{ 362,468,1,2 },{ 371,468,3,3 },{ 374,468,1,1 },{ 384,468,3,3 },{ 387,468,1,1 },{ 408,468,1,1 },{ 409,468,7,3 },
            { 416,468,1,2 },{ 417,468,1,1 },{ 430,468,3,3 },{ 433,468,1,1 },{ 442,468,1,1 },{ 443,468,3,3 },{ 452,468,1,2 },{ 453,468,3,3 },{ 456,468,1,1 },{ 467,468,1,1 },
            { 468,468,3,3 },{ 471,468,1,2 },{ 478,468,1,2 },{ 479,468,3,3 },{ 486,468,1,1 },{ 487,468,1,3 },{ 488,468,1,2 },{ 491,468,1,2 },{ 492,468,3,3 },{ 500,468,1,1 },
            { 501,468,2,3 },{ 74,469,1,2 },{ 75,469,6,3 },{ 81,469,1,1 },{ 97,469,1,1 },{ 98,469,7,3 },{ 111,469,1,1 },{ 112,469,7,3 },{ 320,469,4,3 },{ 334,469,2,1 },
            { 346,469,1,2 },{ 347,469,3,3 },{ 359,469,3,3 },{ 362,469,1,1 },{ 370,469,1,1 },{ 371,469,3,3 },{ 383,469,1,1 },{ 384,469,3,3 },{ 409,469,1,1 },{ 410,469,1,2 },
            { 411,469,8,3 },{ 419,469,1,2 },{ 429,469,1,1 },{ 430,469,3,3 },{ 433,469,1,1 },{ 442,469,1,2 },{ 443,469,3,3 },{ 452,469,4,3 },{ 467,469,1,2 },{ 468,469,3,3 },
            { 471,469,1,2 },{ 478,469,1,1 },{ 479,469,3,3 },{ 486,469,2,3 },{ 488,469,1,1 },{ 491,469,1,2 },{ 492,469,3,3 },{ 500,469,2,3 },{ 502,469,1,2 },{ 74,470,1,2 },
            { 75,470,6,3 },{ 81,470,1,1 },{ 97,470,1,1 },{ 98,470,6,3 },{ 104,470,1,2 },{ 111,470,1,1 },{ 112,470,6,3 },{ 118,470,1,2 },{ 320,470,3,3 },{ 323,470,1,2 },
            { 346,470,3,3 },{ 349,470,1,2 },{ 358,470,1,1 },{ 359,470,3,3 },{ 362,470,1,1 },{ 370,470,1,2 },{ 371,470,3,3 },{ 383,470,1,2 },{ 384,470,3,3 },{ 411,470,1,1 },
            { 412,470,1,2 },{ 413,470,8,3 },{ 421,470,1,1 },{ 429,470,1,1 },{ 430,470,3,3 },{ 442,470,1,2 },{ 443,470,2,3 },{ 445,470,1,2 },{ 452,470,4,3 },{ 467,470,1,2 },
            { 468,470,3,3 },{ 471,470,1,1 },{ 478,470,1,1 },{ 479,470,3,3 },{ 482,470,1,1 },{ 485,470,1,1 },{ 486,470,1,3 },{ 487,470,1,2 },{ 491,470,1,2 },{ 492,470,3,3 },
            { 499,470,1,1 },{ 500,470,2,3 },{ 502,470,1,1 },{ 74,471,7,3 },{ 97,471,1,1 },{ 98,471,6,3 },{ 104,471,1,2 },{ 111,471,1,2 },{ 112,471,6,3 },{ 118,471,1,1 },
            { 319,471,1,1 },{ 320,471,3,3 },{ 323,471,1,2 },{ 346,471,3,3 },{ 349,471,1,1 },{ 358,471,1,1 },{ 359,471,3,3 },{ 370,471,1,2 },{ 371,471,2,3 },{ 373,471,1,2 },
            { 383,471,1,2 },{ 384,471,2,3 },{ 386,471,1,2 },{ 414,471,1,1 },{ 415,471,1,2 },{ 416,471,6,3 },{ 429,471,1,2 },{ 430,471,3,3 },{ 442,471,3,3 },{ 445,471,1,2 },
            { 451,471,1,1 },{ 452,471,3,3 },{ 455,471,1,2 },{ 467,471,4,3 },{ 478,471,1,1 },{ 479,471,3,3 },{ 482,471,1,1 },{ 485,471,2,3 },{ 487,471,1,1 },{ 491,471,1,1 },
            { 492,471,3,3 },{ 495,471,1,1 },{ 499,471,2,3 },{ 501,471,1,2 },{ 74,472,6,3 },{ 80,472,1,2 },{ 98,472,6,3 },{ 104,472,1,1 },{ 111,472,7,3 },{ 118,472,1,1 },
            { 319,472,1,2 },{ 320,472,3,3 },{ 323,472,1,1 },{ 345,472,1,1 },{ 346,472,3,3 },{ 349,472,1,1 },{ 358,472,1,2 },{ 359,472,3,3 },{ 370,472,3,3 },{ 373,472,1,2 },
            { 383,472,3,3 },{ 386,472,1,2 },{ 417,472,1,2 },{ 418,472,4,3 },{ 422,472,1,1 },{ 429,472,1,2 },{ 430,472,2,3 },{ 432,472,1,2 },{ 441,472,1,1 },{ 442,472,3,3 },
            { 445,472,1,1 },{ 451,472,1,1 },{ 452,472,3,3 },{ 455,472,1,2 },{ 466,472,1,1 },{ 467,472,3,3 },{ 470,472,1,2 },{ 479,472,3,3 },{ 482,472,1,2 },{ 484,472,1,1 },
            { 485,472,1,3 },{ 486,472,1,2 },{ 491,472,1,1 },{ 492,472,3,3 },{ 495,472,1,1 },{ 498,472,1,2 },{ 499,472,2,3 },{ 501,472,1,1 },{ 73,473,1,1 },{ 74,473,6,3 },
            { 80,473,1,2 },{ 98,473,6,3 },{ 104,473,1,1 },{ 111,473,6,3 },{ 117,473,1,2 },{ 319,473,1,2 },{ 320,473,3,3 },{ 345,473,1,1 },{ 346,473,3,3 },{ 349,473,1,1 },
            { 358,473,3,3 },{ 361,473,1,2 },{ 370,473,3,3 },{ 373,473,1,1 },{ 383,473,3,3 },{ 386,473,1,1 },{ 418,473,1,2 },{ 419,473,3,3 },{ 422,473,1,1 },{ 429,473,3,3 },
            { 432,473,1,2 },{ 441,473,1,1 },{ 442,473,3,3 },{ 451,473,1,1 },{ 452,473,3,3 },{ 455,473,1,2 },{ 466,473,1,2 },{ 467,473,3,3 },{ 470,473,1,1 },{ 479,473,3,3 },
            { 482,473,1,2 },{ 484,473,2,3 },{ 492,473,3,3 },{ 495,473,1,2 },{ 497,473,1,1 },{ 498,473,2,3 },{ 500,473,1,2 },{ 73,474,1,2 },{ 74,474,6,3 },{ 80,474,1,1 },
            { 98,474,1,2 },{ 99,474,5,3 },{ 104,474,1,1 },{ 110,474,1,2 },{ 111,474,6,3 },{ 117,474,1,1 },{ 319,474,4,3 },{ 345,474,1,2 },{ 346,474,3,3 },{ 357,474,1,1 },
            { 358,474,3,3 },{ 361,474,1,2 },{ 369,474,1,1 },{ 370,474,3,3 },{ 373,474,1,1 },{ 382,474,1,1 },{ 383,474,3,3 },{ 386,474,1,1 },{ 406,474,1,2 },{ 407,474,1,3 },
            { 408,474,1,1 },{ 418,474,1,2 },{ 419,474,3,3 },{ 428,474,1,1 },{ 429,474,3,3 },{ 432,474,1,1 },{ 441,474,1,2 },{ 442,474,3,3 },{ 452,474,3,3 },{ 455,474,1,2 },
            { 466,474,3,3 },{ 469,474,1,2 },{ 479,474,1,2 },{ 480,474,2,3 },{ 482,474,2,2 },{ 484,474,1,3 },{ 485,474,1,2 },{ 492,474,3,3 },{ 495,474,1,2 },{ 496,474,1,1 },
            { 497,474,3,3 },{ 73,475,1,2 },{ 74,475,6,3 },{ 80,475,1,1 },{ 98,475,1,1 },{ 99,475,5,3 },{ 104,475,1,1 },{ 110,475,6,3 },{ 116,475,1,1 },{ 319,475,3,3 },
            { 322,475,1,2 },{ 345,475,1,2 },{ 346,475,3,3 },{ 357,475,4,3 },{ 361,475,1,1 },{ 369,475,1,2 },{ 370,475,3,3 },{ 382,475,1,2 },{ 383,475,3,3 },{ 406,475,2,3 },
            { 408,475,1,1 },{ 418,475,1,2 },{ 419,475,2,3 },{ 421,475,1,2 },{ 428,475,1,1 },{ 429,475,3,3 },{ 441,475,1,2 },{ 442,475,2,3 },{ 444,475,1,2 },{ 452,475,4,3 },
            { 465,475,1,2 },{ 466,475,3,3 },{ 469,475,1,1 },{ 479,475,1,2 },{ 480,475,5,3 },{ 492,475,7,3 },{ 499,475,1,1 },{ 70,476,3,1 },{ 73,476,7,3 },{ 80,476,4,1 },
            { 99,476,1,2 },{ 100,476,4,3 },{ 104,476,1,2 },{ 109,476,1,2 },{ 110,476,5,3 },{ 115,476,1,1 },{ 318,476,1,1 },{ 319,476,3,3 },{ 322,476,1,2 },{ 345,476,1,1 },
            { 346,476,3,3 },{ 349,476,1,1 },{ 356,476,1,2 },{ 357,476,4,3 },{ 369,476,1,2 },{ 370,476,2,3 },{ 372,476,1,2 },{ 382,476,1,2 },{ 383,476,2,3 },{ 385,476,1,2 },
            { 406,476,2,3 },{ 408,476,1,2 },{ 418,476,3,3 },{ 421,476,1,1 },{ 428,476,1,2 },{ 429,476,3,3 },{ 441,476,3,3 },{ 444,476,1,2 },{ 452,476,1,2 },{ 453,476,3,3 },
            { 456,476,1,1 },{ 464,476,1,1 },{ 465,476,3,3 },{ 468,476,1,1 },{ 479,476,1,2 },{ 480,476,4,3 },{ 484,476,1,2 },{ 492,476,1,2 },{ 493,476,5,3 },{ 498,476,1,2 },
            { 69,477,1,2 },{ 70,477,14,3 },{ 100,477,1,2 },{ 101,477,5,3 },{ 106,477,2,2 },{ 108,477,6,3 },{ 114,477,1,1 },{ 318,477,1,2 },{ 319,477,3,3 },{ 322,477,1,1 },
            { 345,477,1,1 },{ 346,477,4,3 },{ 350,477,1,1 },{ 354,477,1,1 },{ 355,477,1,3 },{ 356,477,2,2 },{ 358,477,3,3 },{ 369,477,3,3 },{ 372,477,1,2 },{ 382,477,3,3 },
            { 385,477,1,2 },{ 405,477,1,1 },{ 406,477,3,3 },{ 409,477,1,1 },{ 417,477,3,3 },{ 420,477,1,2 },{ 428,477,1,2 },{ 429,477,2,3 },{ 431,477,1,2 },{ 441,477,3,3 },
            { 444,477,1,1 },{ 453,477,4,3 },{ 463,477,1,1 },{ 464,477,3,3 },{ 467,477,1,1 },{ 479,477,1,1 },{ 480,477,4,3 },{ 492,477,1,2 },{ 493,477,5,3 },{ 69,478,1,2 },
            { 70,478,14,3 },{ 101,478,1,1 },{ 102,478,1,2 },{ 103,478,8,3 },{ 111,478,1,2 },{ 112,478,1,1 },{ 314,478,1,1 },{ 315,478,11,3 },{ 326,478,1,2 },{ 346,478,9,3 },
            { 355,478,1,2 },{ 357,478,1,2 },{ 358,478,6,3 },{ 369,478,6,3 },{ 375,478,1,2 },{ 382,478,6,3 },{ 388,478,1,2 },{ 405,478,1,1 },{ 406,478,4,3 },{ 410,478,1,2 },
            { 411,478,4,1 },{ 415,478,1,2 },{ 416,478,3,3 },{ 419,478,1,2 },{ 428,478,3,3 },{ 431,478,1,2 },{ 440,478,1,1 },{ 441,478,6,3 },{ 447,478,1,1 },{ 454,478,4,3 },
            { 458,478,1,2 },{ 459,478,2,1 },{ 461,478,1,2 },{ 462,478,4,3 },{ 466,478,1,1 },{ 479,478,1,1 },{ 480,478,3,3 },{ 483,478,1,2 },{ 492,478,1,1 },{ 493,478,4,3 },
            { 104,479,2,1 },{ 106,479,1,2 },{ 107,479,3,1 },{ 314,479,1,2 },{ 315,479,11,3 },{ 326,479,1,2 },{ 347,479,1,2 },{ 348,479,6,3 },{ 354,479,1,1 },{ 357,479,7,3 },
            { 368,479,1,1 },{ 369,479,6,3 },{ 375,479,1,2 },{ 381,479,1,1 },{ 382,479,6,3 },{ 388,479,1,2 },{ 406,479,1,1 },{ 407,479,1,2 },{ 408,479,9,3 },{ 417,479,1,2 },
            { 418,479,1,1 },{ 428,479,3,3 },{ 431,479,1,1 },{ 440,479,1,2 },{ 441,479,6,3 },{ 455,479,1,2 },{ 456,479,8,3 },{ 464,479,1,1 },{ 480,479,3,3 },{ 492,479,1,1 },
            { 493,479,3,3 },{ 496,479,1,1 },{ 348,480,2,1 },{ 350,480,1,2 },{ 351,480,2,1 },{ 409,480,3,1 },{ 412,480,2,2 },{ 414,480,2,1 },{ 457,480,2,1 },{ 459,480,1,2 },
            { 460,480,3,1 },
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
        GLint prog, vao, vbo, sr, dr, sa, da, er, ea; GLboolean write;
        glGetIntegerv(GL_CURRENT_PROGRAM, &prog);glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &vbo);
        glGetIntegerv(GL_BLEND_SRC_RGB, &sr);glGetIntegerv(GL_BLEND_DST_RGB, &dr);glGetIntegerv(GL_BLEND_SRC_ALPHA, &sa);glGetIntegerv(GL_BLEND_DST_ALPHA, &da);glGetIntegerv(GL_BLEND_EQUATION_RGB, &er);glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &ea);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &write);GLboolean depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND), cull = glIsEnabled(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);glDisable(GL_CULL_FACE);glDisable(GL_BLEND);
        glUseProgram(decorProgram);glBindVertexArray(decorVAO);glBindBuffer(GL_ARRAY_BUFFER, decorVBO);
        glUniformMatrix4fv(glGetUniformLocation(decorProgram, "view"), 1, GL_FALSE, glm::value_ptr(*ctx.view));glUniformMatrix4fv(glGetUniformLocation(decorProgram, "projection"), 1, GL_FALSE, glm::value_ptr(*ctx.projection));glUniform1i(glGetUniformLocation(decorProgram, "sprite"), 0);
        glBufferData(GL_ARRAY_BUFFER, mesh.size() * sizeof(Vertex), mesh.data(), GL_DYNAMIC_DRAW);glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(mesh.size()));
        glDepthMask(write);if (!depth)glDisable(GL_DEPTH_TEST);if (cull)glEnable(GL_CULL_FACE);if (blend)glEnable(GL_BLEND);
        glBlendFuncSeparate(sr, dr, sa, da);glBlendEquationSeparate(er, ea);glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER, vbo);glUseProgram(prog);
    }


    // Exterior snowman jump: independent of snowfall and Harim's interior jump.
    float exteriorJumpHeight = 0.f;
    float exteriorJumpVelocity = 0.f;
    bool exteriorSpaceWasDown = false;
    bool exteriorJumpRequested = false;
    constexpr float ExteriorJumpSpeed = 2.50f; // visible exterior hop
    constexpr float ExteriorJumpGravity = 5.00f;

    void updateExteriorJump(SceneState& state, float dt) {
        GLFWwindow* window = glfwGetCurrentContext();
        const bool down = window && glfwGetWindowAttrib(window, GLFW_FOCUSED)
            && glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS;
        const bool pressed = down && !exteriorSpaceWasDown;
        exteriorSpaceWasDown = down;
        if (state.firstPerson) {
            exteriorJumpHeight = exteriorJumpVelocity = 0.f;
            exteriorJumpRequested = false;
            return; // Harim owns the first-person jump.
        }
        if ((pressed || exteriorJumpRequested) && exteriorJumpHeight <= 0.f && exteriorJumpVelocity == 0.f) {
            exteriorJumpVelocity = ExteriorJumpSpeed;
            titleTimer = 1.f;
            std::cout << "[Wonwoo] Exterior snowman jump started\n";
        }
        exteriorJumpRequested = false;
        if (exteriorJumpVelocity != 0.f || exteriorJumpHeight > 0.f) {
            exteriorJumpHeight += exteriorJumpVelocity * dt - .5f * ExteriorJumpGravity * dt * dt;
            exteriorJumpVelocity -= ExteriorJumpGravity * dt;
            if (exteriorJumpHeight <= 0.f) {
                exteriorJumpHeight = exteriorJumpVelocity = 0.f;
            }
        }
        // Harim::update runs first; main.cpp draws every exterior snowman part
        // relative to snowmanPosition, so all parts receive the same Y offset.
        state.snowmanPosition.y = exteriorJumpHeight;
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
        std::cout << "[Wonwoo Snow V51] 2000 flakes / accumulation ON / F6 preview\n";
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
        updateExteriorJump(state, dt);
        nightBlend = glm::clamp(nightBlend + (state.night ? 1.f : -1.f) * deltaTime * .25f, 0.f, 1.f);
        updateShakeInput(deltaTime, dt, !state.firstPerson);
        updateVillageSnow(state, dt);
        liftGroundSnow(dt);
        updateShed(dt);
        updateFrost(state, dt);
        if (state.snowEnabled && accumulation && snowfallAge > SnowStartDelay && !rightWasDown)
            growVisibleSnow(dt * glm::smoothstep(SnowStartDelay, 7.f, snowfallAge));
        meltSnow(state, dt);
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
        // Harim handles Space in first person. Here it starts only the exterior jump.
        if (key == GLFW_KEY_SPACE) {
            if (action == GLFW_PRESS && !state.firstPerson && exteriorJumpHeight <= 0.f && exteriorJumpVelocity == 0.f)
                exteriorJumpRequested = true;
            return;
        }
        if (key == GLFW_KEY_V && action == GLFW_PRESS) {
            exteriorJumpHeight = exteriorJumpVelocity = 0.f;
            exteriorJumpRequested = false;
            if (!state.firstPerson) state.snowmanPosition.y = 0.f;
        }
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
        exteriorJumpHeight = exteriorJumpVelocity = 0.f;
        exteriorJumpRequested = false;
        exteriorSpaceWasDown = false;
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
