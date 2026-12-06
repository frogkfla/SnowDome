#include "HarimModule.h"
#include "wonwoo/WonwooModule.h"
#include <GL/glm/gtc/type_ptr.hpp>
#include <vector>
#include <cstddef>
#include <GL/glfw3.h>
#include <algorithm>
#include <cmath>

namespace {
bool forwardKey = false, backKey = false, leftKey = false, rightKey = false;
struct Track { glm::vec2 position; float depth; float createdAt; };
std::vector<Track> tracks;
float distanceSinceTrack = 0.0f;
float elapsedSeconds = 0.0f;
constexpr float TrackSpacing = 0.07f;
constexpr float TrackLifetime = 8.0f;
constexpr float TrackFadeDuration = 4.0f;
void addTrack(glm::vec2 p) {
    tracks.push_back({p, Wonwoo::snowSurfaceDepth(), elapsedSeconds});
}
bool stationPlatformAt(glm::vec2 p) {
    const float x=p.x-Village::StationX,z=p.y-Village::StationZ;
    const float c=std::cos(Village::StationYaw),s=std::sin(Village::StationYaw);
    return std::abs(c*x-s*z)<=1.25f && std::abs(s*x+c*z)<=.36f;
}
bool benchSeatAt(glm::vec2 p) {
    for(int i=0;i<6;++i) {
        if(i==0) continue;
        const float a=6.2831853f*(i+.5f)/6.0f;
        const glm::vec2 center(std::sin(a)*Village::BenchRadius,
                               Village::PlazaCenterZ+std::cos(a)*Village::BenchRadius);
        const float yaw=a+3.1415926f, c=std::cos(yaw), s=std::sin(yaw);
        const glm::vec2 d=p-center;
        const glm::vec2 local(c*d.x-s*d.y,s*d.x+c*d.y);
        if(std::abs(local.x)<=.59f && std::abs(local.y)<=.20f) return true;
    }
    return false;
}

// XZ positions use the same coordinates as the house and tree in main.cpp.
bool collides(glm::vec2 p, bool firstPerson, float height) {
    if (!firstPerson) {
        p /= Village::ExteriorScale;
        p.y += Village::PlazaCenterZ;
    }
    const float snowmanRadius = firstPerson ? 0.204f : 0.204f / Village::ExteriorScale;
    auto hitsHouse = [&](glm::vec2 center, glm::vec2 halfSize) {
        const glm::vec2 closest(glm::clamp(p.x, center.x-halfSize.x, center.x+halfSize.x),
                                glm::clamp(p.y, center.y-halfSize.y, center.y+halfSize.y));
        const glm::vec2 delta = p - closest;
        return glm::dot(delta, delta) < snowmanRadius * snowmanRadius;
    };
    auto hitsTree = [&](glm::vec2 center, float trunkRadius) {
        const glm::vec2 delta = p - center;
        const float clearance = snowmanRadius + trunkRadius;
        return glm::dot(delta, delta) < clearance * clearance;
    };
    auto hitsRotated = [&](glm::vec2 center, glm::vec2 halfSize, float yaw) {
        const glm::vec2 d=p-center;
        const float c=std::cos(yaw),s=std::sin(yaw);
        const glm::vec2 local(c*d.x-s*d.y,s*d.x+c*d.y);
        const glm::vec2 nearest(glm::clamp(local.x,-halfSize.x,halfSize.x),
                                glm::clamp(local.y,-halfSize.y,halfSize.y));
        return glm::length(local-nearest)<snowmanRadius;
    };
    const float plazaZ=Village::PlazaCenterZ;
    for (int i=0;i<6;++i) {
        const float angle=6.2831853f*i/6.0f;
        const glm::vec2 home(std::sin(angle)*Village::HomeRadius,
                             plazaZ+std::cos(angle)*Village::HomeRadius);
        const float homeScale=1.22f;
        if (hitsRotated(home,{.89f*homeScale,.77f*homeScale},angle+3.1415926f)) return true;
        const float yaw=angle+3.1415926f, c=std::cos(yaw), s=std::sin(yaw);
        for(float side:{-.34f,.34f}) {
            const glm::vec2 post=home+homeScale*glm::vec2(c*side+s, -s*side+c);
            if(hitsTree(post,.035f*homeScale)) return true;
        }
        const float a=6.2831853f*(i+.5f)/6.0f;
        const glm::vec2 bench(std::sin(a)*Village::BenchRadius,
                              plazaZ+std::cos(a)*Village::BenchRadius);
        if (i!=0 && (!firstPerson || height < Village::BenchSeatHeight-.001f) &&
            hitsRotated(bench,{.59f,.20f},a+3.1415926f)) return true;
        const float benchYaw=a+3.1415926f;
        const glm::vec2 back=bench+glm::vec2(-std::sin(benchYaw)*.19f,-std::cos(benchYaw)*.19f);
        if (i!=0 && (!firstPerson || height < .67f) && hitsRotated(back,{.59f,.045f},benchYaw)) return true;
        if (i!=0 && hitsTree({std::sin(a)*Village::PlazaLampRadius,
                      plazaZ+std::cos(a)*Village::PlazaLampRadius},.06f)) return true;
        const float giftRadius=firstPerson?Village::InnerGiftRadius:Village::ExteriorGiftRadius;
        if (hitsHouse({std::sin(angle)*giftRadius,plazaZ+std::cos(angle)*giftRadius},{.21f,.21f})) return true;
    }
    for(float side:{-1.25f,1.25f}) {
        const float a=Village::StationYaw,r=8.5f;
        if(hitsTree({std::sin(a)*r+std::cos(a)*side,plazaZ+std::cos(a)*r-std::sin(a)*side},.06f)) return true;
    }
    if (hitsTree({0.0f,plazaZ},firstPerson?2.25f:2.70f)) return true;
    if (!firstPerson) for (int i=1;i<6;++i) {
        const float a=6.2831853f*i/6.0f+Village::ExtraTreeAngleOffset;
        if (hitsTree({std::sin(a)*Village::ExtraTreeRadius,plazaZ+std::cos(a)*Village::ExtraTreeRadius},.15f)) return true;
    }
    for (int i=0;i<8;++i) {
        const float angle=6.2831853f*i/8.0f;
        const glm::vec2 tree(std::sin(angle)*Village::OuterTreeRadius,plazaZ+std::cos(angle)*Village::OuterTreeRadius);
        if (hitsTree(tree,.14f)) return true;
        if (hitsTree({std::sin(angle)*Village::OuterLampRadius,
                      plazaZ+std::cos(angle)*Village::OuterLampRadius},.06f)) return true;
    }
    for(float x:{-1.05f,1.05f}) for(float z:{-.47f,.43f}) {
        const float c=std::cos(Village::StationYaw),s=std::sin(Village::StationYaw);
        if(hitsHouse({Village::StationX+c*x+s*z,Village::StationZ-s*x+c*z},{.05f,.05f})) return true;
    }
    return false;
}
}
namespace Harim {
void initialize(SceneState&) {}
void update(SceneState& state, float deltaTime) {
    elapsedSeconds += std::max(deltaTime, 0.0f);
    tracks.erase(std::remove_if(tracks.begin(), tracks.end(), [](const Track& t) {
        return elapsedSeconds - t.createdAt >= TrackLifetime;
    }), tracks.end());
    const float dt = glm::clamp(deltaTime, 0.0f, 0.1f);
    glm::vec2 center(state.snowmanPosition.x + 0.35f, state.snowmanPosition.z + 1.55f);

    if (!state.firstPerson) state.onStationPlatform=false;
    if (!state.firstPerson) state.onBench=false;
    if (state.firstPerson && state.onBench && !benchSeatAt(center)) {
        state.onBench=false;
        state.jumpVelocity=-0.001f;
    }
    if (state.firstPerson && state.onStationPlatform && !stationPlatformAt(center)) {
        state.onStationPlatform=false;
        state.jumpVelocity=-0.001f;
    }

    auto carAt = [&](glm::vec2 position) {
        for (int car=0;car<Village::TrainCarCount;++car) {
            const float angle=state.timeSeconds*Village::TrainAngularSpeed-car*Village::TrainCarSpacing;
            const glm::vec2 carPosition(std::sin(angle)*Village::TrainRadius,
                Village::PlazaCenterZ+std::cos(angle)*Village::TrainRadius);
            const glm::vec2 delta=position-carPosition;
            const float yaw=angle;
            const float along=std::cos(yaw)*delta.x-std::sin(yaw)*delta.y;
            const float across=std::sin(yaw)*delta.x+std::cos(yaw)*delta.y;
            // Include the snowman's footprint so landing near the edge is reliable.
            if (std::abs(along)<Village::TrainCarHalfLength+.16f && std::abs(across)<Village::TrainCarHalfWidth+.16f) return car;
        }
        return -1;
    };
    if (state.firstPerson && state.trainCarIndex >= 0) {
        const float angle=state.timeSeconds*Village::TrainAngularSpeed-state.trainCarIndex*Village::TrainCarSpacing;
        // The train uses real elapsed time even when physics time is capped.
        // Use the same elapsed time here so slow frames cannot make it slide away.
        const float prevAngle=angle-Village::TrainAngularSpeed*std::max(deltaTime,0.0f);
        const glm::vec2 previousCar(std::sin(prevAngle)*Village::TrainRadius,
                                    Village::PlazaCenterZ+std::cos(prevAngle)*Village::TrainRadius);
        const glm::vec2 currentCar(std::sin(angle)*Village::TrainRadius,
                                   Village::PlazaCenterZ+std::cos(angle)*Village::TrainRadius);
        const glm::vec2 offset=center-previousCar;
        const float turn=angle-prevAngle, c=std::cos(turn),s=std::sin(turn);
        center=currentCar+glm::vec2(c*offset.x+s*offset.y,-s*offset.x+c*offset.y);
        state.snowmanPosition=glm::vec3(center.x-.35f,0.0f,center.y-1.55f);
        if (carAt(center) < 0) {
            state.trainCarIndex=-1;
            state.jumpVelocity=-0.001f;
        }
    }

    if (state.firstPerson && state.jumpVelocity != 0.0f) {
        const float previousHeight = state.jumpHeight;
        state.jumpVelocity -= 15.0f * dt;
        state.jumpHeight += state.jumpVelocity * dt;
        if (state.jumpVelocity < 0.0f) {
            const int nearestCar = carAt(center);
            if(nearestCar>=0){
                const float surface = previousHeight >= Village::TrainRoofHeight && state.jumpHeight <= Village::TrainRoofHeight
                    ? Village::TrainRoofHeight : Village::TrainDeckHeight;
                if(previousHeight >= surface && state.jumpHeight <= surface){
                    state.trainCarIndex=nearestCar;
                    state.jumpHeight=surface;
                    state.jumpVelocity=0.0f;
                    state.onStationPlatform=false;
                    state.onBench=false;
                }
            }
        }
        if (state.trainCarIndex<0 && state.jumpVelocity<0.0f && stationPlatformAt(center) &&
            previousHeight>=Village::StationPlatformHeight && state.jumpHeight<=Village::StationPlatformHeight) {
            state.jumpHeight=Village::StationPlatformHeight;
            state.jumpVelocity=0.0f;
            state.onStationPlatform=true;
        }
        if (state.trainCarIndex<0 && state.jumpVelocity<0.0f && benchSeatAt(center) &&
            previousHeight>=Village::BenchSeatHeight && state.jumpHeight<=Village::BenchSeatHeight) {
            state.jumpHeight=Village::BenchSeatHeight;
            state.jumpVelocity=0.0f;
            state.onBench=true;
            state.onStationPlatform=false;
        }
        if(state.jumpHeight<=0.0f){state.jumpHeight=0.0f;state.jumpVelocity=0.0f;state.onStationPlatform=false;state.onBench=false;}
    }

    glm::vec3 direction(float(rightKey) - float(leftKey), 0.0f, float(backKey) - float(forwardKey));
    if (state.firstPerson) {
        const glm::vec3 forward(std::cos(state.firstPersonYaw), 0.0f, std::sin(state.firstPersonYaw));
        const glm::vec3 right(-forward.z, 0.0f, forward.x);
        direction = right * direction.x - forward * direction.z;
    } else {
        direction.x = -direction.x;
        direction.z = -direction.z;
    }
    const float length = glm::length(direction);
    if (length == 0.0f) return;
    // Position is an offset from the original snowman location.
    glm::vec3 step = direction / length * (2.0f * dt);
    const glm::vec2 previous = center;
    // Apply each axis separately so diagonal movement can slide along walls.
    glm::vec2 candidate = center + glm::vec2(step.x, 0.0f);
    if (glm::length(candidate) <= (state.firstPerson ? 16.6f : 4.0f) && !collides(candidate,state.firstPerson,state.jumpHeight)) center = candidate;
    candidate = center + glm::vec2(0.0f, step.z);
    if (glm::length(candidate) <= (state.firstPerson ? 16.6f : 4.0f) && !collides(candidate,state.firstPerson,state.jumpHeight)) center = candidate;
    state.snowmanPosition = glm::vec3(center.x - 0.35f, 0.0f, center.y - 1.55f);
    if (state.firstPerson && state.trainCarIndex>=0 && carAt(center)<0) {
        state.trainCarIndex=-1;
        state.jumpVelocity=-0.001f;
    }
    if (state.firstPerson && state.trainCarIndex<0 && state.jumpVelocity<0.0f &&
        state.jumpHeight>=Village::TrainDeckHeight && state.jumpHeight<=Village::TrainDeckHeight+.18f) {
        const int car=carAt(center);
        if(car>=0){
            state.trainCarIndex=car;
            state.jumpHeight=Village::TrainDeckHeight;
            state.jumpVelocity=0.0f;
            state.onStationPlatform=false;
            state.onBench=false;
        }
    }
    if (state.firstPerson && state.onBench && !benchSeatAt(center)) {
        state.onBench=false;
        state.jumpVelocity=-0.001f;
    }
    if (state.firstPerson && state.trainCarIndex<0 && state.jumpVelocity==0.0f) {
        if (stationPlatformAt(center) && state.jumpHeight<=Village::StationPlatformHeight) {
            state.jumpHeight=Village::StationPlatformHeight;
            state.onStationPlatform=true;
        } else if (state.onStationPlatform && !stationPlatformAt(center)) {
            state.onStationPlatform=false;
            state.jumpVelocity=-0.001f;
        }
    }
    const glm::vec2 movement = center - previous;
    const float traveled = glm::length(movement);
    if (traveled > 0.00001f && state.jumpHeight <= 0.001f) {
        const glm::vec2 dir = movement / traveled;
        float remaining = traveled;
        glm::vec2 position = previous;
        while (distanceSinceTrack + remaining >= TrackSpacing) {
            const float needed = TrackSpacing - distanceSinceTrack;
            position += dir * needed; remaining -= needed;
            addTrack(position); distanceSinceTrack = 0.0f;
        }
        distanceSinceTrack += remaining;
    }
}
void onKey(SceneState& state, int key, int action) {
    if (action != GLFW_PRESS && action != GLFW_RELEASE) return;
    const bool down = action == GLFW_PRESS;
    if(key==GLFW_KEY_SPACE && down && state.firstPerson){
        if(state.trainCarIndex>=0){state.trainCarIndex=-1;state.jumpVelocity=7.0f;}
        else if(state.onStationPlatform){state.onStationPlatform=false;state.jumpVelocity=7.0f;}
        else if(state.onBench){state.onBench=false;state.jumpVelocity=7.0f;}
        else if(state.jumpHeight<=0.001f && state.jumpVelocity<=0.0f) state.jumpVelocity=7.0f;
        return;
    }
    switch (key) {
    case GLFW_KEY_W: forwardKey = down; break;
    case GLFW_KEY_S: backKey = down; break;
    case GLFW_KEY_A: leftKey = down; break;
    case GLFW_KEY_D: rightKey = down; break;
    }
}
float snowTrailAmount(glm::vec2 point) {
    float amount = 0.0f;
    for (const auto& track : tracks) {
        const glm::vec2 d = point - track.position;
        if (std::abs(d.x) > .48f || std::abs(d.y) > .48f) continue;
        const float r = glm::length(d) / .48f;
        if (r >= 1.0f) continue;
        const float shape = 1.0f - glm::smoothstep(.48f, 1.0f, r);
        const float age = elapsedSeconds - track.createdAt;
        const float fadeStart = TrackLifetime - TrackFadeDuration;
        const float fade = age <= fadeStart ? 1.0f : glm::clamp((TrackLifetime - age) / TrackFadeDuration, 0.0f, 1.0f);
        amount = glm::max(amount, shape * fade);
    }
    return amount;
}
float snowIndentation(glm::vec2 point, float snow) {
    float depth = 0.0f, ridge = 0.0f;
    for (const auto& track : tracks) {
        const glm::vec2 d = point - track.position;
        if (std::abs(d.x) > .64f || std::abs(d.y) > .64f) continue;
        const float r = glm::length(d) / .48f;
        if (r >= 1.34f) continue;
        const float shape = 1.0f - glm::smoothstep(.48f, 1.0f, r);
        const float covered = glm::max(0.0f, snow - track.depth);
        const float age = elapsedSeconds - track.createdAt;
        const float fadeStart = TrackLifetime - TrackFadeDuration;
        const float fade = age <= fadeStart ? 1.0f : glm::clamp((TrackLifetime - age) / TrackFadeDuration, 0.0f, 1.0f);
        depth = glm::max(depth, glm::max(0.0f, .14f * shape - covered) * fade);
        const float edge=glm::max(0.0f,1.0f-std::abs(r-1.03f)/.30f);
        ridge=glm::max(ridge,glm::max(0.0f,.032f*edge-covered)*fade);
    }
    return depth-ridge*(1.0f-glm::smoothstep(.0f,.035f,depth));
}
void render(const RenderContext&, const SceneState&) {}

void reset(SceneState& state) {
    state.snowmanPosition = glm::vec3(0.0f);
    state.onStationPlatform=false;
    state.onBench=false;
    forwardKey = backKey = leftKey = rightKey = false;
    tracks.clear(); distanceSinceTrack = 0.0f; elapsedSeconds = 0.0f;
}
void shutdown() {}
}


