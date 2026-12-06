#ifndef NOMINMAX
#define NOMINMAX
#endif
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
#include <string>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <future>
#include <memory>
#include <algorithm>
#include <cmath>
#include <windows.h>
#include <mmsystem.h>
#include <gdiplus.h>
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "ole32.lib")

namespace {
// MCI can block while decoding MP3 files. Keep playback commands off the render thread.
class AudioCommands {
    struct Result { MCIERROR error; std::wstring text; };
    struct Command { std::wstring text; std::shared_ptr<std::promise<Result>> response; };
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<Command> pending;
    bool stopping=false;
    std::thread worker;
public:
    AudioCommands():worker([this]{
        const HRESULT comResult=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        for(;;){
            Command command;
            {
                std::unique_lock<std::mutex> lock(mutex);
                ready.wait(lock,[this]{return stopping || !pending.empty();});
                if(pending.empty() && stopping) break;
                command=std::move(pending.front());pending.pop_front();
            }
            wchar_t output[256]{};
            const MCIERROR error=mciSendStringW(command.text.c_str(),command.response ? output : nullptr,command.response ? 256 : 0,nullptr);
            if(command.response) command.response->set_value({error,output});
        }
        if(SUCCEEDED(comResult)) CoUninitialize();
    }){}
    ~AudioCommands(){
        {std::lock_guard<std::mutex> lock(mutex);stopping=true;}
        ready.notify_one();worker.join();
    }
    MCIERROR send(const wchar_t* command,wchar_t* output,UINT length,bool wait){
        auto response=wait ? std::make_shared<std::promise<Result>>() : nullptr;
        std::future<Result> result;
        if(response) result=response->get_future();
        {std::lock_guard<std::mutex> lock(mutex);pending.push_back({command,response});}
        ready.notify_one();
        if(!response) return 0;
        const Result completed=result.get();
        if(output && length) wcsncpy_s(output,length,completed.text.c_str(),_TRUNCATE);
        return completed.error;
    }
};
AudioCommands& audioCommands(){static AudioCommands commands;return commands;}
MCIERROR sendAudio(const wchar_t* command,wchar_t* result,UINT length,HWND callback){
    // All MCI commands, including open and status, must use the same worker.
    (void)callback;
    return audioCommands().send(command,result,length,result || wcsncmp(command,L"open ",5)==0);
}
bool musicAvailable=false, musicMuted=false, switchSoundAvailable=false;
bool fireplaceAvailable=false, fireplacePlaying=false;
bool whistleAvailable=false;
bool stoneStepAvailable=false;
bool snowStepAvailable=false;
void startSnowSteps(){
    snowStepAvailable=sendAudio(L"open \"assets/snow-steps.mp3\" type mpegvideo alias snowSteps",nullptr,0,nullptr)==0;
    if(snowStepAvailable) sendAudio(L"setaudio snowSteps volume to 160",nullptr,0,nullptr);
    else std::cerr<<"Could not open snow footstep sound\n";
}
void startStoneStep(){
    stoneStepAvailable=sendAudio(L"open \"assets/stone-step.mp3\" type mpegvideo alias stoneStep",nullptr,0,nullptr)==0;
    if(stoneStepAvailable) sendAudio(L"setaudio stoneStep volume to 160",nullptr,0,nullptr);
    else std::cerr<<"Could not open stone footstep sound\n";
}
void playStoneStep(){
    if(!stoneStepAvailable) return;
    sendAudio(L"stop stoneStep",nullptr,0,nullptr);
    sendAudio(L"seek stoneStep to start",nullptr,0,nullptr);
    sendAudio(L"play stoneStep",nullptr,0,nullptr);
}
bool onStonePath(glm::vec2 point){
    point.y-=Village::PlazaCenterZ;
    const float radius=glm::length(point);
    if(radius<=6.2f) return true;
    for(int i=0;i<6;++i){
        const float a=6.2831853f*i/6.f;
        const glm::vec2 direction(std::sin(a),std::cos(a));
        const float along=glm::dot(point,direction);
        const float across=std::abs(point.x*direction.y-point.y*direction.x);
        if(along>=6.08f && along<=8.30f && across<=.55f) return true;
    }
    const glm::vec2 station(std::sin(Village::StationYaw),std::cos(Village::StationYaw));
    const float along=glm::dot(point,station);
    const float across=std::abs(point.x*station.y-point.y*station.x);
    return along>=6.0f && along<=11.55f && across<=.55f;
}
bool trainSoundAvailable=false, trainSoundPlaying=false;
bool windAvailable=false, windPlaying=false;
void startWindSound(){
    windAvailable=sendAudio(L"open \"assets/village-wind.mp3\" type mpegvideo alias villageWind",nullptr,0,nullptr)==0;
    if(windAvailable) sendAudio(L"setaudio villageWind volume to 10",nullptr,0,nullptr);
    else std::cerr<<"Could not open village wind sound\n";
}
void updateWindSound(bool active){
    if(!windAvailable) return;
    if(!active){
        if(windPlaying) sendAudio(L"stop villageWind",nullptr,0,nullptr);
        windPlaying=false; return;
    }
    if(windPlaying){
        wchar_t mode[32]{};
        if(sendAudio(L"status villageWind mode",mode,32,nullptr)!=0 || wcscmp(mode,L"stopped")!=0) return;
    }
    sendAudio(L"seek villageWind to start",nullptr,0,nullptr);
    sendAudio(L"play villageWind",nullptr,0,nullptr);
    windPlaying=true;
}
void startTrainSound(){
    trainSoundAvailable=sendAudio(L"open \"assets/train-running.mp3\" type mpegvideo alias trainRunning",nullptr,0,nullptr)==0;
    if(trainSoundAvailable) sendAudio(L"setaudio trainRunning volume to 100",nullptr,0,nullptr);
    else std::cerr<<"Could not open train running sound\n";
}
void updateTrainSound(bool active){
    if(!trainSoundAvailable) return;
    if(!active){
        if(trainSoundPlaying) sendAudio(L"stop trainRunning",nullptr,0,nullptr);
        trainSoundPlaying=false; return;
    }
    if(trainSoundPlaying){
        wchar_t mode[32]{};
        if(sendAudio(L"status trainRunning mode",mode,32,nullptr)!=0 || wcscmp(mode,L"stopped")!=0) return;
    }
    sendAudio(L"seek trainRunning to start",nullptr,0,nullptr);
    sendAudio(L"play trainRunning",nullptr,0,nullptr);
    trainSoundPlaying=true;
}
void startTrainWhistle(){
    whistleAvailable=sendAudio(L"open \"assets/train-whistle.mp3\" type mpegvideo alias trainWhistle",nullptr,0,nullptr)==0;
    if(whistleAvailable) sendAudio(L"setaudio trainWhistle volume to 150",nullptr,0,nullptr);
    else std::cerr<<"Could not open train whistle sound\n";
}
void playTrainWhistle(){
    if(!whistleAvailable) return;
    sendAudio(L"stop trainWhistle",nullptr,0,nullptr);
    sendAudio(L"seek trainWhistle to start",nullptr,0,nullptr);
    if(sendAudio(L"play trainWhistle",nullptr,0,nullptr)!=0) std::cerr<<"Could not play train whistle sound\n";
}
bool doorSoundAvailable=false;
void startDoorSound(){
    doorSoundAvailable=sendAudio(L"open \"assets/door-open.mp3\" type mpegvideo alias cabinDoor",nullptr,0,nullptr)==0;
    if(doorSoundAvailable) sendAudio(L"setaudio cabinDoor volume to 70",nullptr,0,nullptr);
    else std::cerr<<"Could not open door sound\n";
}
void playDoorSound(){
    if(!doorSoundAvailable) return;
    sendAudio(L"stop cabinDoor",nullptr,0,nullptr);
    sendAudio(L"seek cabinDoor to start",nullptr,0,nullptr);
    sendAudio(L"play cabinDoor",nullptr,0,nullptr);
}
void startFireplaceSound(){
    fireplaceAvailable=sendAudio(L"open \"assets/fireplace.mp3\" type mpegvideo alias fireplace",nullptr,0,nullptr)==0;
    if(fireplaceAvailable) sendAudio(L"setaudio fireplace volume to 100",nullptr,0,nullptr);
    else std::cerr<<"Could not open fireplace sound\n";
}
void updateFireplaceSound(bool active){
    if(!fireplaceAvailable) return;
    if(!active){
        if(fireplacePlaying) sendAudio(L"stop fireplace",nullptr,0,nullptr);
        fireplacePlaying=false; return;
    }
    if(!fireplacePlaying){
        sendAudio(L"seek fireplace to start",nullptr,0,nullptr);
        sendAudio(L"play fireplace",nullptr,0,nullptr);
        fireplacePlaying=true; return;
    }
    wchar_t mode[32]{};
    if(sendAudio(L"status fireplace mode",mode,32,nullptr)==0 && wcscmp(mode,L"stopped")==0){
        sendAudio(L"seek fireplace to start",nullptr,0,nullptr);
        sendAudio(L"play fireplace",nullptr,0,nullptr);
    }
}
void startSwitchSound(){
    switchSoundAvailable=sendAudio(L"open \"assets/light-switch.mp3\" type mpegvideo alias lightSwitch",nullptr,0,nullptr)==0;
    if(switchSoundAvailable) sendAudio(L"setaudio lightSwitch volume to 150",nullptr,0,nullptr);
    else std::cerr<<"Could not open light switch sound\n";
}
void playSwitchSound(){
    if(!switchSoundAvailable) return;
    sendAudio(L"stop lightSwitch",nullptr,0,nullptr);
    sendAudio(L"seek lightSwitch to start",nullptr,0,nullptr);
    sendAudio(L"play lightSwitch",nullptr,0,nullptr);
}
void startMusic(){
    if(sendAudio(L"open \"assets/christmas-carol.mp3\" type mpegvideo alias christmasMusic",nullptr,0,nullptr)!=0){
        std::cerr<<"Could not open background music\n"; return;
    }
    musicAvailable=true;
    sendAudio(L"setaudio christmasMusic volume to 55",nullptr,0,nullptr);
    sendAudio(L"play christmasMusic",nullptr,0,nullptr);
}
void updateMusic(){
    if(!musicAvailable) return;
    wchar_t mode[32]{};
    if(sendAudio(L"status christmasMusic mode",mode,32,nullptr)==0 && wcscmp(mode,L"stopped")==0){
        sendAudio(L"seek christmasMusic to start",nullptr,0,nullptr);
        sendAudio(L"play christmasMusic",nullptr,0,nullptr);
    }
}
void setMusicVolume(bool firstPerson){
    if(musicAvailable) sendAudio(musicMuted ? L"setaudio christmasMusic volume to 0" : firstPerson ? L"setaudio christmasMusic volume to 15" : L"setaudio christmasMusic volume to 55",nullptr,0,nullptr);
}
struct Camera { float yaw=0.72f,pitch=0.28f,distance=16.0f; bool dragging=false; double x=0,y=0; } camera;
SceneState state;
void updateTrainDistanceVolume(){
    if(!trainSoundAvailable || !state.firstPerson) return;
    const glm::vec2 listener(state.snowmanPosition.x+.35f,state.snowmanPosition.z+1.55f);
    float nearest=1000.f;
    for(int car=0;car<Village::TrainCarCount;++car){
        const float angle=state.timeSeconds*Village::TrainAngularSpeed-car*Village::TrainCarSpacing;
        const glm::vec2 position(std::sin(angle)*Village::TrainRadius,Village::PlazaCenterZ+std::cos(angle)*Village::TrainRadius);
        nearest=std::min(nearest,glm::length(listener-position));
    }
    const float proximity=glm::clamp(1.f-nearest/22.f,0.f,1.f);
    const int volume=static_cast<int>(5.f+145.f*proximity*proximity);
    static int previousVolume=-1;
    if(volume==previousVolume) return;
    previousVolume=volume;
    const std::wstring command=L"setaudio trainRunning volume to "+std::to_wstring(volume);
    sendAudio(command.c_str(),nullptr,0,nullptr);
}
glm::vec3 exteriorSnowmanPosition{0.0f};
GLuint program=0; Mesh box,softBox,sphere,cylinder,cone,foliage,ribbon,hemisphere,disk,plazaStones,cabinRoof,winterBase;
GLint sceneModelLocation=-1,sceneColorLocation=-1;
GLuint cabinProgram=0,cabinTextures[6]={0,0,0,0,0,0};
int currentCabin=0;
bool insideCabin=false;
bool musicBoxAvailable=false, musicBoxMode=false;
void startMusicBox(){
    musicBoxAvailable=sendAudio(L"open \"assets/music-box.mp3\" type mpegvideo alias musicBox",nullptr,0,nullptr)==0;
    if(musicBoxAvailable) sendAudio(L"setaudio musicBox volume to 80",nullptr,0,nullptr);
    else std::cerr<<"Could not open music box sound\n";
}
void updateMusicBoxMode(){
    const bool active=state.autoTour && !state.firstPerson && !insideCabin;
    if(active!=musicBoxMode){
        musicBoxMode=active;
        if(active){
            if(musicAvailable) sendAudio(L"pause christmasMusic",nullptr,0,nullptr);
            updateTrainSound(false);updateWindSound(false);updateFireplaceSound(false);
            if(whistleAvailable) sendAudio(L"stop trainWhistle",nullptr,0,nullptr);
            if(switchSoundAvailable) sendAudio(L"stop lightSwitch",nullptr,0,nullptr);
            if(doorSoundAvailable) sendAudio(L"stop cabinDoor",nullptr,0,nullptr);
            if(stoneStepAvailable) sendAudio(L"stop stoneStep",nullptr,0,nullptr);
            if(snowStepAvailable) sendAudio(L"stop snowSteps",nullptr,0,nullptr);
            if(musicBoxAvailable){sendAudio(L"seek musicBox to start",nullptr,0,nullptr);sendAudio(L"play musicBox",nullptr,0,nullptr);}
        }else{
            if(musicBoxAvailable) sendAudio(L"stop musicBox",nullptr,0,nullptr);
            if(musicAvailable) sendAudio(L"resume christmasMusic",nullptr,0,nullptr);
        }
    }
}
void repeatMusicBox(){
    if(!musicBoxMode || !musicBoxAvailable) return;
    wchar_t mode[32]{};
    if(sendAudio(L"status musicBox mode",mode,32,nullptr)==0 && wcscmp(mode,L"stopped")==0){
        sendAudio(L"seek musicBox to start",nullptr,0,nullptr);
        sendAudio(L"play musicBox",nullptr,0,nullptr);
    }
}
void updateStoneSteps(GLFWwindow* window, float dt){
    static glm::vec3 previous=state.snowmanPosition;
    static bool previousView=state.firstPerson;
    static bool stepping=false;
    static bool snowPlaying=false;
    static float snowCheck=0.f;
    static float elapsed=0.f;
    const glm::vec3 current=state.snowmanPosition;
    const bool moving=glm::length(current-previous)>.00001f && previousView==state.firstPerson;
    previous=current; previousView=state.firstPerson;
    const bool walking=glfwGetKey(window,GLFW_KEY_W)==GLFW_PRESS || glfwGetKey(window,GLFW_KEY_A)==GLFW_PRESS ||
                       glfwGetKey(window,GLFW_KEY_S)==GLFW_PRESS || glfwGetKey(window,GLFW_KEY_D)==GLFW_PRESS;
    glm::vec2 position(current.x+.35f,current.z+1.55f);
    if(!state.firstPerson){position/=Village::ExteriorScale;position.y+=Village::PlazaCenterZ;}
    if(!state.firstPerson || musicBoxMode || insideCabin || !moving || !walking || state.jumpHeight>.01f){
        if(stepping && stoneStepAvailable) sendAudio(L"stop stoneStep",nullptr,0,nullptr);
        if(snowPlaying && snowStepAvailable) sendAudio(L"stop snowSteps",nullptr,0,nullptr);
        stepping=false;snowPlaying=false;elapsed=0.f;snowCheck=0.f;return;
    }
    if(!onStonePath(position)){
        if(stepping && stoneStepAvailable) sendAudio(L"stop stoneStep",nullptr,0,nullptr);
        stepping=false;elapsed=0.f;
        if(!snowStepAvailable) return;
        snowCheck+=std::min(dt,.1f);
        if(!snowPlaying || snowCheck>=1.f){
            wchar_t mode[32]{};
            if(!snowPlaying || (sendAudio(L"status snowSteps mode",mode,32,nullptr)==0 && wcscmp(mode,L"stopped")==0)){
                sendAudio(L"seek snowSteps to start",nullptr,0,nullptr);
                sendAudio(L"play snowSteps",nullptr,0,nullptr);
                snowPlaying=true;
            }
            snowCheck=0.f;
        }
        return;
    }
    if(snowPlaying && snowStepAvailable) sendAudio(L"stop snowSteps",nullptr,0,nullptr);
    snowPlaying=false;snowCheck=0.f;
    elapsed+=std::min(dt,.1f);
    if(elapsed>=.32f){playStoneStep();stepping=true;elapsed=0.f;}
}
glm::vec3 cabinPosition(0.f);
float savedYaw=0.f,savedPitch=0.f;
int width=1000,height=720;
glm::mat4 villageTransform(1.0f);
int nearbyCabin(){
    const glm::vec2 position(state.snowmanPosition.x+.35f,state.snowmanPosition.z+1.55f);
    for(int i=0;i<6;++i){
        const float a=6.2831853f*i/6.f;
        const float r=Village::HomeRadius-1.22f;
        const glm::vec2 door(std::sin(a)*r,Village::PlazaCenterZ+std::cos(a)*r);
        if(glm::length(position-door)<1.25f) return i;
    }
    return -1;
}
bool loadCabinImage(const wchar_t* path,GLuint& texture){
    Gdiplus::GdiplusStartupInput input; ULONG_PTR token=0;
    if(Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok) return false;
    bool loaded=false;
    {
        Gdiplus::Bitmap image(path);
        const UINT w=image.GetWidth(),h=image.GetHeight();
        if(image.GetLastStatus()==Gdiplus::Ok && w>=8 && w%4==0 && h%3==0 && w/4==h/3){
            Gdiplus::Rect rect(0,0,static_cast<INT>(w),static_cast<INT>(h));
            Gdiplus::BitmapData data{};
            if(image.LockBits(&rect,Gdiplus::ImageLockModeRead,PixelFormat32bppARGB,&data)==Gdiplus::Ok){
                const UINT size=w/4;
                // Atlas cells: right, left, ceiling, floor, back, fireplace wall.
                const int col[]={2,0,1,1,3,1},row[]={1,1,0,2,1,1};
                std::vector<unsigned char> pixels(static_cast<size_t>(size)*size*4);
                glGenTextures(1,&texture);glBindTexture(GL_TEXTURE_CUBE_MAP,texture);
                for(int face=0;face<6;++face){
                    for(UINT y=0;y<size;++y){
                        // Generated atlas cells include dark guide lines at their edges.
                        // Sample just inside each cell so those guides do not outline the room.
                        const UINT inset=size>12 ? 3 : 0;
                        const UINT sampleY=inset+y*(size-1-2*inset)/(size-1);
                        const auto* srcRow=static_cast<const unsigned char*>(data.Scan0)+static_cast<std::ptrdiff_t>(row[face]*size+sampleY)*data.Stride;
                        for(UINT x=0;x<size;++x){
                            const UINT sampleX=inset+(size-1-x)*(size-1-2*inset)/(size-1);
                            const size_t src=(col[face]*size+sampleX)*4,dst=(static_cast<size_t>(y)*size+x)*4;
                            pixels[dst]=srcRow[src+2];pixels[dst+1]=srcRow[src+1];pixels[dst+2]=srcRow[src];pixels[dst+3]=255;
                        }
                    }
                    glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X+face,0,GL_RGBA8,size,size,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
                }
                glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
                glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
                glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_WRAP_R,GL_CLAMP_TO_EDGE);
                glBindTexture(GL_TEXTURE_CUBE_MAP,0);image.UnlockBits(&data);loaded=true;
            }
        }
    }
    Gdiplus::GdiplusShutdown(token);
    if(!loaded) std::cerr<<"Cannot load cabin cubemap asset\n";
    return loaded;
}
void drawCabinPanorama(const glm::mat4& view,const glm::mat4& projection){
    glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);glUseProgram(cabinProgram);
    const glm::mat4 cabinView=glm::translate(glm::mat4(glm::mat3(view)),-cabinPosition);
    glUniformMatrix4fv(glGetUniformLocation(cabinProgram,"view"),1,GL_FALSE,glm::value_ptr(cabinView));
    glUniformMatrix4fv(glGetUniformLocation(cabinProgram,"projection"),1,GL_FALSE,glm::value_ptr(projection));
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_CUBE_MAP,cabinTextures[currentCabin]);
    glUniform1i(glGetUniformLocation(cabinProgram,"panorama"),0);
    const GLboolean cull=glIsEnabled(GL_CULL_FACE);glDisable(GL_CULL_FACE);
    box.draw();if(cull)glEnable(GL_CULL_FACE);
    glBindTexture(GL_TEXTURE_CUBE_MAP,0);glDepthMask(GL_TRUE);glEnable(GL_DEPTH_TEST);
}
void draw(const Mesh& m,glm::vec3 pos,glm::vec3 scale,glm::vec3 color){glm::mat4 model=glm::translate(villageTransform,pos);model=glm::scale(model,scale);glUniformMatrix4fv(sceneModelLocation,1,GL_FALSE,glm::value_ptr(model));glUniform3fv(sceneColorLocation,1,glm::value_ptr(color));m.draw();}
void drawRotated(const Mesh& m, glm::vec3 pos, glm::vec3 scale, glm::vec3 color, float yaw) {
    glm::mat4 model = glm::translate(villageTransform, pos);
    model = glm::rotate(model, yaw, glm::vec3(0, 1, 0));
    model = glm::scale(model, scale);
    glUniformMatrix4fv(sceneModelLocation, 1, GL_FALSE, glm::value_ptr(model));
    glUniform3fv(sceneColorLocation, 1, glm::value_ptr(color));
    m.draw();
}
void drawLightWire(glm::vec3 from, glm::vec3 to) {
    const glm::vec3 delta=to-from;
    const float length=glm::length(delta);
    if(length<.0001f) return;
    const glm::vec3 direction=delta/length;
    const glm::vec3 up(0,1,0);
    const glm::vec3 axis=glm::cross(up,direction);
    glm::mat4 model=glm::translate(villageTransform,(from+to)*.5f);
    if(glm::length(axis)>.0001f)
        model=glm::rotate(model,std::acos(glm::clamp(glm::dot(up,direction),-1.0f,1.0f)),glm::normalize(axis));
    model=glm::scale(model,glm::vec3(.012f,length,.012f));
    glUniformMatrix4fv(glGetUniformLocation(program,"uModel"),1,GL_FALSE,glm::value_ptr(model));
    glUniform3f(glGetUniformLocation(program,"uColor"),.12f,.16f,.12f);
    cylinder.draw();
}
void keyCallback(GLFWwindow* w,int key,int,int action,int){
    if(key==GLFW_KEY_M && action==GLFW_PRESS){musicMuted=!musicMuted;setMusicVolume(state.firstPerson);return;}
    if(state.firstPerson && !insideCabin && key==GLFW_KEY_L && action==GLFW_PRESS) playSwitchSound();
    if(action==GLFW_PRESS && key==GLFW_KEY_E){
        if(insideCabin){playDoorSound();insideCabin=false;state.firstPersonYaw=savedYaw;state.firstPersonPitch=savedPitch;}
        else if(state.firstPerson && nearbyCabin()>=0 && cabinTextures[nearbyCabin()]){
            playDoorSound();
            currentCabin=nearbyCabin();
            for(int k:{GLFW_KEY_W,GLFW_KEY_A,GLFW_KEY_S,GLFW_KEY_D}) Harim::onKey(state,k,GLFW_RELEASE);
            savedYaw=state.firstPersonYaw;savedPitch=state.firstPersonPitch;
            insideCabin=true;cabinPosition=glm::vec3(0.f);state.firstPersonYaw=-1.5707963f;state.firstPersonPitch=0.f;
        }
        glfwGetCursorPos(w,&camera.x,&camera.y);
        return;
    }
    if(insideCabin){if(key==GLFW_KEY_ESCAPE && action==GLFW_PRESS) glfwSetWindowShouldClose(w,1);return;}
    if(key==GLFW_KEY_ESCAPE&&action==GLFW_PRESS)glfwSetWindowShouldClose(w,1);if(action==GLFW_PRESS){switch(key){case GLFW_KEY_C:state.autoTour=!state.autoTour;break;case GLFW_KEY_1:state.night=false;break;case GLFW_KEY_2:state.night=true;break;case GLFW_KEY_L:state.houseLight=!state.houseLight;break;case GLFW_KEY_N:state.snowEnabled=!state.snowEnabled;break;case GLFW_KEY_T:state.domeVisible=!state.domeVisible;break;case GLFW_KEY_SPACE:break;case GLFW_KEY_V:if(!state.firstPerson){exteriorSnowmanPosition=state.snowmanPosition;state.snowmanPosition=glm::vec3((state.snowmanPosition.x+.35f)/Village::ExteriorScale-.35f,0.0f,(state.snowmanPosition.z+1.55f)/Village::ExteriorScale+Village::PlazaCenterZ-1.55f);state.firstPerson=true;}else{state.firstPerson=false;state.snowmanPosition=glm::vec3((state.snowmanPosition.x+.35f)*Village::ExteriorScale-.35f,0.0f,(state.snowmanPosition.z+1.55f-Village::PlazaCenterZ)*Village::ExteriorScale-1.55f);state.trainCarIndex=-1;state.jumpHeight=state.jumpVelocity=0.0f;}camera.dragging=false;glfwSetInputMode(w,GLFW_CURSOR,state.firstPerson?GLFW_CURSOR_DISABLED:GLFW_CURSOR_NORMAL);glfwGetCursorPos(w,&camera.x,&camera.y);break;case GLFW_KEY_R:Harim::reset(state);Wonwoo::reset(state);state=SceneState{};exteriorSnowmanPosition=glm::vec3(0.0f);camera.dragging=false;glfwSetInputMode(w,GLFW_CURSOR,GLFW_CURSOR_NORMAL);glfwGetCursorPos(w,&camera.x,&camera.y);break;default:break;}}Harim::onKey(state,key,action);Wonwoo::onKey(state,key,action);}
