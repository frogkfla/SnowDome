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
        particle.settled = false;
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
            add({ std::sin(a) * r,.96f,Village::PlazaCenterZ + std::cos(a) * r }, { 0,-1,0 }, 3.35f, 0.f, { 1.f,.76f,.40f }, 6.0f);
        }
        for(float side : {-1.25f,1.25f}) {
            const float a=Village::StationYaw,r=8.5f;
            add({std::sin(a)*r+std::cos(a)*side,.96f,Village::PlazaCenterZ+std::cos(a)*r-std::sin(a)*side},
                {0,-1,0},3.35f,0.f,{1.f,.76f,.40f},6.f);
        }
        add({ 0,state.firstPerson ? 6.55f : 6.55f*1.35f,Village::PlazaCenterZ }, { 0,-1,0 }, 3.8f, -1.f, { 1.f,.80f,.34f }, 2.2f);
        // Each cabin has two windows; keep these after the existing lights.
        for (int i = 0;i < 6;++i) {
            float a = 6.2831853f * i / 6.f;
            glm::vec3 inward(-std::sin(a), 0, -std::cos(a)), right(-std::cos(a), 0, std::sin(a));
            glm::vec3 center(std::sin(a) * Village::HomeRadius, 1.33f, Village::PlazaCenterZ + std::cos(a) * Village::HomeRadius);
            for (float side : {-.6222f, .6222f})
                add(center + inward * .91f + right * side, inward + glm::vec3(0, -.28f, 0), 3.5f, 0.f, { 1.f,.76f,.43f }, 3.23f);
        }
        const glm::vec3 bulbs[]={{1.f,.74f,.29f},{.95f,.23f,.19f},{.92f,.84f,.56f},{.28f,.65f,.38f}};
        for(int side=0;side<6;++side){
            const float a=6.2831853f*side/6.f,b=6.2831853f*(side+1)/6.f;
            const glm::vec2 start(std::sin(a)*8.05f,Village::PlazaCenterZ+std::cos(a)*8.05f);
            const glm::vec2 end(std::sin(b)*8.05f,Village::PlazaCenterZ+std::cos(b)*8.05f);
            // Representative colored lights illuminate each string; all bulbs still glow.
            for(int i=0;i<=12;i+=4){
                const float t=float(i)/12.f; const glm::vec2 p=glm::mix(start,end,t);
                add({p.x,2.65f-.38f*std::sin(3.1415926f*t),p.y},{0,-1,0},2.3f,-1.f,bulbs[(i+side)%4],1.35f);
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
    struct SnowSurface { glm::vec3 center, scale; float yaw; bool cone; int group; };
    std::vector<SnowSurface> villageSurfaces;
    std::vector<float> surfaceSnow;
    void refreshVillageSurfaces(float time, bool firstPerson) {
        villageSurfaces.clear();
        auto add = [](glm::vec3 p, glm::vec3 size, float yaw, bool cone, int group) {
            villageSurfaces.push_back({ villageToSnow(p),size * VillageScale,yaw,cone,group });
            };
        for (int i = 0;i < 6;++i) {
            float a = 6.2831853f * i / 6.f;
            float x = std::sin(a) * Village::HomeRadius, z = Village::PlazaCenterZ + std::cos(a) * Village::HomeRadius;
            add({ x,1.48f*1.9f,z }, { 2.10f*1.22f,.72f*1.9f,1.79f*1.22f }, a + 3.1415926f, false, 0);
        }
        for (int i = 0;i < 7;++i) {
            float t = i / 6.f;
            add({ 0,.85f + t * 4.9f,Village::PlazaCenterZ }, { 2.35f - t * 1.72f,1.55f - t * .48f,2.35f - t * 1.72f }, 0, true, 1);
        }
        for (int i = 0;i < 8;++i) {
            float a = 6.2831853f * i / 8.f, x = std::sin(a) * Village::OuterTreeRadius, z = Village::PlazaCenterZ + std::cos(a) * Village::OuterTreeRadius;
            const float k = .62f;
            add({ x,1.f * k,z }, { .85f * k,1.5f * k,.85f * k }, 0, true, 1);
            add({ x,1.65f * k,z }, { .62f * k,1.25f * k,.62f * k }, 0, true, 1);
            add({ x,2.12f * k,z }, { .40f * k,.95f * k,.40f * k }, 0, true, 1);
        }
        add({ Village::StationX-.02f*std::sin(Village::StationYaw),1.91f,
              Village::StationZ-.02f*std::cos(Village::StationYaw) },
            { 2.25f,.05f,1.02f }, Village::StationYaw, false, 2);
        for (int i = 0;i < Village::TrainCarCount;++i) {
            float a = time * Village::TrainAngularSpeed - i * Village::TrainCarSpacing;
            float x = std::sin(a) * Village::TrainRadius, z = Village::PlazaCenterZ + std::cos(a) * Village::TrainRadius;
            if (i == 0) add({ x - .43f * std::cos(a),1.18f,z + .43f * std::sin(a) }, { .62f,.10f,.90f }, a, false, 2);
            else add({ x,Village::TrainRoofHeight,z }, { 1.40f,.025f,.96f }, a, false, 2);
        }
        // Smaller horizontal surfaces use the same positions as the visible village.
        for(int i=0;i<6;++i){
            const float a=6.2831853f*i/6.f,yaw=a+3.1415926f,c=std::cos(yaw),s=std::sin(yaw);
            const glm::vec3 home(std::sin(a)*Village::HomeRadius,0,Village::PlazaCenterZ+std::cos(a)*Village::HomeRadius);
            auto homePart=[&](glm::vec3 p,glm::vec3 size,int group){
                add(home+glm::vec3(c*p.x+s*p.z,p.y,-s*p.x+c*p.z),size,yaw,false,group);
            };
            homePart({-.58f*1.22f,1.91f*1.9f,-.32f*1.22f},{.31f*1.22f,.08f*1.9f,.31f*1.22f},2);
            homePart({0,.95f*1.9f,.84f*1.22f},{.74f*1.22f,.28f*1.9f,.46f*1.22f},3);
            const float giftRadius=firstPerson?Village::InnerGiftRadius:Village::ExteriorGiftRadius;
            add({std::sin(a)*giftRadius,.375f,Village::PlazaCenterZ+std::cos(a)*giftRadius},{.46f,.035f,.46f},0,false,2);
            if(i!=0){
                const float b=6.2831853f*(i+.5f)/6.f,byaw=b+3.1415926f;
                const glm::vec3 bench(std::sin(b)*Village::BenchRadius,0,Village::PlazaCenterZ+std::cos(b)*Village::BenchRadius);
                for(float z:{-.14f,0.f,.14f}) add(bench+glm::vec3(std::sin(byaw)*z,.23f,std::cos(byaw)*z),{1.18f,.08f,.12f},byaw,false,2);
                add({std::sin(b)*Village::PlazaLampRadius,1.15f,Village::PlazaCenterZ+std::cos(b)*Village::PlazaLampRadius},{.23f,.15f,.23f},0,true,2);
            }
        }
        for(int i=0;i<8;++i){
            const float a=6.2831853f*i/8.f;
            add({std::sin(a)*Village::OuterLampRadius,1.15f,Village::PlazaCenterZ+std::cos(a)*Village::OuterLampRadius},{.23f,.15f,.23f},0,true,2);
        }
        for(float side:{-1.25f,1.25f}){
            const float a=Village::StationYaw,r=8.5f;
            add({std::sin(a)*r+std::cos(a)*side,1.15f,Village::PlazaCenterZ+std::cos(a)*r-std::sin(a)*side},{.23f,.15f,.23f},0,true,2);
        }
        if (surfaceSnow.size() != villageSurfaces.size()) surfaceSnow.assign(villageSurfaces.size(), 0.f);
    }
    glm::vec2 surfaceLocal(const SnowSurface& o, float x, float z) {
        float dx = x - o.center.x, dz = z - o.center.z, c = std::cos(o.yaw), q = std::sin(o.yaw);
        return { c * dx - q * dz,q * dx + c * dz };
    }
    float surfaceY(const SnowSurface& o, float x, float z) {
        glm::vec2 p = surfaceLocal(o, x, z);
        if (o.group == 0 || o.group == 3) {
            if (std::abs(p.x)>o.scale.x*.5f || std::abs(p.y)>o.scale.z*.5f) return -100.f;
            return o.center.y+o.scale.y*(.5f-2.f*std::abs(p.x)/o.scale.x);
        }
        if (o.cone) { float r = glm::length(glm::vec2(p.x / o.scale.x, p.y / o.scale.z));if (r > 1.f)return -100.f;return o.center.y + o.scale.y * (.5f - r); }
        if (std::abs(p.x) > o.scale.x * .5f || std::abs(p.y) > o.scale.z * .5f)return -100.f;
        return o.center.y + o.scale.y * .5f;
    }
    bool objectLanding(glm::vec3 before, glm::vec3 after, bool accumulate) {
        if (after.y >= before.y)return false;
        int best = -1;float top = -100.f;
        for (std::size_t i = 0;i < villageSurfaces.size();++i) {
            float y = surfaceY(villageSurfaces[i], after.x, after.z);
            if (y > -99.f && y > top && before.y >= y && after.y <= y) { top = y;best = int(i); }
        }
        if (best < 0)return false;
        if (accumulate)surfaceSnow[best] = glm::min(1.f, surfaceSnow[best] + .008f * DepositScale);
        return true;
    }
    bool groundBlocked(float x, float z) {
        for (int i = 0;i < 6;++i) {
            float a = 6.2831853f * i / 6.f;glm::vec3 c = villageToSnow({ std::sin(a) * Village::HomeRadius,0,Village::PlazaCenterZ + std::cos(a) * Village::HomeRadius });
            float dx = x - c.x, dz = z - c.z, cs = std::cos(a), sn = std::sin(a);
            if (std::abs(cs * dx - sn * dz) < .88f * VillageScale && std::abs(sn * dx + cs * dz) < .74f * VillageScale)return true;
        }
        // Keep rail tracks visible and avoid burying the station platform.
        if (std::abs(std::sqrt(x * x + z * z) - Village::TrainRadius * VillageScale) < .44f * VillageScale)return true;
        glm::vec3 st = villageToSnow({ Village::StationX,0,Village::StationZ });
        return std::abs(x - st.x) < 1.25f * VillageScale && std::abs(z - st.z) < .37f * VillageScale;
    }
    void updateVillageSnow(const SceneState& state, float dt) {
        refreshVillageSurfaces(state.timeSeconds, state.firstPerson);
        float roof = 0.f, tree = 0.f;int nr = 0, nt = 0;
        for (std::size_t i = 0;i < surfaceSnow.size();++i) {
            auto& h = surfaceSnow[i];
            if (accumulation && state.snowEnabled)h += dt * (villageSurfaces[i].group == 1 ? .024f : .022f);
            h -= dt * (.0005f + .003f * (1.f - nightBlend)) * (state.snowEnabled ? .2f : 1.f);
            if (shakeStrength > .35f && rightWasDown) {
                float removed = glm::min(h, dt * .10f * shakeStrength);h -= removed;
                if (removed > 0.f && shed.size() < ShedMax && randomFloat(0.f, 1.f) < dt * 3.f) { const auto& o = villageSurfaces[i];float a = randomFloat(0.f, 6.2831853f), r = .65f;glm::vec3 p = o.center + glm::vec3(std::cos(a) * o.scale.x * r, 0, std::sin(a) * o.scale.z * r);p.y = surfaceY(o, p.x, p.z) + .025f;if (p.y > 0.f)shed.push_back({ p,glm::vec3(std::cos(a) * .35f,.07f,std::sin(a) * .35f),1.4f }); }
            }
            h = glm::clamp(h, 0.f, 1.f);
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
            std::string title = "SnowDome | SNOW V37 | N: ";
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
        if (groundBlocked(x, z)) return;
        int ix = gridIndex(x), iz = gridIndex(z);
        for (int j = -5;j <= 5;++j) for (int i = -5;i <= 5;++i) {
            int a = ix + i, b = iz + j;
            if (a < 0 || a >= Grid || b < 0 || b >= Grid) continue;
            float wx = a * Cell - FloorHalf, wz = b * Cell - FloorHalf;
            if (wx * wx + wz * wz > FloorHalf * FloorHalf) continue;
            if (groundBlocked(wx, wz)) continue;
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
        // Fine detached flakes are emitted by updateVillageSnow at the actual objects.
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


    // Filter only the legacy opaque locomotive puffs in the shared program.
    // No on-disk shared file is modified. The separate steam renderer remains intact.
    void suppressLegacyTrainPuffs(GLuint program) {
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
        modified.insert(mainPos, "uniform int vLightCount; uniform vec4 vLightPos[128],vLightDir[128],vLightColor[128]; uniform float villageNight; uniform float stringBulbEmission;\n");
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
            localLight+=vLightColor[i].rgb*vLightColor[i].w*cone*fall*facing*mix(.20,1.0,villageNight);
        }
        c+=uColor*localLight;
        c=c/(1.0+.35*max(max(c.r,c.g),c.b));
    }
    if(stringBulbEmission > .5){
        vec3 glowColor=mix(uColor,vec3(1.0),.28);
        FragColor=vec4(glowColor,uAlpha);
        return;
    }
    bool litLantern = distance(uColor,vec3(1.0,.78,.38)) < .002 &&
        (distance(puffScale,vec3(.22,.26,.22)) < .003 || distance(puffScale,vec3(.066,.078,.066)) < .001);
    bool litWindow = distance(uColor,vec3(1.0,.72,.30)) < .002 &&
        (distance(puffScale,vec3(.32,.30,.05)) < .003 || distance(puffScale,vec3(.096,.090,.015)) < .001);
    if(litLantern || litWindow){
        float edge = min(min(vUV.x,1.0-vUV.x),min(vUV.y,1.0-vUV.y));
        float centerGlow = smoothstep(0.0,.25,edge);
        vec3 emission = mix(vec3(1.0,.65,.22),vec3(1.0,.97,.78),.55+.45*centerGlow);
        FragColor = vec4(litLantern ? mix(emission,vec3(1.0,1.0,.90),.30) : emission*.90, uAlpha);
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
    vec3 winterSky=vec3(.72,.70,.74);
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
        const glm::vec3 daySky(.72f, .70f, .74f);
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
        glUniform3f(glGetUniformLocation(glassProgram,"domeCenter"),0.f,0.f,state.firstPerson?Village::PlazaCenterZ:0.f);
        glUniform1f(glGetUniformLocation(glassProgram,"domeRadius"),state.firstPerson?5.f/Village::ExteriorScale:5.f);
        glUniform1i(glGetUniformLocation(glassProgram,"insideDome"),state.firstPerson?1:0);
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
uniform int vLightCount; uniform vec4 vLightPos[128],vLightDir[128],vLightColor[128];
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
 if(kind==2 && trailAmount>0.0){
  float compacted=clamp(trailAmount,0.0,1.0);
  base=mix(base,base*vec3(.57,.68,.76),compacted*.72);
 }
 // Fine procedural micro-normal detail, scaled by the actual snow cover.
 vec3 grainP=world*59.0;
 vec3 micro=vec3(sin(grainP.x+sin(grainP.z)),cos(grainP.y+grainP.x*.7),sin(grainP.z+cos(grainP.x)));
 normal=normalize(normal+micro*.065*snowMask);
 base*=1.0-.035*snowMask*(.5+.5*sin(grainP.x)*cos(grainP.z));
 vec3 light=mix(vec3(.40,.43,.46),vec3(.23,.27,.34),night);
 light+=(mix(vec3(.85,.81,.72),vec3(.18,.21,.28),night))*max(dot(normal,normalize(mix(vec3(.4,1,.3),vec3(-.65,1,.45),night))),0.0);
 for(int i=0;i<vLightCount;++i){
  vec3 d=vLightPos[i].xyz-world;float r=length(d),range=vLightPos[i].w;if(r>=range) continue;vec3 L=d/max(r,.001);
  float cone=vLightDir[i].w<0.0?1.0:smoothstep(vLightDir[i].w,min(.99,vLightDir[i].w+.18),dot(-L,vLightDir[i].xyz));
  float q=r/max(range,.001);float fall=pow(max(0.0,1.0-q),2.0)/(1.0+12.0*q*q);float facing=max(dot(normal,L),0.0);
  light+=vLightColor[i].rgb*vLightColor[i].w*cone*fall*facing*mix(.20,1.0,night);
 }
 vec3 cell=floor(world*48.0);
 float seed=fract(sin(dot(cell,vec3(12.9898,78.233,37.719)))*43758.5453);
 vec3 V=normalize(eye-world), H=normalize(V+normalize(mix(vec3(.4,1,.3),vec3(-.65,1,.45),night)));
 vec3 crystal=normalize(normal+.45*vec3(sin(seed*91.0),cos(seed*57.0),sin(seed*123.0)));
 float glint=step(.965,seed)*pow(max(dot(crystal,H),0.0),48.0)*snowMask;
 vec3 lit=base*light+vec3(.85,.93,1.0)*glint*mix(.65,.25,night);
 color=vec4(lit/(1.0+.35*max(max(lit.r,lit.g),lit.b)),1);

 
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
void main(){vec4 q=view*vec4(p,1);gl_Position=projection*q;gl_PointSize=clamp(data.x*55.2/max(1.2,-q.z),2.5,13.2);angle=data.y;opacity=.84;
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
            const glm::vec2 canonical = state.firstPerson ? glm::vec2(point.x, point.y - Village::PlazaCenterZ) * VillageScale : point;
            const float accumulated = glm::length(canonical) <= FloorHalf && !groundBlocked(canonical.x, canonical.y)
                ? groundHeight(canonical.x, canonical.y) * (state.firstPerson ? 1.f / VillageScale : 1.f) : 0.f;
            heights[z * side + x] = Harim::snowIndentation(point, snowDepth) - accumulated;
            trailGrid[z * side + x] = Harim::snowTrailAmount(point);
        }
        std::vector<float> trailVertices(groundVertices.size());
        auto sampleGrid=[&](const std::vector<float>& values,glm::vec2 uv){
            const float fx=glm::clamp(uv.x*GroundGrid,0.f,float(GroundGrid));
            const float fz=glm::clamp(uv.y*GroundGrid,0.f,float(GroundGrid));
            const int x0=static_cast<int>(fx),z0=static_cast<int>(fz);
            const int x1=glm::min(x0+1,GroundGrid),z1=glm::min(z0+1,GroundGrid);
            const float tx=fx-x0,tz=fz-z0;
            return glm::mix(glm::mix(values[z0*side+x0],values[z0*side+x1],tx),
                            glm::mix(values[z1*side+x0],values[z1*side+x1],tx),tz);
        };
        for (auto& vertex : groundVertices) {
            const int x = glm::clamp(int(vertex.uv.x * GroundGrid + .5f), 0, GroundGrid);
            const int z = glm::clamp(int(vertex.uv.y * GroundGrid + .5f), 0, GroundGrid);
            const int xl = glm::max(0, x - 1), xr = glm::min(GroundGrid, x + 1);
            const int zl = glm::max(0, z - 1), zr = glm::min(GroundGrid, z + 1);
            const float dx = (heights[z * side + xr] - heights[z * side + xl]) / ((xr - xl) * cell);
            const float dz = (heights[zr * side + x] - heights[zl * side + x]) / ((zr - zl) * cell);
            vertex.position.y = -sampleGrid(heights,vertex.uv);
            vertex.normal = glm::normalize(glm::vec3(dx, 1.0f, dz));
        }
        for (size_t i = 0; i < groundVertices.size(); ++i) {
            const int x = glm::clamp(int(groundVertices[i].uv.x * GroundGrid + .5f), 0, GroundGrid);
            const int z = glm::clamp(int(groundVertices[i].uv.y * GroundGrid + .5f), 0, GroundGrid);
            trailVertices[i] = sampleGrid(trailGrid,groundVertices[i].uv);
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
        std::vector<Vertex> solid, translucent, sky, smoke, glow;
        auto add = [](std::vector<Vertex>& out, glm::vec3 p, glm::vec3 c, float a, float size = 1.f) {out.push_back(Vertex{ p,c,glm::vec2(size,a) });};
        // Snow caps follow the actual cone/box meshes in current main.cpp.
        const float worldScale = state.firstPerson ? 1.f / VillageScale : 1.f;
        auto emit = [&](glm::vec3 p, glm::vec3 c) {add(solid, snowToViewWorld(p, state.firstPerson), c, 1.f);};
        for (std::size_t i = 0;i < villageSurfaces.size();++i) {
            const auto& o = villageSurfaces[i];float h = surfaceSnow[i];if (h < .005f)continue;
            const glm::vec3 white = glm::mix(glm::vec3(.96f, .98f, 1.f), glm::vec3(.49f, .59f, .72f), nightBlend);
            auto world = [&](glm::vec3 p) {float c = std::cos(o.yaw), q = std::sin(o.yaw);return o.center + glm::vec3(c * p.x + q * p.z, p.y, -q * p.x + c * p.z);};
            if (o.group == 0 || o.group == 3) {
                const float width=o.scale.x*.5f*glm::clamp(h,0.f,1.f);
                const float length=o.scale.z*.5f;
                const float top=o.scale.y*.5f+.003f;
                const float edge=top-o.scale.y*width/(o.scale.x*.5f);
                for(float side:{-1.f,1.f}) {
                    glm::vec3 a=world({0,top,-length}), b=world({0,top,length});
                    glm::vec3 c=world({side*width,edge,length}), d=world({side*width,edge,-length});
                    for(auto p:{a,b,c,a,c,d,c,b,a,d,c,a}) emit(p,white);
                }
            }
            else if (o.cone) {
                constexpr int segments = 40;constexpr int rings = 6;
                auto point = [&](int j, int k) {float a = 6.2831853f * j / segments;
                float cover = glm::clamp(h * (o.group == 1 ? .78f : .98f) + h * .11f * std::sin(a * 5.f + float(i)) + h * .05f * std::cos(a * 9.f), .008f, .99f);
                float r = cover * k / rings;float thickness = .003f + .038f * h * (1.f - r);
                return world({ std::cos(a) * o.scale.x * r,o.scale.y * (.5f - r) + thickness,std::sin(a) * o.scale.z * r });};
                for (int j = 0;j < segments;++j)for (int k = 0;k < rings;++k) {
                    auto a = point(j, k), b = point(j + 1, k), c = point(j + 1, k + 1), d = point(j, k + 1);
                    glm::vec3 col = white * (.92f + .08f * std::sin(j * .157f + 1.f));for (auto p : { a,b,c,a,c,d })emit(p, col);
                }
            }
            else {
                const float x = o.scale.x * .5f * std::sqrt(h), z = o.scale.z * .5f * std::sqrt(h), y = o.scale.y * .5f + .003f + .025f * h;
                glm::vec3 a = world({ -x,y,-z }), b = world({ -x,y,z }), c = world({ x,y,z }), d = world({ x,y,-z });for (auto p : { a,b,c,a,c,d })emit(p, white);
            }
        }
        // Small icicles follow the six actual cabin eaves instead of the old single house.
        for (std::size_t i = 0;i < villageSurfaces.size();++i) {
            const auto& o = villageSurfaces[i];if (o.group != 0 || surfaceSnow[i] < .55f)continue;
            for (int j = 0;j < 9;++j) {
                float c = std::cos(o.yaw), q = std::sin(o.yaw);
                float x = (j%2?-.49f:.49f)*o.scale.x, z = (float(j/2)/4.f-.5f)*o.scale.z;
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
        const glm::vec3 topper(0.f, state.firstPerson ? 6.55f : 6.55f*1.35f, Village::PlazaCenterZ);
        const float topperRadius=state.firstPerson ? .43f : .43f*1.2f;
        starMesh(topper, topperRadius, 0.f);starMesh(topper, topperRadius, 1.5707963f);
        // Emissive fixtures and door panels, at the current village positions.
        auto fixture = [&](glm::vec3 p, glm::vec3 color, float alpha, float size) {add(glow, snowToViewWorld(villageToSnow(p), state.firstPerson), color, alpha, size * VillageScale * worldScale);};
        if (state.houseLight) {
            float strength = glm::mix(.35f, 1.f, nightBlend);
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
                for (float side : {-.6222f, .6222f}) fixture(center + inward * .91f + right * side, { 1.f,.73f,.36f }, .22f * strength, 105.f);
            }
            const glm::vec3 stringColors[]={{1.f,.74f,.29f},{.95f,.23f,.19f},{.92f,.84f,.56f},{.28f,.65f,.38f}};
            for(int side=0;side<6;++side){
                const float a=6.2831853f*side/6.f,b=6.2831853f*(side+1)/6.f;
                const glm::vec2 start(std::sin(a)*8.05f,Village::PlazaCenterZ+std::cos(a)*8.05f);
                const glm::vec2 end(std::sin(b)*8.05f,Village::PlazaCenterZ+std::cos(b)*8.05f);
                for(int i=0;i<=12;++i){float t=float(i)/12.f;glm::vec2 p=glm::mix(start,end,t);
                    fixture({p.x,2.65f-.38f*std::sin(3.1415926f*t),p.y},stringColors[(i+side)%4],.48f*strength,65.f);}
            }
            for (int i = 0;i < 36;++i) {
                const float t=float(i)/35.f,a=t*12.f*3.1415926f,y=.38f+t*5.70f;
                float r=0.f;
                for(int layer=0;layer<7;++layer){
                    const float k=float(layer)/6.f,cy=.85f+k*4.9f,h=1.55f-k*.48f,base=cy-h*.5f,tip=cy+h*.5f;
                    if(y>=base && y<=tip) r=glm::max(r,(2.35f-k*1.72f)*(tip-y)/h);
                }
                r=glm::max(.02f,r*.988f)+.025f;
                glm::vec3 color=i%3==0?glm::vec3(1.f,.82f,.38f):i%3==1?glm::vec3(.35f,.78f,1.f):glm::vec3(1.f,.42f,.28f);
                const float horizontal=state.firstPerson?1.f:1.20f,vertical=state.firstPerson?1.f:1.35f;
                fixture({std::cos(a)*r*horizontal,y*vertical,Village::PlazaCenterZ+std::sin(a)*r*horizontal},color,
                        strength*(.53f+.12f*std::sin(state.timeSeconds*1.2f+i)),82.f);
            }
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
            const float chimneyX=-.58f*1.22f, chimneyZ=-.32f*1.22f;
            const glm::vec3 stack(std::sin(a) * Village::HomeRadius + c * chimneyX + sn * chimneyZ,
                1.95f*1.9f, Village::PlazaCenterZ + std::cos(a) * Village::HomeRadius - sn * chimneyX + c * chimneyZ);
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
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);draw(glow, GL_POINTS, 1);
        glDepthMask(write);glBlendFuncSeparate(sr, dr, sa, da);glBlendEquationSeparate(er, ea);if (!blend)glDisable(GL_BLEND);if (cull)glEnable(GL_CULL_FACE);if (!point)glDisable(GL_PROGRAM_POINT_SIZE);glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER, vbo);glUseProgram(prog);
    }

    void resetParticles() {
        snowWasEnabled = false;
        resetShake();
        randomEngine.seed(SnowSeed);
        particles.resize(SnowCount);
        snowVertices.resize(SnowCount);
        shed.clear();shedBudget = 0.f;
        snowWakeBudget = snowTurbulence = snowSwirl = snowUpdraft = 0.0f;
        for (auto& p : particles) {
            p = initialParticle();
            p.position.y = glm::max(GroundY, FloorY + groundHeight(p.position.x, p.position.z) + .02f);
            p.settled = true;
        }
    }
}

namespace Wonwoo {
    float snowSurfaceDepth() { return snowDepth; }

    void initialize(SceneState& state) {
        updateWindowTitle(state, accumulation, 1.f);
        std::cout << "[Wonwoo Snow V27] 2000 flakes / accumulation ON / F6 preview\n";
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
        nightBlend = glm::clamp(nightBlend + (state.night ? 1.f : -1.f) * deltaTime * .25f, 0.f, 1.f);
        updateShakeInput(deltaTime, dt, !state.firstPerson);
        updateVillageSnow(state, dt);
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
            const float erode = (snowTurbulence - .35f) * 1.54f;
            for (auto& row : heights) for (auto& h : row) h = glm::max(0.0f, h - dt * .16f * erode);

        }
        snowDepth = 0.0f;
        for (const auto& row : heights) for (float h : row) snowDepth = glm::max(snowDepth, h);
        const float t = state.timeSeconds;
        for (auto& p : particles) {
            const float floorY = glm::max(GroundY, FloorY + groundHeight(p.position.x, p.position.z) + .02f);
            if (p.settled) {
                p.position.y = floorY;
                if (snowTurbulence > p.liftThreshold && randomFloat(0.0f, 1.0f) < glm::min(1.0f, dt * (2.2f + 7.5f * snowTurbulence))) {
                    const float r = glm::length(glm::vec2(p.position.x, p.position.z));
                    const glm::vec2 radial = r > .05f ? glm::vec2(p.position.x, p.position.z) / r : glm::vec2(std::cos(p.phase), std::sin(p.phase));
                    const glm::vec2 tangent(-radial.y, radial.x);
                    p.liftHeight = randomFloat(.24f, .94f);
                    p.drift = glm::vec3(tangent.x * randomFloat(.5f, 2.8f), randomFloat(1.4f, 5.2f) * p.liftHeight, tangent.y * randomFloat(.5f, 2.8f));
                    p.position.y += .05f; p.settled = false;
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
            if (objectLanding(before, p.position, accumulation)) { if (state.snowEnabled)respawn(p);else { p.position.y = glm::max(GroundY, FloorY + groundHeight(p.position.x, p.position.z) + .02f);p.drift = glm::vec3(0.f);p.settled = true; }continue; }
            const float distance = glm::length(p.position), bound = SnowRadius - .02f;
            if (distance > bound) {
                const glm::vec3 normal = p.position / distance;
                p.position = normal * (bound - .03f);
                const float outward = glm::dot(p.drift, normal);
                if (outward > 0.0f) p.drift -= 1.35f * outward * normal;
            }
            const float landedY = glm::max(GroundY, FloorY + groundHeight(p.position.x, p.position.z) + .02f);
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
        if (key == GLFW_KEY_SPACE && action == GLFW_PRESS && !state.firstPerson) {
            snowTurbulence = 1.0f; snowUpdraft = .85f;
            shakeDirection = -shakeDirection;
            snowSwirl = shakeDirection * randomFloat(1.7f, 2.4f);
            for (auto& p : particles) {
                if (p.settled) p.liftThreshold = randomFloat(.08f, .72f);
                else p.drift += glm::vec3(randomFloat(-2.f, 2.f), randomFloat(.6f, 2.6f), randomFloat(-2.f, 2.f));
            }
        }
        if (key == GLFW_KEY_LEFT_BRACKET) state.domeAlpha = glm::max(.05f, state.domeAlpha - .05f);
        if (key == GLFW_KEY_RIGHT_BRACKET) state.domeAlpha = glm::min(.65f, state.domeAlpha + .05f);
        if (key == GLFW_KEY_F6 && action == GLFW_PRESS) {
            previewSnow();
            refreshVillageSurfaces(state.timeSeconds, state.firstPerson);for (auto& h : surfaceSnow)h = .85f;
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
            snowVertices[i] = Vertex{ snowToViewWorld(particles[i].position,state.firstPerson),
                                    glm::vec3(0.0f, 1.0f, 0.0f),
                                    glm::vec2(particles[i].size * 1.6f * (state.firstPerson ? 1.f / VillageScale : 1.f), particles[i].phase + state.timeSeconds * (.4f + glm::length(particles[i].drift))) };
        }

        for (std::size_t i = 0;i < shed.size();++i) snowVertices[activeFlakes + i] = Vertex{ snowToViewWorld(shed[i].p,state.firstPerson),glm::vec3(0,1,0),glm::vec2(shed[i].size * (state.firstPerson ? 1.f / VillageScale : 1.f),float(i) * 2.399963f + state.timeSeconds * .5f) };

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
        suppressLegacyTrainPuffs(context.program);
        if (context.program) {
            GLint previous = 0;glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
            glUseProgram(context.program);
            uploadVillageLights(context.program, state);
            glUniform1f(glGetUniformLocation(context.program, "villageNight"), nightBlend);
            glUseProgram(static_cast<GLuint>(previous));
        }
        renderTransition(state);
        renderContents(context, state);
        renderDecor(context, state);
        renderGlass(context, state);
    }

    void reset(SceneState& state) {
        state.snowEnabled = false;
        snowDepth = 0.0f;
        for (auto& row : heights)for (auto& h : row)h = 0.f;
        roofSnow = 0.f;treeSnow = 0.f;slideTimer = 0.f;iceGrowth = 0.f;liftBudget = 0.f;shed.clear();shedBudget = 0.f;nightBlend = 0.f;snowMeshDirty = true;titleTimer = 1.f;
        frostAmount = 0.f;frostBrushNext = 0;for (auto& b : frostBrush)b = glm::vec4(0.f);
        accumulation = true;
        state.domeAlpha = .22f;
        for (auto& h : surfaceSnow)h = 0.f;
        resetParticles();
        // R  . VAO/VBO   .
        //       GPU 
        //   OpenGL    .
    }

} // namespace Wonwoo
