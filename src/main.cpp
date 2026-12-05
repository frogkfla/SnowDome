#include <GL/glew.h>
#include <GL/glfw3.h>
#include <GL/glm/glm.hpp>
#include <GL/glm/gtc/matrix_transform.hpp>
#include <GL/glm/gtc/type_ptr.hpp>
#include "Common.h"
#include "harim/HarimModule.h"
#include "wonwoo/WonwooModule.h"
#include <iostream>
#include <vector>
#include <stdexcept>
#include <algorithm>
#include <cmath>

namespace {
struct Camera { float yaw=0.72f,pitch=0.28f,distance=16.0f; bool dragging=false; double x=0,y=0; } camera;
SceneState state;
glm::vec3 exteriorSnowmanPosition{0.0f};
GLuint program=0; Mesh box,sphere,cylinder,cone,hemisphere,disk;
int width=1000,height=720;
void draw(const Mesh& m,glm::vec3 pos,glm::vec3 scale,glm::vec3 color){glm::mat4 model=glm::translate(glm::mat4(1),pos);model=glm::scale(model,scale);glUniformMatrix4fv(glGetUniformLocation(program,"uModel"),1,GL_FALSE,glm::value_ptr(model));glUniform3fv(glGetUniformLocation(program,"uColor"),1,glm::value_ptr(color));m.draw();}
void drawRotated(const Mesh& m, glm::vec3 pos, glm::vec3 scale, glm::vec3 color, float yaw) {
    glm::mat4 model = glm::translate(glm::mat4(1.0f), pos);
    model = glm::rotate(model, yaw, glm::vec3(0, 1, 0));
    model = glm::scale(model, scale);
    glUniformMatrix4fv(glGetUniformLocation(program, "uModel"), 1, GL_FALSE, glm::value_ptr(model));
    glUniform3fv(glGetUniformLocation(program, "uColor"), 1, glm::value_ptr(color));
    m.draw();
}
void keyCallback(GLFWwindow* w,int key,int,int action,int){if(key==GLFW_KEY_ESCAPE&&action==GLFW_PRESS)glfwSetWindowShouldClose(w,1);if(action==GLFW_PRESS){switch(key){case GLFW_KEY_C:state.autoTour=!state.autoTour;break;case GLFW_KEY_1:state.night=false;break;case GLFW_KEY_2:state.night=true;break;case GLFW_KEY_L:state.houseLight=!state.houseLight;break;case GLFW_KEY_N:state.snowEnabled=!state.snowEnabled;break;case GLFW_KEY_T:state.domeVisible=!state.domeVisible;break;case GLFW_KEY_SPACE:break;case GLFW_KEY_V:if(!state.firstPerson){exteriorSnowmanPosition=state.snowmanPosition;state.firstPerson=true;}else{state.firstPerson=false;state.snowmanPosition=exteriorSnowmanPosition;state.trainCarIndex=-1;state.jumpHeight=state.jumpVelocity=0.0f;}camera.dragging=false;glfwSetInputMode(w,GLFW_CURSOR,state.firstPerson?GLFW_CURSOR_DISABLED:GLFW_CURSOR_NORMAL);glfwGetCursorPos(w,&camera.x,&camera.y);break;case GLFW_KEY_R:Harim::reset(state);Wonwoo::reset(state);state=SceneState{};exteriorSnowmanPosition=glm::vec3(0.0f);camera.dragging=false;glfwSetInputMode(w,GLFW_CURSOR,GLFW_CURSOR_NORMAL);glfwGetCursorPos(w,&camera.x,&camera.y);break;default:break;}}Harim::onKey(state,key,action);Wonwoo::onKey(state,key,action);}
void mouseButton(GLFWwindow* w,int button,int action,int){if(!state.firstPerson && button==GLFW_MOUSE_BUTTON_LEFT){camera.dragging=action==GLFW_PRESS;glfwGetCursorPos(w,&camera.x,&camera.y);}}
void cursor(GLFWwindow*,double x,double y){if(state.firstPerson){state.firstPersonYaw+=float(x-camera.x)*.003f;state.firstPersonPitch=glm::clamp(state.firstPersonPitch-float(y-camera.y)*.003f,-1.35f,1.35f);}else if(camera.dragging){camera.yaw+=float(x-camera.x)*.008f;camera.pitch=glm::clamp(camera.pitch+float(y-camera.y)*.008f,-1.35f,1.35f);}camera.x=x;camera.y=y;}
void scroll(GLFWwindow*,double,double y){camera.distance=glm::clamp(camera.distance-float(y)*.7f,7.0f,30.0f);}
void framebuffer(GLFWwindow*,int w,int h){width=w;height=std::max(1,h);glViewport(0,0,w,height);}
void buildMeshes(){
    box.upload(Geometry::makeBox()); sphere.upload(Geometry::makeUvSphere());
    cylinder.upload(Geometry::makeCylinder()); cone.upload(Geometry::makeCone());
    hemisphere.upload(Geometry::makeHemisphere());
    std::vector<Vertex> diskVertices;
    constexpr int slices=160;
    const Vertex topCenter{{0,.5f,0},{0,1,0},{.5f,.5f}};
    const Vertex bottomCenter{{0,-.5f,0},{0,-1,0},{.5f,.5f}};
    for(int i=0;i<slices;++i){
        const float a=6.2831853f*i/slices, b=6.2831853f*(i+1)/slices;
        const float mx=std::cos((a+b)*.5f), mz=std::sin((a+b)*.5f);
        const Vertex p{{.5f*std::cos(a),.5f,.5f*std::sin(a)},{0,1,0},{.5f+.5f*std::cos(a),.5f+.5f*std::sin(a)}};
        const Vertex q{{.5f*std::cos(b),.5f,.5f*std::sin(b)},{0,1,0},{.5f+.5f*std::cos(b),.5f+.5f*std::sin(b)}};
        const Vertex pb{{p.position.x,-.5f,p.position.z},{0,-1,0},p.uv};
        const Vertex qb{{q.position.x,-.5f,q.position.z},{0,-1,0},q.uv};
        const Vertex ps{{p.position.x,-.5f,p.position.z},{mx,0,mz},p.uv};
        const Vertex qs{{q.position.x,-.5f,q.position.z},{mx,0,mz},q.uv};
        const Vertex pt{{p.position.x,.5f,p.position.z},{mx,0,mz},p.uv};
        const Vertex qt{{q.position.x,.5f,q.position.z},{mx,0,mz},q.uv};
        diskVertices.insert(diskVertices.end(),{topCenter,q,p,bottomCenter,pb,qb,ps,qs,qt,ps,qt,pt});
    }
    disk.upload(diskVertices);
}
void drawWinterTree(float x, float z, float scale) {
    draw(cylinder,{x,.40f*scale,z},{.18f*scale,.8f*scale,.18f*scale},{.30f,.19f,.12f});
    draw(cone,{x,1.0f*scale,z},{.85f*scale,1.5f*scale,.85f*scale},{.07f,.31f,.18f});
    draw(cone,{x,1.65f*scale,z},{.62f*scale,1.25f*scale,.62f*scale},{.09f,.39f,.23f});
    draw(cone,{x,2.12f*scale,z},{.40f*scale,.95f*scale,.40f*scale},{.91f,.96f,1.0f});
}
void drawWinterCabin(float x, float z, float yaw) {
    auto part = [=](const Mesh& mesh, glm::vec3 local, glm::vec3 scale, glm::vec3 color) {
        const float c = std::cos(yaw), s = std::sin(yaw);
        glm::vec3 rotated(c * local.x + s * local.z, local.y, -s * local.x + c * local.z);
        drawRotated(mesh, glm::vec3(x, 0, z) + rotated, scale, color, yaw);
    };
    const glm::vec3 walls=(x<0)?glm::vec3(.47f,.25f,.17f):glm::vec3(.58f,.37f,.25f);
    part(box,{0,.55f,0},{1.7f,1.1f,1.4f},walls);
    part(cone,{0,1.39f,0},{1.28f,.8f,1.18f},{.81f,.89f,.95f});
    part(box,{0,.06f,.04f},{1.78f,.12f,1.46f},{.29f,.23f,.20f});
    for(float h:{.24f,.44f,.64f,.84f,1.04f})
        part(box,{0,h,.707f},{1.68f,.025f,.02f},{.34f,.20f,.14f});
    part(box,{0,.22f,.72f},{.34f,.55f,.05f},{.20f,.12f,.08f});
    const glm::vec3 window=state.houseLight?glm::vec3(1.0f,.72f,.30f):glm::vec3(.40f,.58f,.70f);
    part(box,{-.51f,.70f,.73f},{.32f,.30f,.05f},window);
    part(box,{.51f,.70f,.73f},{.32f,.30f,.05f},window);
    for(float xw:{-.51f,.51f}) {
        part(box,{xw,.70f,.765f},{.025f,.34f,.02f},{.25f,.16f,.12f});
        part(box,{xw,.70f,.766f},{.36f,.025f,.02f},{.25f,.16f,.12f});
        part(box,{xw,.51f,.77f},{.39f,.05f,.12f},{.91f,.95f,.98f});
    }
    for(int i=0;i<9;++i){
        const float px=-.74f+i*.185f;
        part(sphere,{px,1.11f,.76f},{.032f,.032f,.032f},state.houseLight?glm::vec3(1.0f,.72f,.27f):glm::vec3(.45f,.42f,.32f));
    }
    part(box,{0,.58f,.755f},{.08f,.05f,.03f},{.77f,.56f,.24f});
    part(box,{-.54f,1.25f,-.20f},{.22f,.5f,.22f},{.35f,.22f,.16f});
}
void drawLantern(float x, float z) {
    draw(cylinder,{x,.43f,z},{.055f,.86f,.055f},{.22f,.23f,.27f});
    draw(box,{x,.96f,z},{.22f,.26f,.22f},state.houseLight?glm::vec3(1.0f,.78f,.38f):glm::vec3(.50f,.62f,.70f));
    draw(box,{x,.80f,z},{.28f,.045f,.28f},{.24f,.23f,.22f});
    for(float dx:{-.12f,.12f}) for(float dz:{-.12f,.12f})
        draw(box,{x+dx,.96f,z+dz},{.025f,.29f,.025f},{.24f,.23f,.22f});
    draw(cone,{x,1.15f,z},{.18f,.15f,.18f},{.24f,.25f,.29f});
}
void drawTrainWheel(float x, float y, float z, float yaw) {
    glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(x,y,z));
    model = glm::rotate(model, yaw, glm::vec3(0,1,0));
    model = glm::rotate(model, 1.5707963f, glm::vec3(0,0,1));
    model = glm::scale(model, glm::vec3(.22f,.09f,.22f));
    glUniformMatrix4fv(glGetUniformLocation(program,"uModel"),1,GL_FALSE,glm::value_ptr(model));
    glUniform3f(glGetUniformLocation(program,"uColor"),.12f,.14f,.17f);
    cylinder.draw();
}
void drawBench(float x, float z, float yaw) {
    auto part=[&](glm::vec3 local,glm::vec3 size,glm::vec3 color){
        const float c=std::cos(yaw),s=std::sin(yaw);
        drawRotated(box,{x+c*local.x+s*local.z,local.y,z-s*local.x+c*local.z},size,color,yaw);
    };
    const glm::vec3 wood(.43f,.25f,.14f);
    part({0,.36f,0},{1.15f,.12f,.38f},wood);
    part({0,.67f,-.15f},{1.15f,.52f,.10f},wood);
    for(float side:{-.46f,.46f})
        part({side,.18f,0},{.10f,.36f,.32f},{.22f,.23f,.25f});
}
void drawCircularRail(float centerZ) {
    constexpr int Segments = 48;
    constexpr float Radius = Village::TrainRadius;
    const glm::vec3 railColor(.24f,.25f,.27f), tieColor(.34f,.22f,.13f);
    for (int i=0;i<Segments;++i) {
        const float angle = 6.2831853f * i / Segments;
        const float x = std::sin(angle), z = std::cos(angle);
        const float yaw = angle;
        for (float side : {-1.0f,1.0f})
            drawRotated(box,{x*(Radius+side*.36f),.12f,centerZ+z*(Radius+side*.36f)},
                        {.78f,.045f,.075f},railColor,yaw);
        if (i%3==0)
            drawRotated(box,{x*Radius,.075f,centerZ+z*Radius},{.10f,.055f,.92f},tieColor,yaw);
    }
}
void drawTrain(float centerZ, float timeSeconds) {
    constexpr float Radius = Village::TrainRadius;
    constexpr float AngularSpeed = Village::TrainAngularSpeed;
    const float headAngle = timeSeconds * AngularSpeed;
    const glm::vec3 green(.035f,.23f,.18f), darkGreen(.025f,.14f,.12f);
    const glm::vec3 gold(.82f,.62f,.28f), roof(.07f,.25f,.20f), glass(.35f,.57f,.58f);
    for (int car=0;car<3;++car) {
        const float angle = headAngle - car*Village::TrainCarSpacing;
        const float x = std::sin(angle)*Radius, z = centerZ+std::cos(angle)*Radius;
        const float yaw = angle;
        auto part = [&](const Mesh& mesh, glm::vec3 local, glm::vec3 size, glm::vec3 color) {
            const float c=std::cos(yaw),s=std::sin(yaw);
            drawRotated(mesh,{x+c*local.x+s*local.z,local.y,z-s*local.x+c*local.z},size,color,yaw);
        };
        const float half=Village::TrainCarHalfLength;
        part(box,{0,.30f,0},{half*2,.16f,.96f},green);
        part(box,{0,.20f,0},{half*2+.08f,.10f,1.0f},darkGreen);
        if(car==0){
            part(box,{.25f,.65f,0},{.85f,.54f,.68f},green);
            part(box,{-.43f,.78f,0},{.50f,.78f,.78f},green);
            part(box,{-.43f,1.18f,0},{.62f,.10f,.90f},roof);
            for(float side:{-.40f,.40f})
                part(box,{-.43f,.88f,side},{.30f,.30f,.02f},glass);
            part(cylinder,{.45f,1.05f,0},{.14f,.45f,.14f},darkGreen);
            part(cylinder,{.45f,1.30f,0},{.20f,.08f,.20f},gold);
            for(float side:{-.25f,.25f})
                part(sphere,{half+.025f,.52f,side},{.12f,.12f,.12f},{1.0f,.78f,.38f});
            for(int puff=0;puff<4;++puff){
                const float t=std::fmod(timeSeconds*.45f+puff*.25f,1.0f);
                part(sphere,{.45f-t*.35f,1.38f+t*.9f,0},
                     {.14f+t*.18f,.14f+t*.18f,.14f+t*.18f},{.80f,.86f,.88f});
            }
        } else {
            // The left side has an open middle entrance and a low step.
            part(box,{0,1.25f,0},{1.50f,.12f,1.04f},roof);
            part(box,{0,1.32f,0},{1.40f,.025f,.96f},{.81f,.88f,.88f});
            for(float side:{-.46f,.46f}) {
                for(float along:{-.66f,.66f})
                    part(box,{along,.78f,side},{.06f,.94f,.06f},darkGreen);
                if(side>0.0f){
                    part(box,{0,.53f,side},{1.32f,.30f,.04f},green);
                    part(box,{0,.70f,side},{1.32f,.025f,.035f},gold);
                } else {
                    for(float along:{-.53f,.53f})
                        part(box,{along,.53f,side},{.26f,.30f,.04f},green);
                    part(box,{0,.24f,-.60f},{.75f,.09f,.28f},gold);
                }
            }
            for(float along:{-.66f,.66f})
                part(box,{along,.53f,0},{.05f,.30f,.90f},green);
            part(box,{0,.49f,.25f},{.85f,.22f,.22f},{.48f,.22f,.14f});
        }
        for (float side : {-1.0f,1.0f}) for (float along : {-.46f,.46f}) {
            const glm::vec3 local(along,.22f,side*.51f);
            const glm::vec3 wheel(x + std::cos(yaw)*local.x + std::sin(yaw)*local.z,
                                  local.y,
                                  z - std::sin(yaw)*local.x + std::cos(yaw)*local.z);
            drawTrainWheel(wheel.x,wheel.y,wheel.z,yaw);
        }
        // Couplers bridge the gaps between the cars while following the bend.
        if(car<2){
            const float middle=angle-Village::TrainCarSpacing*.5f;
            const float length=.35f;
            drawRotated(box,{std::sin(middle)*Radius,.19f,centerZ+std::cos(middle)*Radius},
                        {length,.055f,.055f},{.18f,.19f,.18f},middle);
        }
    }
}
void drawInteriorVillage(){
    // A circular snowfield gives the village a finished, snow-globe silhouette.
    draw(disk,{0,-.225f,0},{26.4f,.18f,26.4f},{.84f,.91f,.98f});
    constexpr float plazaZ = Village::PlazaCenterZ;
    // A circular open square gathers the homes around the village's landmark.
    draw(disk,{0,-.005f,plazaZ},{8.3f,.02f,8.3f},{.76f,.85f,.93f});
    // A ring of paving stones frames the snowy center of the square.
    for(int i=0;i<64;++i){
        const float a=6.2831853f*i/64.0f;
        const float r=3.92f;
        const glm::vec3 color=(i%2==0)?glm::vec3(.57f,.63f,.66f):glm::vec3(.65f,.70f,.72f);
        drawRotated(box,{std::sin(a)*r,.014f,plazaZ+std::cos(a)*r},
                    {.37f,.022f,.30f},color,a);
    }
    constexpr float HomeRadius=Village::HomeRadius;
    for(int i=0;i<6;++i){
        const float angle=6.2831853f*i/6.0f;
        const float x=std::sin(angle)*HomeRadius,z=plazaZ+std::cos(angle)*HomeRadius;
        drawWinterCabin(x,z,angle+3.1415926f);
        // Pale stone pavers lead each doorway into the central square.
        for(int step=0;step<7;++step){
            const float r=4.25f+step*.25f;
            drawRotated(box,{std::sin(angle)*r,.012f,plazaZ+std::cos(angle)*r},
                        {.62f,.025f,.34f},{.67f,.75f,.81f},angle);
        }
    }

    // One giant evergreen stands at the exact center of the round square.
    constexpr float treeX = 0.0f, treeZ = plazaZ, treeScale = 2.9f;
    draw(cylinder,{treeX,.23f,treeZ},{.40f,.46f,.40f},{.26f,.15f,.10f});
    // Layered boughs form a fuller evergreen like the illuminated reference tree.
    for(int layer=0;layer<7;++layer){
        const float t=float(layer)/6.0f;
        draw(cone,{treeX,.85f+t*4.9f,treeZ},
             {2.35f-t*1.72f,1.55f-t*.48f,2.35f-t*1.72f},
             glm::mix(glm::vec3(.035f,.20f,.12f),glm::vec3(.10f,.37f,.20f),t));
    }
    const glm::vec3 ornaments[]={{.96f,.16f,.12f},{1.0f,.72f,.18f},{.22f,.55f,.95f},{.88f,.22f,.43f}};
    for (int i = 0; i < 28; ++i) {
        const float t = float(i) / 27.0f;
        const float angle = t * 8.0f * glm::pi<float>();
        const float y = .55f + t * 5.3f;
        const float radius = 1.99f * (1.0f - t * .68f);
        draw(sphere,{treeX + std::cos(angle)*radius,y,treeZ + std::sin(angle)*radius},
             {.105f,.105f,.105f},ornaments[i % 4]);
    }
    const glm::vec3 lightColors[]={{1.0f,.82f,.38f},{.35f,.78f,1.0f},{1.0f,.42f,.28f}};
    for(int i=0;i<36;++i){
        const float t=float(i)/35.0f, angle=t*12.0f*3.1415926f;
        const float radius=2.05f*(1.0f-.68f*t);
        draw(sphere,{treeX+std::cos(angle)*radius,.62f+t*5.9f,treeZ+std::sin(angle)*radius},
             {.065f,.065f,.065f},lightColors[i%3]);
    }
    // A bright golden topper is visible from all directions.
    draw(box,{treeX,6.55f,treeZ},{.07f,.65f,.07f},{1.0f,.78f,.25f});
    for(int i=0;i<4;++i)
        drawRotated(box,{treeX,6.55f,treeZ},{.50f,.065f,.065f},
                    {1.0f,.78f,.25f},3.1415926f*i/4.0f);
    draw(sphere,{treeX,6.55f,treeZ},{.15f,.15f,.15f},{1.0f,.83f,.38f});
    const glm::vec3 presents[]={{.72f,.13f,.12f},{.13f,.43f,.24f},{.94f,.70f,.26f}};
    for(int i=0;i<6;++i){
        const float a=6.2831853f*i/6.0f;
        draw(box,{std::sin(a)*2.35f,.18f,treeZ+std::cos(a)*2.35f},
             {.42f,.36f,.42f},presents[i%3]);
        draw(box,{std::sin(a)*2.35f,.375f,treeZ+std::cos(a)*2.35f},
             {.46f,.035f,.08f},{.96f,.83f,.55f});
    }
    // Six small benches make the broad circular plaza feel like a gathering place.
    for(int i=0;i<6;++i){
        const float a=6.2831853f*(i+.5f)/6.0f;
        drawBench(std::sin(a)*Village::BenchRadius,plazaZ+std::cos(a)*Village::BenchRadius,a+3.1415926f);
    }
    // Pairs of lanterns mark the entrances to the open central square.
    for(int i=0;i<6;++i){
        const float a=6.2831853f*(i+.5f)/6.0f;
        drawLantern(std::sin(a)*Village::PlazaLampRadius,plazaZ+std::cos(a)*Village::PlazaLampRadius);
    }

    // A continuous circular railway frames the village and carries a moving train.
    drawCircularRail(plazaZ);
    drawTrain(plazaZ,state.timeSeconds);

    // A simple covered stop sits just inside the near side of the railway.
    const float stationX=Village::StationX, stationZ=Village::StationZ;
    draw(box,{stationX,.12f,stationZ},{2.5f,.22f,.72f},{.70f,.77f,.81f});
    for(float x:{-1.05f,1.05f}) for(float z:{-.47f,.43f})
        draw(box,{stationX+x,.86f,stationZ+z},{.10f,1.55f,.10f},{.35f,.22f,.15f});
    draw(box,{stationX,1.64f,stationZ-.02f},{2.45f,.16f,1.18f},{.44f,.24f,.17f});
    draw(box,{stationX,1.91f,stationZ-.02f},{2.25f,.05f,1.02f},{.88f,.93f,.97f});
    draw(box,{stationX,1.28f,stationZ-.53f},{.92f,.28f,.07f},{.18f,.29f,.38f});

    // Lanterns and trees mark the outside edge without closing the open square.
    for (int i=0;i<8;++i) {
        const float angle = 6.2831853f*i/8.0f;
        drawLantern(std::sin(angle)*Village::OuterLampRadius,plazaZ+std::cos(angle)*Village::OuterLampRadius);
        drawWinterTree(std::sin(angle)*Village::OuterTreeRadius,plazaZ+std::cos(angle)*Village::OuterTreeRadius,.82f);
    }
    draw(disk,{-7.0f,-.035f,5.8f},{2.5f,.02f,1.6f},{.42f,.73f,.86f});
}
void renderScene(const glm::mat4& view,const glm::mat4& proj,const glm::vec3& eye){glUseProgram(program);glUniformMatrix4fv(glGetUniformLocation(program,"uView"),1,GL_FALSE,glm::value_ptr(view));glUniformMatrix4fv(glGetUniformLocation(program,"uProjection"),1,GL_FALSE,glm::value_ptr(proj));glUniform3fv(glGetUniformLocation(program,"uCameraPosition"),1,glm::value_ptr(eye));glUniform3f(glGetUniformLocation(program,"uLightDirection"),-0.4f,-1.0f,-0.3f);glUniform1f(glGetUniformLocation(program,"uAmbient"),state.night?.12f:.35f);glUniform1f(glGetUniformLocation(program,"uAlpha"),1.0f);
 if(state.firstPerson)drawInteriorVillage();
 if(!state.firstPerson){
  draw(disk,{0,-.225f,0},{9.4f,.18f,9.4f},{.84f,.91f,1});
  draw(disk,{0,-.79f,0},{10.4f,.95f,10.4f},{.27f,.18f,.13f});
  draw(disk,{0,-1.31f,0},{10.0f,.16f,10.0f},{.52f,.32f,.18f});
  // Exterior cabin and pine are replaced by the village layout in first-person view.
  draw(box,{-.8f,.55f,0},{1.7f,1.1f,1.45f},{.68f,.32f,.2f}); draw(cone,{-.8f,1.45f,0},{1.35f,.85f,1.3f},{.28f,.16f,.14f}); draw(box,{-.8f,.25f,.74f},{.34f,.62f,.05f},{.22f,.12f,.08f}); draw(box,{-1.28f,.68f,.75f},{.3f,.3f,.04f},{.72f,.88f,1}); draw(box,{-0.3f,.68f,.75f},{.3f,.3f,.04f},{.72f,.88f,1});
  draw(cylinder,{1.55f,.48f,-.5f},{.22f,.95f,.22f},{.32f,.2f,.12f}); draw(cone,{1.55f,1.05f,-.5f},{1.15f,1.4f,1.15f},{.07f,.32f,.18f}); draw(cone,{1.55f,1.65f,-.5f},{.9f,1.25f,.9f},{.08f,.4f,.22f}); draw(cone,{1.55f,2.15f,-.5f},{.62f,1.05f,.62f},{.1f,.46f,.26f});
 }
 // Hide the snowman body when the camera is at its eye level.
 if(!state.firstPerson){draw(sphere,state.snowmanPosition+glm::vec3(.35f,.12f,1.55f),{.204f,.165f,.174f},{.94f,.97f,1}); draw(sphere,state.snowmanPosition+glm::vec3(.35f,.273f,1.55f),{.144f,.126f,.129f},{.97f,.99f,1}); draw(sphere,state.snowmanPosition+glm::vec3(.35f,.384f,1.55f),{.096f,.096f,.096f},{.98f,.99f,1});}
 RenderContext ctx{program,&view,&proj,eye};Wonwoo::render(ctx,state);Harim::render(ctx,state);
 // translucent-looking dome shell, baseline alpha blend; depth writes off for shell
 if(state.domeVisible && !state.firstPerson){glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);glDepthMask(GL_FALSE);glm::mat4 domeModel=glm::scale(glm::mat4(1.0f),glm::vec3(5.0f));glUniformMatrix4fv(glGetUniformLocation(program,"uModel"),1,GL_FALSE,glm::value_ptr(domeModel));glUniform3f(glGetUniformLocation(program,"uColor"),.55f,.82f,.95f);glUniform1f(glGetUniformLocation(program,"uAlpha"),state.domeAlpha);hemisphere.draw();glDepthMask(GL_TRUE);glDisable(GL_BLEND);}
}
}
int main(){if(!glfwInit()){std::cerr<<"GLFW init failed\n";return -1;}glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);GLFWwindow* w=glfwCreateWindow(width,height,"SnowDome Base",nullptr,nullptr);if(!w){glfwTerminate();return -1;}glfwMakeContextCurrent(w);glewExperimental=GL_TRUE;if(glewInit()!=GLEW_OK){glfwDestroyWindow(w);glfwTerminate();return -1;}glGetError();glfwSetKeyCallback(w,keyCallback);glfwSetMouseButtonCallback(w,mouseButton);glfwSetCursorPosCallback(w,cursor);glfwSetScrollCallback(w,scroll);glfwSetFramebufferSizeCallback(w,framebuffer);glEnable(GL_DEPTH_TEST);try{program=loadProgram("shaders/scene.vert","shaders/scene.frag");buildMeshes();Harim::initialize(state);Wonwoo::initialize(state);}catch(const std::exception& e){std::cerr<<e.what()<<"\n";glfwTerminate();return -1;}
 double last=glfwGetTime();while(!glfwWindowShouldClose(w)){double now=glfwGetTime();state.deltaTime=float(now-last);state.timeSeconds=float(now);last=now;Harim::update(state,state.deltaTime);Wonwoo::update(state,state.deltaTime);if(state.autoTour && !state.firstPerson)camera.yaw+=state.deltaTime*.25f;glm::vec3 eye{camera.distance*cos(camera.pitch)*sin(camera.yaw),camera.distance*sin(camera.pitch)+1,camera.distance*cos(camera.pitch)*cos(camera.yaw)};glm::vec3 target{0,.3f,0};if(state.firstPerson){eye=state.snowmanPosition+glm::vec3(.35f,.384f+state.jumpHeight,1.55f);target=eye+glm::vec3(std::cos(state.firstPersonPitch)*std::cos(state.firstPersonYaw),std::sin(state.firstPersonPitch),std::cos(state.firstPersonPitch)*std::sin(state.firstPersonYaw));}glm::mat4 view=glm::lookAt(eye,target,{0,1,0}),proj=glm::perspective(glm::radians(45.0f),float(width)/height,.1f,100.0f);glClearColor(state.night?.025f:.42f,state.night?.04f:.62f,state.night?.1f:.82f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);renderScene(view,proj,eye);glfwSwapBuffers(w);glfwPollEvents();}Harim::shutdown();glDeleteProgram(program);glfwDestroyWindow(w);glfwTerminate();return 0;}