void mouseButton(GLFWwindow* w,int button,int action,int){if(!state.firstPerson && button==GLFW_MOUSE_BUTTON_LEFT){camera.dragging=action==GLFW_PRESS;glfwGetCursorPos(w,&camera.x,&camera.y);}}
void cursor(GLFWwindow*,double x,double y){if(state.firstPerson){state.firstPersonYaw+=float(x-camera.x)*.003f;state.firstPersonPitch=glm::clamp(state.firstPersonPitch-float(y-camera.y)*.003f,-1.35f,1.35f);}else if(camera.dragging){camera.yaw+=float(x-camera.x)*.008f;camera.pitch=glm::clamp(camera.pitch+float(y-camera.y)*.008f,-1.35f,1.35f);}camera.x=x;camera.y=y;}
void scroll(GLFWwindow*,double,double y){camera.distance=glm::clamp(camera.distance-float(y)*.7f,7.0f,30.0f);}
void framebuffer(GLFWwindow*,int w,int h){width=w;height=std::max(1,h);glViewport(0,0,w,height);}
void buildMeshes(){
    box.upload(Geometry::makeBox()); sphere.upload(Geometry::makeUvSphere());
    // Rounded edges share the same outer dimensions as the original box.
    std::vector<Vertex> rounded;
    const float grid[]={-.5f,-.44f,.44f,.5f};
    for(int axis=0;axis<3;++axis) for(int sign:{-1,1}) {
        const int u=(axis+1)%3,v=(axis+2)%3;
        auto point=[&](float a,float b){
            glm::vec3 p(0.f);p[axis]=.5f*sign;p[u]=a;p[v]=b;
            const glm::vec3 core=glm::clamp(p,glm::vec3(-.44f),glm::vec3(.44f));
            const glm::vec3 n=glm::normalize(p-core);
            return Vertex{core+n*.06f,n,{a+.5f,b+.5f}};
        };
        for(int i=0;i<3;++i) for(int j=0;j<3;++j){
            const Vertex a=point(grid[i],grid[j]),b=point(grid[i+1],grid[j]);
            const Vertex c=point(grid[i+1],grid[j+1]),d=point(grid[i],grid[j+1]);
            if(sign>0) rounded.insert(rounded.end(),{a,b,c,a,c,d});
            else rounded.insert(rounded.end(),{a,c,b,a,d,c});
        }
    }
    softBox.upload(rounded);
    cylinder.upload(Geometry::makeCylinder()); cone.upload(Geometry::makeCone(64));
    hemisphere.upload(Geometry::makeHemisphere());
    // Layered silhouettes give evergreen branches an irregular, softer outline.
    std::vector<Vertex> foliageVertices;
    constexpr int treeSegments=48, treeRings=12;
    auto treePoint=[](int segment,int ring){
        const float a=6.2831853f*segment/treeSegments;
        const float t=float(ring)/treeRings;
        const float scallop=1.0f+.055f*std::sin(a*7.f+float(ring)*.7f)+.025f*std::sin(a*13.f);
        const float tier=.92f+.08f*std::cos(t*3.1415926f*8.f);
        const float r=(1.f-t)*scallop*tier;
        const glm::vec3 normal=glm::normalize(glm::vec3(std::cos(a),.48f,std::sin(a)));
        return Vertex{{r*std::cos(a),t-.5f,r*std::sin(a)},normal,{float(segment)/treeSegments,t}};
    };
    for(int j=0;j<treeSegments;++j) for(int k=0;k<treeRings;++k){
        const Vertex a=treePoint(j,k),b=treePoint(j+1,k),c=treePoint(j+1,k+1),d=treePoint(j,k+1);
        foliageVertices.insert(foliageVertices.end(),{a,d,c,a,c,b});
    }
    foliage.upload(foliageVertices);
    // Folded ribbon loops and two tapered hanging tails.
    std::vector<Vertex> ribbonVertices;
    auto ribbonTriangle=[&](glm::vec3 a,glm::vec3 b,glm::vec3 c){
        const glm::vec3 n(0,0,1);
        const Vertex va{a,n,{0,0}},vb{b,n,{1,0}},vc{c,n,{.5f,1}};
        ribbonVertices.insert(ribbonVertices.end(),{va,vb,vc,vc,vb,va});
    };
    for(float side:{-1.f,1.f}){
        const glm::vec3 knot(0,0,.02f),outer(side*.28f,.12f,0),lower(side*.25f,-.10f,0);
        ribbonTriangle(knot,outer,lower);
        ribbonTriangle({side*.025f,-.035f,.015f},{side*.13f,-.07f,0},{side*.17f,-.30f,0});
        ribbonTriangle({side*.025f,-.035f,.015f},{side*.17f,-.30f,0},{side*.04f,-.25f,0});
    }
    ribbon.upload(ribbonVertices);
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
    // Tapered, softly stepped pedestal; each ring is capped by adjoining faces.
    std::vector<Vertex> baseVertices;
    const float ys[]={-2.05f,-1.96f,-1.81f,-.54f,-.39f,-.315f};
    const float radii[]={5.15f,5.23f,5.12f,4.86f,4.94f,4.95f};
    for(int band=0;band<5;++band) for(int i=0;i<slices;++i){
        const float a=6.2831853f*i/slices,b=6.2831853f*(i+1)/slices;
        const float slope=(radii[band]-radii[band+1])/(ys[band+1]-ys[band]);
        auto vertex=[&](float angle,int ring){
            return Vertex{{radii[ring]*std::sin(angle),ys[ring],radii[ring]*std::cos(angle)},
                          glm::normalize(glm::vec3(std::sin(angle),slope,std::cos(angle))),{0,0}};
        };
        const Vertex a0=vertex(a,band),b0=vertex(b,band),a1=vertex(a,band+1),b1=vertex(b,band+1);
        baseVertices.insert(baseVertices.end(),{a0,a1,b1,a0,b1,b0});
    }
    winterBase.upload(baseVertices);
    // Assemble the entire paving surface into a single mesh.
    std::vector<Vertex> stoneVertices;
    const auto stoneBox=Geometry::makeBox();
    constexpr float step=.43f, radius=6.06f;
    for(int z=-14;z<=14;++z) for(int x=-14;x<=14;++x){
        const float px=(x+(z%2?0.5f:0.0f))*step, pz=z*step;
        if(glm::length(glm::vec2(px,pz))>radius-.32f) continue;
        for(auto v:stoneBox){
            v.position=glm::vec3(px,.027f,pz)+v.position*glm::vec3(.40f,.035f,.40f);
            stoneVertices.push_back(v);
        }
    }
    plazaStones.upload(stoneVertices);
    // A solid pitched roof with a ridge running from front to back.
    std::vector<Vertex> roofVertices;
    auto face=[&](glm::vec3 a,glm::vec3 b,glm::vec3 c){
        const glm::vec3 normal=glm::normalize(glm::cross(b-a,c-a));
        roofVertices.push_back({a,normal,{0,0}});roofVertices.push_back({b,normal,{1,0}});roofVertices.push_back({c,normal,{.5f,1}});
    };
    const glm::vec3 lf(-.5f,-.5f,.5f),rf(.5f,-.5f,.5f),tf(0,.5f,.5f);
    const glm::vec3 lb(-.5f,-.5f,-.5f),rb(.5f,-.5f,-.5f),tb(0,.5f,-.5f);
    face(lf,rf,tf);face(rb,lb,tb);
    face(lf,tf,tb);face(lf,tb,lb);
    face(rf,rb,tb);face(rf,tb,tf);
    face(lf,lb,rb);face(lf,rb,rf);
    cabinRoof.upload(roofVertices);
}
void drawWinterTree(float x, float z, float scale) {
    draw(cylinder,{x,.40f*scale,z},{.18f*scale,.8f*scale,.18f*scale},{.30f,.19f,.12f});
    draw(foliage,{x,1.0f*scale,z},{.85f*scale,1.5f*scale,.85f*scale},{.07f,.31f,.18f});
    draw(foliage,{x,1.65f*scale,z},{.62f*scale,1.25f*scale,.62f*scale},{.09f,.39f,.23f});
    draw(cone,{x,2.12f*scale,z},{.40f*scale,.95f*scale,.40f*scale},{.91f,.96f,1.0f});
    draw(foliage,{x,1.34f*scale,z},{.69f*scale,.75f*scale,.69f*scale},{.08f,.35f,.19f});
    draw(foliage,{x,1.83f*scale,z},{.48f*scale,.57f*scale,.48f*scale},{.11f,.40f,.23f});
    for(int i=0;i<9;++i){
        float a=6.2831853f*i/9.0f;
        draw(sphere,{x+std::cos(a)*.53f*scale,1.14f*scale,z+std::sin(a)*.53f*scale},
             {.13f*scale,.045f*scale,.13f*scale},{.88f,.94f,.98f});
    }
}
void drawWinterCabin(float x, float z, float yaw) {
    auto part = [=](const Mesh& mesh, glm::vec3 local, glm::vec3 scale, glm::vec3 color) {
        const float heightScale=1.9f;
        const float widthScale=1.22f;
        local.y*=heightScale;
        local.x*=widthScale;
        local.z*=widthScale;
        scale.y*=heightScale;
        scale.x*=widthScale;
        scale.z*=widthScale;
        const float c = std::cos(yaw), s = std::sin(yaw);
        glm::vec3 rotated(c * local.x + s * local.z, local.y, -s * local.x + c * local.z);
        drawRotated(mesh, glm::vec3(x, 0, z) + rotated, scale, color, yaw);
    };
    const glm::vec3 walls=(x<0)?glm::vec3(.47f,.25f,.17f):glm::vec3(.58f,.37f,.25f);
    const glm::vec3 trim(.23f,.13f,.09f), cream(.87f,.84f,.73f);
    part(softBox,{0,.55f,0},{1.7f,1.1f,1.4f},walls);
    part(cabinRoof,{0,1.43f,0},{2.05f,.72f,1.74f},{.34f,.19f,.15f});
    part(cabinRoof,{0,1.48f,0},{2.10f,.72f,1.79f},{.86f,.93f,.97f});
    part(box,{0,.06f,.04f},{1.78f,.12f,1.46f},{.29f,.23f,.20f});
    // Corner timbers and eaves give the cottage a framed wooden facade.
    for(float side:{-.82f,.82f}){
        part(box,{side,.57f,.71f},{.085f,1.04f,.08f},trim);
        part(box,{side,.57f,-.69f},{.085f,1.04f,.08f},trim);
    }
    part(box,{0,1.10f,.72f},{1.78f,.07f,.09f},trim);
    part(box,{0,1.10f,-.70f},{1.78f,.07f,.09f},trim);
    for(float h:{.24f,.44f,.64f,.84f,1.04f})
        part(box,{0,h,.707f},{1.68f,.025f,.02f},{.34f,.20f,.14f});
    for(float h:{.16f,.31f,.46f,.61f,.76f,.91f,1.06f}) {
        part(box,{-.856f,h,0},{.015f,.018f,1.38f},{.38f,.22f,.14f});
        part(box,{ .856f,h,0},{.015f,.018f,1.38f},{.38f,.22f,.14f});
        part(box,{0,h,-.707f},{1.68f,.018f,.015f},{.38f,.22f,.14f});
    }
    part(box,{0,.22f,.72f},{.34f,.55f,.05f},{.20f,.12f,.08f});
    part(box,{-.20f,.29f,.76f},{.055f,.58f,.06f},cream);
    part(box,{.20f,.29f,.76f},{.055f,.58f,.06f},cream);
    part(box,{0,.59f,.76f},{.45f,.055f,.06f},cream);
    part(sphere,{.11f,.28f,.76f},{.035f,.035f,.035f},{.94f,.70f,.29f});
    part(box,{0,.04f,.83f},{.58f,.08f,.26f},{.55f,.43f,.34f});
    part(box,{0,.01f,.98f},{.75f,.04f,.24f},{.68f,.68f,.65f});
    const glm::vec3 window=state.houseLight?glm::vec3(1.0f,.72f,.30f):glm::vec3(.40f,.58f,.70f);
    part(box,{-.51f,.70f,.73f},{.32f,.30f,.05f},window);
    part(box,{.51f,.70f,.73f},{.32f,.30f,.05f},window);
    for(float xw:{-.51f,.51f}) {
        part(box,{xw,.70f,.715f},{.40f,.39f,.02f},{.22f,.14f,.10f});
        part(box,{xw,.70f,.765f},{.025f,.34f,.02f},{.25f,.16f,.12f});
        part(box,{xw,.70f,.766f},{.36f,.025f,.02f},{.25f,.16f,.12f});
        part(box,{xw,.51f,.77f},{.39f,.05f,.12f},{.91f,.95f,.98f});
        for(float side:{-.24f,.24f}){
            part(box,{xw+side,.70f,.735f},{.08f,.38f,.035f},{.28f,.34f,.25f});
            for(float h:{.58f,.67f,.76f,.85f})
                part(box,{xw+side,h,.76f},{.08f,.015f,.015f},{.48f,.50f,.37f});
        }
        part(box,{xw,.46f,.77f},{.43f,.08f,.14f},{.36f,.20f,.12f});
        for(int j=-2;j<=2;++j)
            part(sphere,{xw+j*.075f,.51f,.79f},{.08f,.06f,.08f},j%2?glm::vec3(.74f,.12f,.12f):glm::vec3(.12f,.36f,.20f));
    }
    for(int i=0;i<9;++i){
        const float px=-.74f+i*.185f;
        const float swag=.035f*std::sin(3.1415926f*(px+.74f)/1.48f);
        part(sphere,{px,1.11f-swag,.78f},{.040f,.040f,.040f},state.houseLight?glm::vec3(1.0f,.72f,.27f):glm::vec3(.45f,.42f,.32f));
        part(sphere,{px,1.075f-swag,.755f},{.075f,.045f,.045f},{.07f,.27f,.15f});
    }
    for(float side:{-.74f,.74f}){
        part(sphere,{side,1.08f,.79f},{.09f,.045f,.035f},{.75f,.08f,.08f});
        part(box,{side,1.03f,.79f},{.025f,.10f,.025f},{.75f,.08f,.08f});
    }
    part(box,{0,.58f,.755f},{.08f,.05f,.03f},{.77f,.56f,.24f});
    // A small evergreen wreath and red bow decorate the entrance.
    for(int i=0;i<10;++i){
        const float a=6.2831853f*i/10.0f;
        part(sphere,{.105f*std::cos(a),.43f+.105f*std::sin(a),.758f},
             {.075f,.075f,.03f},{.07f,.32f,.16f});
    }
    part(box,{0,.32f,.78f},{.10f,.04f,.03f},{.75f,.08f,.08f});
    // Snow-covered entrance canopy and two slim porch posts.
    part(cabinRoof,{0,.91f,.84f},{.70f,.28f,.42f},{.31f,.18f,.12f});
    part(cabinRoof,{0,.95f,.84f},{.74f,.28f,.46f},{.88f,.94f,.97f});
    for(float side:{-.34f,.34f})
        part(box,{side,.37f,1.00f},{.045f,.74f,.045f},trim);
    part(box,{-.58f,1.55f,-.32f},{.24f,.68f,.24f},{.35f,.22f,.16f});
    part(box,{-.58f,1.91f,-.32f},{.31f,.08f,.31f},{.87f,.93f,.96f});
}
void drawLantern(float x, float z) {
    draw(cylinder,{x,.43f,z},{.055f,.86f,.055f},{.22f,.23f,.27f});
    draw(box,{x,.96f,z},{.22f,.26f,.22f},state.houseLight?glm::vec3(1.0f,.78f,.38f):glm::vec3(.50f,.62f,.70f));
    draw(softBox,{x,.80f,z},{.28f,.045f,.28f},{.24f,.23f,.22f});
    for(float dx:{-.12f,.12f}) for(float dz:{-.12f,.12f})
        draw(box,{x+dx,.96f,z+dz},{.025f,.29f,.025f},{.24f,.23f,.22f});
    draw(cone,{x,1.15f,z},{.23f,.15f,.23f},{.24f,.25f,.29f});
    draw(sphere,{x,1.245f,z},{.045f,.06f,.045f},{.55f,.40f,.22f});
    draw(cylinder,{x,.055f,z},{.10f,.11f,.10f},{.24f,.23f,.22f});
    // Evergreen and a red ribbon brighten the existing lamp post.
    for(int i=0;i<8;++i){
        const float a=6.2831853f*i/8.0f;
        draw(sphere,{x+.09f*std::cos(a),.59f,z+.09f*std::sin(a)},
             {.055f,.055f,.055f},{.07f,.29f,.15f});
    }
    draw(sphere,{x,.59f,z+.115f},{.075f,.055f,.04f},{.75f,.08f,.08f});
}
void drawTrainWheel(float x, float y, float z, float yaw) {
    glm::mat4 model = glm::translate(villageTransform, glm::vec3(x,y,z));
    model = glm::rotate(model, yaw, glm::vec3(0,1,0));
    model = glm::rotate(model, 1.5707963f, glm::vec3(1,0,0));
    model = glm::scale(model, glm::vec3(.44f,.09f,.44f));
    glUniformMatrix4fv(glGetUniformLocation(program,"uModel"),1,GL_FALSE,glm::value_ptr(model));
    glUniform3f(glGetUniformLocation(program,"uColor"),.12f,.14f,.17f);
    disk.draw();
}
void drawBench(float x, float z, float yaw) {
    auto part=[&](glm::vec3 local,glm::vec3 size,glm::vec3 color){
        const float c=std::cos(yaw),s=std::sin(yaw);
        drawRotated(softBox,{x+c*local.x+s*local.z,local.y,z-s*local.x+c*local.z},size,color,yaw);
    };
    const glm::vec3 wood(.48f,.27f,.15f), metal(.20f,.22f,.23f);
    for(float z:{-.14f,0.0f,.14f})
        part({0,.23f,z},{1.18f,.08f,.12f},wood);
    for(float h:{.39f,.50f,.61f})
        part({0,h,-.19f},{1.18f,.08f,.07f},wood);
    part({0,.67f,-.19f},{1.20f,.04f,.12f},{.88f,.94f,.97f});
    for(float side:{-.48f,.48f}) {
        part({side,.11f,0},{.08f,.22f,.32f},metal);
        part({side,.44f,-.19f},{.06f,.47f,.06f},metal);
        part({side,.36f,0},{.07f,.05f,.42f},metal);
    }
}
void drawCircularRail(float centerZ) {
    constexpr int Segments = 96;
    constexpr float Radius = Village::TrainRadius;
    const glm::vec3 railColor(.24f,.25f,.27f), tieColor(.34f,.22f,.13f);
    for (int i=0;i<Segments;++i) {
        const float angle = 6.2831853f * i / Segments;
        const float x = std::sin(angle), z = std::cos(angle);
        const float yaw = angle;
        for (float side : {-1.0f,1.0f})
            drawRotated(box,{x*(Radius+side*.36f),.12f,centerZ+z*(Radius+side*.36f)},
                        {6.2831853f*(Radius+side*.36f)/Segments*1.01f,.045f,.075f},railColor,yaw);
        if (i%2==0)
            drawRotated(box,{x*Radius,.075f,centerZ+z*Radius},{.10f,.055f,.92f},tieColor,yaw);
        for (float side : {-1.0f,1.0f})
            drawRotated(box,{x*(Radius+side*.36f),.146f,centerZ+z*(Radius+side*.36f)},
                        {6.2831853f*(Radius+side*.36f)/Segments*1.01f,.012f,.035f},{.52f,.55f,.56f},yaw);
    }
}
void drawTrain(float centerZ, float timeSeconds) {
    constexpr float Radius = Village::TrainRadius;
    constexpr float AngularSpeed = Village::TrainAngularSpeed;
    const float headAngle = timeSeconds * AngularSpeed;
    const glm::vec3 green(.035f,.23f,.18f), darkGreen(.025f,.14f,.12f);
    const glm::vec3 gold(.82f,.62f,.28f), roof(.07f,.25f,.20f), glass(.35f,.57f,.58f);
    for (int car=0;car<Village::TrainCarCount;++car) {
        const float angle = headAngle - car*Village::TrainCarSpacing;
        const float x = std::sin(angle)*Radius, z = centerZ+std::cos(angle)*Radius;
        const float yaw = angle;
        auto part = [&](const Mesh& mesh, glm::vec3 local, glm::vec3 size, glm::vec3 color) {
            const float c=std::cos(yaw),s=std::sin(yaw);
            drawRotated(mesh,{x+c*local.x+s*local.z,local.y,z-s*local.x+c*local.z},size,color,yaw);
        };
        const float half=Village::TrainCarHalfLength;
        part(softBox,{0,.30f,0},{half*2,.16f,.96f},green);
        part(softBox,{0,.20f,0},{half*2+.08f,.10f,1.0f},darkGreen);
        for(float side:{-.485f,.485f}) {
            part(box,{0,.37f,side},{half*1.85f,.035f,.025f},gold);
            part(box,{0,.24f,side},{half*1.85f,.025f,.025f},gold);
        }
        if(car==0){
            part(sphere,{.25f,.65f,0},{.51f,.29f,.35f},green);
            for(float side:{-.33f,.33f})
                part(box,{.25f,.62f,side},{.76f,.035f,.025f},gold);
            part(box,{-.43f,.78f,0},{.50f,.78f,.78f},green);
            part(box,{-.43f,1.18f,0},{.62f,.10f,.90f},roof);
            for(float side:{-.40f,.40f})
                part(box,{-.43f,.88f,side},{.30f,.30f,.02f},glass);
            part(cylinder,{.45f,1.05f,0},{.14f,.45f,.14f},darkGreen);
            part(cylinder,{.45f,1.30f,0},{.20f,.08f,.20f},gold);
            part(box,{half+.03f,.32f,0},{.07f,.16f,.88f},gold);
            part(sphere,{half+.06f,.66f,0},{.18f,.18f,.10f},{1.0f,.83f,.42f});
            for(float side:{-.25f,.25f})
                part(sphere,{half+.025f,.52f,side},{.12f,.12f,.12f},{1.0f,.78f,.38f});
            for(int puff=0;puff<4;++puff){
                const float t=std::fmod(timeSeconds*.45f+puff*.25f,1.0f);
                part(sphere,{.45f-t*.35f,1.38f+t*.9f,0},
                     {.14f+t*.18f,.14f+t*.18f,.14f+t*.18f},{.80f,.86f,.88f});
            }
        } else {
            // The left side has an open middle entrance and a low step.
            part(softBox,{0,2.0f,0},{1.50f,.12f,1.04f},roof);
            part(box,{0,2.07f,0},{1.40f,.025f,.96f},{.81f,.88f,.88f});
            for(float side:{-.50f,.50f})
                part(box,{0,1.97f,side},{1.48f,.035f,.035f},gold);
            for(float side:{-.46f,.46f}) {
                for(float along:{-.66f,.66f})
                    part(box,{along,1.155f,side},{.06f,1.69f,.06f},darkGreen);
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
            part(box,{0,.65f,.36f},{.85f,.32f,.06f},{.43f,.19f,.12f});
            for(float along:{-.38f,.38f})
                part(sphere,{along,.73f,.40f},{.035f,.035f,.025f},gold);
        }
        for (float side : {-1.0f,1.0f}) for (float along : {-.46f,.46f}) {
            const glm::vec3 local(along,.22f,side*.51f);
            const glm::vec3 wheel(x + std::cos(yaw)*local.x + std::sin(yaw)*local.z,
                                  local.y,
                                  z - std::sin(yaw)*local.x + std::cos(yaw)*local.z);
            drawTrainWheel(wheel.x,wheel.y,wheel.z,yaw);
        }
        // Couplers bridge the gaps between the cars while following the bend.
        if(car<Village::TrainCarCount-1){
            const float middle=angle-Village::TrainCarSpacing*.5f;
            const float length=.35f;
            drawRotated(box,{std::sin(middle)*Radius,.19f,centerZ+std::cos(middle)*Radius},
                        {length,.055f,.055f},{.18f,.19f,.18f},middle);
        }
    }
}
void drawInteriorVillage(){
    // A circular snowfield gives the village a finished, snow-globe silhouette.
    if(state.firstPerson) draw(disk,{0,-.45f,0},{34.0f,.18f,34.0f},{.84f,.91f,.98f});
    constexpr float plazaZ = Village::PlazaCenterZ;
    // A circular open square gathers the homes around the village's landmark.
    draw(disk,{0,-.005f,plazaZ},{12.4f,.02f,12.4f},{.76f,.85f,.93f});
    draw(plazaStones,{0,0,plazaZ},{1,1,1},{.57f,.61f,.62f});
    // A ring of paving stones frames the snowy center of the square.
    for(int i=0;i<80;++i){
        const float a=6.2831853f*i/80.0f;
        const float r=5.98f;
        const glm::vec3 color=(i%2==0)?glm::vec3(.57f,.63f,.66f):glm::vec3(.65f,.70f,.72f);
        drawRotated(box,{std::sin(a)*r,.014f,plazaZ+std::cos(a)*r},
                    {.37f,.022f,.30f},color,a);
    }
    constexpr float HomeRadius=Village::HomeRadius;
    for(int i=0;i<6;++i){
        const float angle=6.2831853f*i/6.0f;
        const float x=std::sin(angle)*HomeRadius,z=plazaZ+std::cos(angle)*HomeRadius;
        drawWinterCabin(x,z,angle+3.1415926f);
        // A narrow, continuous stone path joins the square to each doorway.
        const float pathStart=6.08f, pathEnd=8.30f, pathMiddle=(pathStart+pathEnd)*.5f;
        drawRotated(box,{std::sin(angle)*pathMiddle,.012f,plazaZ+std::cos(angle)*pathMiddle},
                    {1.10f,.035f,pathEnd-pathStart},{.43f,.47f,.48f},angle);
        for(int step=0;step<7;++step){
            const float r=pathStart+.17f+step*.31f;
            for(int row=-1;row<=1;++row){
                const float lateral=row*.34f;
                const float px=std::sin(angle)*r+std::cos(angle)*lateral;
                const float pz=plazaZ+std::cos(angle)*r-std::sin(angle)*lateral;
                const glm::vec3 shade=((step+row)&1)?glm::vec3(.65f,.69f,.69f):glm::vec3(.59f,.64f,.65f);
                drawRotated(box,{px,.038f,pz},{.31f,.028f,.28f},shade,angle);
            }
        }
    }

    // One giant evergreen stands at the exact center of the round square.
    constexpr float treeX = 0.0f, treeZ = plazaZ, treeScale = 2.9f;
    const glm::mat4 originalVillageTransform=villageTransform;
    if(!state.firstPerson){
        villageTransform=glm::translate(villageTransform,glm::vec3(treeX,0,treeZ));
        villageTransform=glm::scale(villageTransform,glm::vec3(1.20f,1.35f,1.20f));
        villageTransform=glm::translate(villageTransform,glm::vec3(-treeX,0,-treeZ));
    }
    draw(cylinder,{treeX,.23f,treeZ},{.40f,.46f,.40f},{.26f,.15f,.10f});
    // Layered boughs form a fuller evergreen like the illuminated reference tree.
    for(int layer=0;layer<7;++layer){
        const float t=float(layer)/6.0f;
        draw(foliage,{treeX,.85f+t*4.9f,treeZ},
             {2.35f-t*1.72f,1.55f-t*.48f,2.35f-t*1.72f},
             glm::mix(glm::vec3(.035f,.20f,.12f),glm::vec3(.10f,.37f,.20f),t));
        const float radius=2.35f-t*1.72f, base=.85f+t*4.9f-(1.55f-t*.48f)*.5f;
        draw(disk,{treeX,base+.006f,treeZ},{2.0f*radius,.012f,2.0f*radius},
             glm::mix(glm::vec3(.045f,.21f,.12f),glm::vec3(.10f,.34f,.19f),t));
    }
    auto treeSurfaceRadius=[](float y){
        float radius=0.0f;
        for(int layer=0;layer<7;++layer){
            const float t=float(layer)/6.0f;
            const float cy=.85f+t*4.9f, h=1.55f-t*.48f, r=2.35f-t*1.72f;
            const float base=cy-h*.5f, tip=cy+h*.5f;
            if(y>=base && y<=tip) radius=glm::max(radius,r*(tip-y)/h);
        }
        return glm::max(.02f,radius*.988f);
    };
    const glm::vec3 ornaments[]={{.96f,.16f,.12f},{1.0f,.72f,.18f},{.22f,.55f,.95f},{.88f,.22f,.43f}};
    for (int i = 0; i < 42; ++i) {
        const float t = float(i) / 41.0f;
        const float angle = i*2.399963f;
        const float y = .40f + t * 5.65f;
        const float radius = treeSurfaceRadius(y)+.035f;
        const glm::vec3 center(treeX+std::cos(angle)*radius,y,treeZ+std::sin(angle)*radius);
        const float size=(i%3==0)? .125f:.105f;
        draw(sphere,center,{size,size,size},ornaments[i % 4]);
        draw(cylinder,center+glm::vec3(0,size*.88f,0),{.026f,.035f,.026f},{.88f,.65f,.24f});
        draw(sphere,center+glm::vec3(-size*.35f,size*.35f,size*.76f),
             {size*.20f,size*.27f,size*.10f},{1.f,.94f,.82f});
    }
    // Red velvet bows sit against the branches between the baubles.
    for(int i=0;i<9;++i){
        const float y=.95f+float(i%3)*1.35f;
        const float a=6.2831853f*float(i)/9.f+.35f;
        const float r=treeSurfaceRadius(y)+.045f;
        const glm::vec3 center(treeX+std::cos(a)*r,y,treeZ+std::sin(a)*r);
        const float yaw=1.5707963f-a;
        drawRotated(ribbon,center,{1.f,1.f,1.f},{.72f,.025f,.04f},yaw);
        drawRotated(softBox,center,{.07f,.08f,.05f},{.90f,.56f,.18f},yaw);
    }
    const glm::vec3 lightColors[]={{1.0f,.82f,.38f},{.35f,.78f,1.0f},{1.0f,.42f,.28f}};
    glm::vec3 previousTreeLight(0.f);
    for(int i=0;i<36;++i){
        const float t=float(i)/35.0f, angle=t*12.0f*3.1415926f;
        const float y=.38f+t*5.70f;
        const float radius=treeSurfaceRadius(y)+.025f;
        const glm::vec3 light(treeX+std::cos(angle)*radius,y,treeZ+std::sin(angle)*radius);
        if(i>0) drawLightWire(previousTreeLight,light);
        previousTreeLight=light;
        glUniform1f(glGetUniformLocation(program,"stringBulbEmission"),state.houseLight?1.f:0.f);
        draw(sphere,light,{.065f,.065f,.065f},lightColors[i%3]);
        glUniform1f(glGetUniformLocation(program,"stringBulbEmission"),0.f);
    }
    villageTransform=originalVillageTransform;
    const glm::vec3 presents[]={{.72f,.13f,.12f},{.13f,.43f,.24f},{.94f,.70f,.26f}};
    const float giftRadius=state.firstPerson?Village::InnerGiftRadius:Village::ExteriorGiftRadius;
    for(int i=0;i<6;++i){
        const float a=6.2831853f*i/6.0f;
        draw(softBox,{std::sin(a)*giftRadius,.18f,treeZ+std::cos(a)*giftRadius},
             {.42f,.36f,.42f},presents[i%3]);
        draw(box,{std::sin(a)*giftRadius,.375f,treeZ+std::cos(a)*giftRadius},
             {.46f,.035f,.08f},{.96f,.83f,.55f});
        draw(box,{std::sin(a)*giftRadius,.378f,treeZ+std::cos(a)*giftRadius},
             {.08f,.038f,.46f},{.96f,.83f,.55f});
        const float gx=std::sin(a)*giftRadius,gz=treeZ+std::cos(a)*giftRadius;
        for(float side:{-.212f,.212f}){
            draw(box,{gx+side,.18f,gz},{.012f,.36f,.08f},{.96f,.83f,.55f});
            draw(box,{gx,.18f,gz+side},{.08f,.36f,.012f},{.96f,.83f,.55f});
        }
        draw(sphere,{gx-.07f,.42f,gz},{.12f,.065f,.09f},{.96f,.83f,.55f});
        draw(sphere,{gx+.07f,.42f,gz},{.12f,.065f,.09f},{.96f,.83f,.55f});
    }
    // Six small benches make the broad circular plaza feel like a gathering place.
    for(int i=0;i<6;++i){
        if(i==0) continue;
        const float a=6.2831853f*(i+.5f)/6.0f;
        drawBench(std::sin(a)*Village::BenchRadius,plazaZ+std::cos(a)*Village::BenchRadius,a+3.1415926f);
    }
    // Pairs of lanterns mark the entrances to the open central square.
    for(int i=0;i<6;++i){
        if(i==0) continue;
        const float a=6.2831853f*(i+.5f)/6.0f;
        drawLantern(std::sin(a)*Village::PlazaLampRadius,plazaZ+std::cos(a)*Village::PlazaLampRadius);
    }
    // Festive light strings hang high above the paths between neighbouring homes.
    const glm::vec3 bulbs[]={{1.0f,.74f,.29f},{.95f,.23f,.19f},{.92f,.84f,.56f},{.28f,.65f,.38f}};
    for(int side=0;side<6;++side){
        const float a=6.2831853f*side/6.0f, b=6.2831853f*(side+1)/6.0f;
        const glm::vec2 start(std::sin(a)*8.05f,plazaZ+std::cos(a)*8.05f);
        const glm::vec2 end(std::sin(b)*8.05f,plazaZ+std::cos(b)*8.05f);
        glm::vec3 previous(0.0f);
        for(int i=0;i<=12;++i){
            const float t=float(i)/12.0f;
            const glm::vec2 p=glm::mix(start,end,t);
            const float h=2.65f-.38f*std::sin(3.1415926f*t);
            const glm::vec3 wirePoint(p.x,h+.025f,p.y);
            if(i>0) drawLightWire(previous,wirePoint);
            previous=wirePoint;
            glUniform1f(glGetUniformLocation(program,"stringBulbEmission"),state.houseLight?1.0f:0.0f);
            draw(sphere,{p.x,h,p.y},{.07f,.07f,.07f},bulbs[(i+side)%4]);
            glUniform1f(glGetUniformLocation(program,"stringBulbEmission"),0.0f);
        }
    }

    // A continuous circular railway frames the village and carries a moving train.
    drawCircularRail(plazaZ);
    drawTrain(plazaZ,state.timeSeconds);

    // A simple covered stop sits just inside the near side of the railway.
    const float stationX=Village::StationX, stationZ=Village::StationZ;
    const float stationYaw=Village::StationYaw;
    const float pathStart=6.0f, pathEnd=11.55f;
    const float pathMid=(pathStart+pathEnd)*.5f;
    drawRotated(box,{std::sin(stationYaw)*pathMid,.012f,plazaZ+std::cos(stationYaw)*pathMid},
                {1.10f,.035f,pathEnd-pathStart},{.43f,.47f,.48f},stationYaw);
    for(int i=0;i<18;++i) for(int j=-1;j<=1;++j){
        const float r=pathStart+.17f+i*.31f, side=j*.34f;
        const glm::vec3 shade=((i+j)&1)?glm::vec3(.65f,.69f,.69f):glm::vec3(.59f,.64f,.65f);
        drawRotated(box,{std::sin(stationYaw)*r+std::cos(stationYaw)*side,.038f,
                    plazaZ+std::cos(stationYaw)*r-std::sin(stationYaw)*side},
                    {.31f,.028f,.28f},shade,stationYaw);
    }
    for(float side:{-1.25f,1.25f}) {
        const float r=8.5f;
        drawLantern(std::sin(stationYaw)*r+std::cos(stationYaw)*side,
                    plazaZ+std::cos(stationYaw)*r-std::sin(stationYaw)*side);
    }
    const glm::mat4 beforeStation=villageTransform;
    villageTransform=glm::translate(villageTransform,glm::vec3(stationX,0,stationZ));
    villageTransform=glm::rotate(villageTransform,stationYaw,glm::vec3(0,1,0));
    villageTransform=glm::translate(villageTransform,glm::vec3(-stationX,0,-stationZ));
    draw(softBox,{stationX,.12f,stationZ},{2.5f,.22f,.72f},{.70f,.77f,.81f});
    for(float x:{-1.05f,1.05f}) for(float z:{-.47f,.43f})
        draw(box,{stationX+x,.86f,stationZ+z},{.10f,1.55f,.10f},{.35f,.22f,.15f});
    draw(softBox,{stationX,1.64f,stationZ-.02f},{2.45f,.16f,1.18f},{.44f,.24f,.17f});
    draw(box,{stationX,1.91f,stationZ-.02f},{2.25f,.05f,1.02f},{.88f,.93f,.97f});
    draw(box,{stationX,1.28f,stationZ-.53f},{.92f,.28f,.07f},{.18f,.29f,.38f});
    glm::vec3 previousStationWire(0.0f);
    for(int i=0;i<13;++i){
        const float x=stationX-1.08f+i*.18f;
        const float sag=.10f*std::sin(3.1415926f*i/12.0f);
        const glm::vec3 wirePoint(x,1.605f-sag,stationZ-.64f);
        if(i>0) drawLightWire(previousStationWire,wirePoint);
        previousStationWire=wirePoint;
        draw(sphere,{x,1.58f-sag,stationZ-.64f},{.07f,.07f,.07f},bulbs[i%4]);
    }
    // A wreath is attached to the station sign, above the entrance.
    for(int i=0;i<12;++i){
        const float a=6.2831853f*i/12.0f;
        draw(sphere,{stationX+.14f*std::cos(a),1.29f+.14f*std::sin(a),stationZ-.58f},
             {.075f,.075f,.04f},{.06f,.31f,.15f});
    }
    draw(sphere,{stationX,1.15f,stationZ-.60f},{.09f,.06f,.04f},{.78f,.08f,.08f});
    villageTransform=beforeStation;

    // Lanterns and trees mark the outside edge without closing the open square.
    for (int i=0;i<8;++i) {
        const float angle = 6.2831853f*i/8.0f;
        drawLantern(std::sin(angle)*Village::OuterLampRadius,plazaZ+std::cos(angle)*Village::OuterLampRadius);
        drawWinterTree(std::sin(angle)*Village::OuterTreeRadius,plazaZ+std::cos(angle)*Village::OuterTreeRadius,.62f);
    }
    if(!state.firstPerson) for(int i=1;i<6;++i){
        const float angle=6.2831853f*i/6.0f+Village::ExtraTreeAngleOffset;
        drawWinterTree(std::sin(angle)*Village::ExtraTreeRadius,plazaZ+std::cos(angle)*Village::ExtraTreeRadius,.80f);
    }
}
void drawSnowGlobeBase() {
    const glm::vec3 blue(.24f,.095f,.045f), deepBlue(.12f,.045f,.025f);
    const glm::vec3 silver(.39f,.19f,.095f), white(.96f,.93f,.84f);
    draw(winterBase,{0,0,0},{1,1,1},blue);
    draw(disk,{0,-2.04f,0},{10.30f,.035f,10.30f},deepBlue);
    draw(disk,{0,-.335f,0},{9.92f,.045f,9.92f},deepBlue);
    draw(disk,{0,-.385f,0},{9.96f,.025f,9.96f},silver);
    draw(disk,{0,-1.965f,0},{10.48f,.035f,10.48f},silver);

    // Six-point snowflakes sit on the curved surface, with smaller branch tips.
    for(int i=0;i<10;++i){
        const float around=6.2831853f*i/10.0f;
        const float x=std::sin(around)*5.05f,z=std::cos(around)*5.05f;
        auto stroke=[&](glm::vec2 local,float angle,float length,float thickness){
            glm::mat4 m=glm::translate(villageTransform,glm::vec3(x,-1.18f,z));
            m=glm::rotate(m,around,glm::vec3(0,1,0));
            m=glm::translate(m,glm::vec3(local.x,local.y,-.205f*local.y));
            m=glm::rotate(m,angle,glm::vec3(0,0,1));
            m=glm::scale(m,glm::vec3(length,thickness,.045f));
            glUniformMatrix4fv(glGetUniformLocation(program,"uModel"),1,GL_FALSE,glm::value_ptr(m));
            glUniform3fv(glGetUniformLocation(program,"uColor"),1,glm::value_ptr(white));
            box.draw();
        };
        for(int arm=0;arm<6;++arm){
            const float a=6.2831853f*arm/6.0f;
            const glm::vec2 d(std::cos(a),std::sin(a));
            stroke(d*.23f,a,.46f,.035f);
            for(float distance:{.18f,.30f,.39f}) for(float sign:{-1.0f,1.0f}){
                const float branchAngle=a+sign*.85f;
                const glm::vec2 branch(std::cos(branchAngle),std::sin(branchAngle));
                const float length=distance>.35f?.10f:.15f;
                stroke(d*distance+branch*(length*.5f),branchAngle,length,.023f);
            }
        }
        draw(sphere,{x,-1.18f,z},{.075f,.075f,.075f},white);
    }
}
void renderScene(const glm::mat4& view,const glm::mat4& proj,const glm::vec3& eye){glUseProgram(program);sceneModelLocation=glGetUniformLocation(program,"uModel");sceneColorLocation=glGetUniformLocation(program,"uColor");glUniformMatrix4fv(glGetUniformLocation(program,"uView"),1,GL_FALSE,glm::value_ptr(view));glUniformMatrix4fv(glGetUniformLocation(program,"uProjection"),1,GL_FALSE,glm::value_ptr(proj));glUniform3fv(glGetUniformLocation(program,"uCameraPosition"),1,glm::value_ptr(eye));glUniform3f(glGetUniformLocation(program,"uLightDirection"),-0.4f,-1.0f,-0.3f);glUniform1f(glGetUniformLocation(program,"uAmbient"),state.night?.12f:.35f);glUniform1f(glGetUniformLocation(program,"uAlpha"),1.0f);
 if(state.firstPerson)drawInteriorVillage();
 if(!state.firstPerson){
  draw(disk,{0,-.225f,0},{9.4f,.18f,9.4f},{.84f,.91f,1});
  drawSnowGlobeBase();
  villageTransform=glm::scale(glm::mat4(1.0f),glm::vec3(Village::ExteriorScale));
  villageTransform=glm::translate(villageTransform,glm::vec3(0,0,-Village::PlazaCenterZ));
  drawInteriorVillage();
  villageTransform=glm::mat4(1.0f);
 }
 // Hide the snowman body when the camera is at its eye level.
 if(!state.firstPerson){draw(sphere,state.snowmanPosition+glm::vec3(.35f,.12f,1.55f),{.204f,.165f,.174f},{.94f,.97f,1}); draw(sphere,state.snowmanPosition+glm::vec3(.35f,.273f,1.55f),{.144f,.126f,.129f},{.97f,.99f,1}); draw(sphere,state.snowmanPosition+glm::vec3(.35f,.384f,1.55f),{.096f,.096f,.096f},{.98f,.99f,1}); draw(sphere,state.snowmanPosition+glm::vec3(.32f,.405f,1.635f),{.014f,.014f,.014f},{.025f,.025f,.03f}); draw(sphere,state.snowmanPosition+glm::vec3(.38f,.405f,1.635f),{.014f,.014f,.014f},{.025f,.025f,.03f}); draw(sphere,state.snowmanPosition+glm::vec3(.35f,.377f,1.65f),{.022f,.018f,.055f},{.95f,.35f,.06f}); draw(cylinder,state.snowmanPosition+glm::vec3(.35f,.465f,1.55f),{.13f,.025f,.13f},{.08f,.04f,.045f}); draw(cylinder,state.snowmanPosition+glm::vec3(.35f,.505f,1.55f),{.085f,.07f,.085f},{.08f,.04f,.045f}); draw(sphere,state.snowmanPosition+glm::vec3(.35f,.27f,1.67f),{.018f,.018f,.018f},{.03f,.03f,.04f}); draw(sphere,state.snowmanPosition+glm::vec3(.35f,.18f,1.71f),{.018f,.018f,.018f},{.03f,.03f,.04f}); draw(sphere,state.snowmanPosition+glm::vec3(.35f,.11f,1.72f),{.018f,.018f,.018f},{.03f,.03f,.04f}); draw(disk,state.snowmanPosition+glm::vec3(.35f,.541f,1.55f),{.17f,.008f,.17f},{.08f,.04f,.045f}); draw(disk,state.snowmanPosition+glm::vec3(.35f,.479f,1.55f),{.26f,.008f,.26f},{.08f,.04f,.045f});}
 RenderContext ctx{program,&view,&proj,eye};Wonwoo::render(ctx,state);Harim::render(ctx,state);
}
}
int main(){if(!glfwInit()){std::cerr<<"GLFW init failed\n";return -1;}glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);GLFWwindow* w=glfwCreateWindow(width,height,"SnowDome Base",nullptr,nullptr);if(!w){glfwTerminate();return -1;}glfwMakeContextCurrent(w);glewExperimental=GL_TRUE;if(glewInit()!=GLEW_OK){glfwDestroyWindow(w);glfwTerminate();return -1;}glGetError();glfwSetKeyCallback(w,keyCallback);glfwSetMouseButtonCallback(w,mouseButton);glfwSetCursorPosCallback(w,cursor);glfwSetScrollCallback(w,scroll);glfwSetFramebufferSizeCallback(w,framebuffer);glEnable(GL_DEPTH_TEST);try{program=loadProgram("shaders/scene.vert","shaders/scene.frag");buildMeshes();cabinProgram=loadProgram("shaders/cabin.vert","shaders/cabin.frag");loadCabinImage(L"assets/room-nordic-v3.png",cabinTextures[0]);loadCabinImage(L"assets/room-pink-v3.png",cabinTextures[1]);loadCabinImage(L"assets/room-vintage-v3.png",cabinTextures[2]);loadCabinImage(L"assets/room-bakery-v3.png",cabinTextures[3]);loadCabinImage(L"assets/room-blue-v3.png",cabinTextures[4]);loadCabinImage(L"assets/room-workshop-v3.png",cabinTextures[5]);Harim::initialize(state);Wonwoo::initialize(state);}catch(const std::exception& e){std::cerr<<e.what()<<"\n";glfwTerminate();return -1;}
 startMusic(); startSwitchSound(); startFireplaceSound(); startDoorSound(); startTrainWhistle(); startTrainSound(); startStoneStep(); startSnowSteps(); startWindSound(); startMusicBox(); double whistleElapsed=15.0; double lastMusicCheck=0.0; double lastTrainVolumeCheck=0.0; bool lastMusicView=state.firstPerson; double last=glfwGetTime();while(!glfwWindowShouldClose(w)){double now=glfwGetTime();updateMusicBoxMode();if(now-lastMusicCheck>=1.0){if(musicBoxMode)repeatMusicBox();else{updateMusic();updateFireplaceSound(insideCabin && currentCabin<=2);updateTrainSound(state.firstPerson && !insideCabin);updateWindSound(state.firstPerson && !insideCabin);}lastMusicCheck=now;}if(lastMusicView!=state.firstPerson){lastMusicView=state.firstPerson;setMusicVolume(lastMusicView);if(!state.firstPerson){updateTrainSound(false);updateWindSound(false);if(whistleAvailable)sendAudio(L"stop trainWhistle",nullptr,0,nullptr);if(switchSoundAvailable)sendAudio(L"stop lightSwitch",nullptr,0,nullptr);if(doorSoundAvailable)sendAudio(L"stop cabinDoor",nullptr,0,nullptr);}}state.deltaTime=float(now-last);state.timeSeconds=float(now);last=now;if(state.firstPerson && !insideCabin && !musicBoxMode){whistleElapsed+=state.deltaTime;if(whistleElapsed>=20.0){playTrainWhistle();whistleElapsed=0.0;}}if(!insideCabin){Harim::update(state,state.deltaTime);Wonwoo::update(state,state.deltaTime);}else{
    const glm::vec3 forward(std::cos(state.firstPersonYaw),0.f,std::sin(state.firstPersonYaw));
    const glm::vec3 right(-forward.z,0.f,forward.x);
    glm::vec3 move=forward*float((glfwGetKey(w,GLFW_KEY_W)==GLFW_PRESS)-(glfwGetKey(w,GLFW_KEY_S)==GLFW_PRESS))
                  +right*float((glfwGetKey(w,GLFW_KEY_D)==GLFW_PRESS)-(glfwGetKey(w,GLFW_KEY_A)==GLFW_PRESS));
    if(glm::length(move)>.001f){cabinPosition+=glm::normalize(move)*2.f*glm::min(state.deltaTime,.05f);cabinPosition.x=glm::clamp(cabinPosition.x,-8.f,8.f);cabinPosition.z=glm::clamp(cabinPosition.z,-8.f,8.f);}
}if(state.firstPerson && !insideCabin && now-lastTrainVolumeCheck>=.15){updateTrainDistanceVolume();lastTrainVolumeCheck=now;}updateStoneSteps(w,state.deltaTime);if(state.autoTour && !state.firstPerson)camera.yaw+=state.deltaTime*.25f;glm::vec3 eye{camera.distance*cos(camera.pitch)*sin(camera.yaw),camera.distance*sin(camera.pitch)+1,camera.distance*cos(camera.pitch)*cos(camera.yaw)};glm::vec3 target{0,.3f,0};if(state.firstPerson){eye=state.snowmanPosition+glm::vec3(.35f,.82f+state.jumpHeight,1.55f);target=eye+glm::vec3(std::cos(state.firstPersonPitch)*std::cos(state.firstPersonYaw),std::sin(state.firstPersonPitch),std::cos(state.firstPersonPitch)*std::sin(state.firstPersonYaw));}glm::mat4 view=glm::lookAt(eye,target,{0,1,0}),proj=glm::perspective(glm::radians(insideCabin?90.0f:45.0f),float(width)/height,.1f,100.0f);glClearColor(state.night?.025f:.42f,state.night?.04f:.62f,state.night?.1f:.82f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);if(insideCabin){glfwSetWindowTitle(w,"SnowDome | Cabin: WASD Move / Mouse Look / E Exit");drawCabinPanorama(view,proj);}else{renderScene(view,proj,eye);if(state.firstPerson && nearbyCabin()>=0)glfwSetWindowTitle(w,"SnowDome | E: Enter cabin");}glfwSwapBuffers(w);glfwPollEvents();}if(musicAvailable)sendAudio(L"close christmasMusic",nullptr,0,nullptr);if(switchSoundAvailable)sendAudio(L"close lightSwitch",nullptr,0,nullptr);if(fireplaceAvailable)sendAudio(L"close fireplace",nullptr,0,nullptr);if(doorSoundAvailable)sendAudio(L"close cabinDoor",nullptr,0,nullptr);if(whistleAvailable)sendAudio(L"close trainWhistle",nullptr,0,nullptr);if(trainSoundAvailable)sendAudio(L"close trainRunning",nullptr,0,nullptr);if(stoneStepAvailable)sendAudio(L"close stoneStep",nullptr,0,nullptr);if(snowStepAvailable)sendAudio(L"close snowSteps",nullptr,0,nullptr);if(windAvailable)sendAudio(L"close villageWind",nullptr,0,nullptr);if(musicBoxAvailable)sendAudio(L"close musicBox",nullptr,0,nullptr);Harim::shutdown();glDeleteTextures(6,cabinTextures);if(cabinProgram)glDeleteProgram(cabinProgram);glDeleteProgram(program);glfwDestroyWindow(w);glfwTerminate();return 0;}






