#pragma once
#include <GL/glm/glm.hpp>
#include <GL/glm/gtc/matrix_transform.hpp>
#include "Mesh.h"

namespace Village {
constexpr float PlazaCenterZ = -2.2f;
constexpr float ExteriorScale = 0.30f;
constexpr float HomeRadius = 9.5f;
constexpr float BenchRadius = 5.3f;
constexpr float BenchSeatHeight = 0.27f;
constexpr float PlazaLampRadius = 6.8f;
constexpr float OuterLampRadius = 11.4f;
constexpr float OuterTreeRadius = 14.4f;
constexpr float ExtraTreeRadius = 11.0f;
constexpr float ExtraTreeAngleOffset = 0.1308997f;
constexpr float InnerGiftRadius = 3.05f;
constexpr float ExteriorGiftRadius = 3.40f;
constexpr float StationX = 6.36f;
constexpr float StationZ = 7.86f;
constexpr float StationYaw = 0.564f;
constexpr float StationPlatformHeight = 0.23f;
constexpr float TrainRadius = 13.3f;
constexpr float TrainAngularSpeed = 0.082f;
constexpr float TrainDeckHeight = 0.38f;
constexpr float TrainRoofHeight = 1.32f;
constexpr float TrainCarSpacing = 0.13f;
constexpr int TrainCarCount = 5;
constexpr float TrainCarHalfLength = 0.72f;
constexpr float TrainCarHalfWidth = 0.48f;
}

struct SceneState {
    float timeSeconds = 0.0f;
    float deltaTime = 0.0f;
    bool night = false;
    bool houseLight = true;
    bool snowEnabled = false;
    bool autoTour = false;
    bool firstPerson = false;
    float firstPersonYaw = -1.5707963f;
    float firstPersonPitch = 0.0f;
    float jumpHeight = 0.0f;
    float jumpVelocity = 0.0f;
    int trainCarIndex = -1;
    bool onStationPlatform = false;
    bool onBench = false;
    bool domeVisible = true;
    float domeAlpha = 0.22f;
    glm::vec3 snowmanPosition{0.0f, 0.0f, 0.0f};
};

struct RenderContext {
    GLuint program = 0;
    const glm::mat4* view = nullptr;
    const glm::mat4* projection = nullptr;
    glm::vec3 cameraPosition{0.0f};
};

