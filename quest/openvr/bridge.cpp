#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define OPENVR_INTERFACE_INTERNAL
#include <windows.h>
#include <d3d11.h>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <string>
#include <mutex>
#include <map>
#include <atomic>
#include "openvr.h"
#include "xr_tracking.h"
#include "mailbox.h"
using namespace vr;

static void note(const char *text, int value=0) {
    wchar_t path[MAX_PATH]{};
    if(GetModuleFileNameW(nullptr,path,MAX_PATH)>=MAX_PATH-32)return;
    auto end=wcsrchr(path,L'\\'); if(!end)return;
    wcscpy(end+1,L"QuestBridge.log");
    auto f=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,0,nullptr);
    if(f==INVALID_HANDLE_VALUE)return;
    char line[256]; int n=snprintf(line,sizeof line,"%lu %.160s %d\n",GetTickCount(),text,value);
    DWORD written; WriteFile(f,line,n,&written,nullptr);CloseHandle(f);
}
struct Mapping {
    void *ptr=nullptr;
    ~Mapping(){if(ptr)UnmapViewOfFile(ptr);}
    void *open(const wchar_t* name,DWORD bytes,bool write) {
        if(ptr)return ptr;
        for(auto prefix:{L"\\\\?\\unix\\run\\droiddeck\\",L"Z:\\run\\droiddeck\\"}){
            auto path=std::wstring(prefix)+name;
            auto f=CreateFileW(path.c_str(),GENERIC_READ|(write?GENERIC_WRITE:0),
                FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
            if(f==INVALID_HANDLE_VALUE)continue;
            HANDLE m=GetFileSize(f,nullptr)==bytes?CreateFileMappingW(f,nullptr,write?PAGE_READWRITE:PAGE_READONLY,0,bytes,nullptr):nullptr;
            CloseHandle(f);
            if(!m)continue;
            ptr=MapViewOfFile(m,write?FILE_MAP_WRITE:FILE_MAP_READ,0,0,bytes);
            CloseHandle(m);
            if(ptr){note(write?"stereo mapped":"tracking mapped");break;}
        }
        return ptr;
    }
};
static std::mutex guard;
static Mapping reader,writer;
static thread_local DroidDeckXrTracking tracking{};
static bool sample(){
    std::lock_guard<std::mutex> lock(guard);
    static DWORD retry=0;
    if(!reader.ptr && (int32_t)(GetTickCount()-retry)<0)return false;
    auto p=(DroidDeckXrTracking*)reader.open(L"droiddeck-xr-tracking",sizeof tracking,false);
    if(!p){retry=GetTickCount()+250;return false;}
    for(int i=0;i<4;i++){
        uint32_t seq=__atomic_load_n(&p->seq,__ATOMIC_ACQUIRE);
        if(seq&1)continue;
        DroidDeckXrTracking t=*p;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if(seq!=__atomic_load_n(&p->seq,__ATOMIC_RELAXED))continue;
        if(t.magic!=DROIDDECK_XR_MAGIC||t.version!=1||!t.active){tracking={};return false;}
        tracking=t;return true;
    }
    return false;
}
static HmdMatrix34_t identity(){return {{{1,0,0,0},{0,1,0,0},{0,0,1,0}}};}
static HmdMatrix34_t matrix(const DroidDeckXrPose &p){
    auto [x,y,z,w]=p.orientation;
    auto [a,b,c]=p.position;
    return {{{1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w),a},
             {2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w),b},
             {2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y),c}}};
}
static float ipd(){
    if(!tracking.active)return .064f;
    float sum=0;
    for(int k=0;k<3;k++){
        float d=tracking.eyes[1].pose.position[k]-tracking.eyes[0].pose.position[k];
        sum+=d*d;
    }
    return std::clamp(sqrtf(sum),.05f,.08f);
}
static HmdMatrix34_t relativeEye(int eye){
    auto out=identity();out.m[0][3]=(eye?.5f:-.5f)*ipd();return out;
}
static void raw(int eye,float*l,float*r,float*t,float*b){
    // Unity can query optics on a thread that has never called WaitGetPoses.
    if(!tracking.active)sample();
    auto f=tracking.eyes[eye==1].fov;
    *l=tracking.active?tanf(f[0]):-1;*r=tracking.active?tanf(f[1]):1;
    *t=tracking.active?-tanf(f[2]):-1;*b=tracking.active?-tanf(f[3]):1;
    // Render past the visible edges for rotational timewarp. Use the same
    // tangents in the application and in the OpenXR layer metadata.
    constexpr float border=1.24f;
    *l*=border; *r*=border; *t*=border; *b*=border;
}
static HmdMatrix44_t projection(int eye,float n,float f){
    float l,r,t,b;raw(eye,&l,&r,&t,&b);
    return {{{2/(r-l),0,(r+l)/(r-l),0},{0,2/(b-t),-(b+t)/(b-t),0},
             {0,0,-f/(f-n),-n*f/(f-n)},{0,0,-1,0}}};
}
static TrackedDevicePose_t pose(unsigned id){
    TrackedDevicePose_t out{};
    if(id>2)return out;
    auto &p=id?tracking.hands[id-1].pose:tracking.head;
    out.bDeviceIsConnected=!id||tracking.hands[id-1].active;
    out.bPoseIsValid=out.bDeviceIsConnected && tracking.active && (p.flags&3)==3;
    out.eTrackingResult=out.bPoseIsValid?TrackingResult_Running_OK:TrackingResult_Uninitialized;
    out.mDeviceToAbsoluteTracking=out.bPoseIsValid?matrix(p):identity();
    return out;
}
static void poses(TrackedDevicePose_t *p,unsigned n){if(p)for(unsigned i=0;i<n;i++)p[i]=pose(i);}
static uint32_t property(unsigned id,ETrackedDeviceProperty key,char*buf,unsigned n,ETrackedPropertyError *err){
    const char* s="";bool ok=true;
    switch(key){
        case Prop_TrackingSystemName_String:s="oculus";break;
        case Prop_ManufacturerName_String:s="Meta";break;
        case Prop_ModelNumber_String:s=id?"Oculus Touch":"Quest 3S";break;
        case Prop_SerialNumber_String:s=!id?"PPQT-HMD":id==1?"PPQT-L":"PPQT-R";break;
        case Prop_ControllerType_String:s=id?"oculus_touch":"oculus";break;
        case Prop_RenderModelName_String:s=!id?"generic_hmd":id==1?"oculus_touch_left":"oculus_touch_right";break;
        default:ok=false;
    }
    unsigned len=strlen(s)+1;
    if(err)*err=!ok?TrackedProp_UnknownProperty:n<len?TrackedProp_BufferTooSmall:TrackedProp_Success;
    if(buf&&n){strncpy(buf,s,n);buf[n-1]=0;}
    return ok?len:0;
}
static bool buttons(unsigned id,VRControllerState_t*out,unsigned n){
    if(!id||id>2||!out||n<sizeof(*out))return false;
    auto &h=tracking.hands[id-1];
    *out={};out->unPacketNum=tracking.seq;
    out->rAxis[0]={h.stick[0],h.stick[1]};out->rAxis[1].x=h.trigger;
    auto press=[&](EVRButtonId k,bool on){if(on)out->ulButtonPressed|=1ull<<k;};
    press(k_EButton_SteamVR_Trigger,h.trigger>.5f);press(k_EButton_Grip,h.squeeze>.5f);
    press(k_EButton_A,h.buttons&2);press(k_EButton_ApplicationMenu,h.buttons&4);
    press(k_EButton_SteamVR_Touchpad,h.buttons&1);out->ulButtonTouched=out->ulButtonPressed;
    return h.active;
}
static std::map<uint64_t,std::string> actions;
static EVRInputError handle(const char*name,uint64_t*out){
    if(!name||!out)return VRInputError_InvalidParam;
    std::lock_guard<std::mutex> lock(guard);
    std::string s(name);
    for(char &c:s)c=tolower((unsigned char)c);
    *out=s=="/user/hand/left"?1:s=="/user/hand/right"?2:std::hash<std::string>{}(s)|4;
    actions[*out]=s;return VRInputError_None;
}
static EVRInputError inputPose(InputPoseActionData_t *out,unsigned n,uint64_t device){
    if(!out||n<sizeof(*out))return VRInputError_InvalidParam;
    *out={};out->activeOrigin=device==1?1:2;out->pose=pose((unsigned)out->activeOrigin);
    out->bActive=out->pose.bPoseIsValid;return VRInputError_None;
}
static EVRInputError digital(uint64_t a,InputDigitalActionData_t*out,unsigned n,uint64_t device){
    if(!out||n<sizeof(*out))return VRInputError_InvalidParam;
    std::lock_guard<std::mutex> lock(guard);
    static std::map<std::pair<uint64_t,uint64_t>,bool> previous;
    auto &s=actions[a];auto &h=tracking.hands[device==1?0:1];
    *out={};out->activeOrigin=device==1?1:2;
    auto has=[&](const char* q){return s.find(q)!=std::string::npos;};
    out->bActive=has("headsetonhead")?tracking.active:h.active;
    if(out->bActive)out->bState=has("headsetonhead")|| (has("turnleft")?h.stick[0]<-.65f:has("turnright")?h.stick[0]>.65f:
        has("grab")?h.squeeze>.5f:has("teleport")?!!(h.buttons&1):has("interact")?h.trigger>.5f:!!(h.buttons&2));
    auto &prior=previous[{a,device}];out->bChanged=prior!=out->bState;prior=out->bState;
    return VRInputError_None;
}
static EVRInputError analog(uint64_t a,InputAnalogActionData_t*out,unsigned n,uint64_t device){
    if(!out||n<sizeof(*out))return VRInputError_InvalidParam;
    std::lock_guard<std::mutex> lock(guard);
    auto &h=tracking.hands[device==1?0:1];auto &s=actions[a];
    *out={};out->activeOrigin=device==1?1:2;out->bActive=h.active;
    if(s.find("interact")!=std::string::npos||s.find("trigger")!=std::string::npos)out->x=h.trigger;
    else if(s.find("grab")!=std::string::npos)out->x=h.squeeze;
    else{out->x=h.stick[0];out->y=h.stick[1];}
    return VRInputError_None;
}
// The render thread can differ from Unity's input thread.
static DroidDeckXrTracking renderPose{};
static std::mutex poseLock;
static void waitPose(){
    sample();
    std::lock_guard<std::mutex> lock(poseLock);
    renderPose=tracking;
}
// Keep native bridge resolution to preserve detail on standalone Quest.
static constexpr unsigned QuestRenderEye=QuestEye;
#include "submit.h"
#include "generated.inc"
#define API extern "C" __declspec(dllexport)
static std::atomic<uint32_t> token{1};
API uint32_t VR_InitInternal2(EVRInitError*err,EVRApplicationType type,const char*){
    note("init",type);sample();if(err)*err=VRInitError_None;return ++token;
}
API uint32_t VR_InitInternal(EVRInitError*err,EVRApplicationType type){return VR_InitInternal2(err,type,nullptr);}
API void VR_ShutdownInternal(){++token;note("shutdown");}
API bool VR_IsHmdPresent(){return true;}
API bool VR_IsRuntimeInstalled(){return true;}
API uint32_t VR_GetInitToken(){return token.load();}
API bool VR_IsInterfaceVersionValid(const char*s){return lookup(s)!=nullptr;}
API void *VR_GetGenericInterface(const char*s,EVRInitError*err){
    void *p=lookup(s);if(err)*err=p?VRInitError_None:VRInitError_Init_InterfaceNotFound;
    static std::atomic<unsigned> count{};if(count++<64)note(s?s:"null",!!p);
    return p;
}
API const char* VR_GetVRInitErrorAsSymbol(EVRInitError e){return e?"VRInitError_Init_InterfaceNotFound":"VRInitError_None";}
API const char* VR_GetVRInitErrorAsEnglishDescription(EVRInitError e){return e?"Unsupported Quest bridge interface":"OK";}
API const char* VR_GetStringForHmdError(EVRInitError e){return VR_GetVRInitErrorAsEnglishDescription(e);}
API bool VR_GetRuntimePath(char*buf,uint32_t n,uint32_t*size){if(size)*size=4;if(n<4||!buf)return false;memcpy(buf,"Z:\\",4);return true;}
namespace vr {
extern "C" __declspec(dllexport) IVRHeadsetView* VR_CALLTYPE VRHeadsetView(){return static_cast<IVRHeadsetView*>(ProxyIVRHeadsetView::winObject());}
}
API const char* VR_RuntimePath(){return "Z:\\";}
