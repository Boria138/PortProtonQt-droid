#include "quest_input.h"
#include <cassert>
#include <vector>

static bool tracked = true, systemGesture = false;
static XrResult XRAPI_PTR sample(XrHandTrackerEXT, const XrHandJointsLocateInfoEXT *, XrHandJointLocationsEXT *result) {
    auto *ray = static_cast<XrHandTrackingAimStateFB *>(result->next);
    ray->status = XR_HAND_TRACKING_AIM_VALID_BIT_FB;
    if (systemGesture) ray->status |= XR_HAND_TRACKING_AIM_SYSTEM_GESTURE_BIT_FB;
    ray->pinchStrengthIndex = .89f;
    ray->pinchStrengthMiddle = .23f;
    result->isActive = true;
    if (tracked) result->jointLocations[XR_HAND_JOINT_PALM_EXT].locationFlags =
        XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
    return XR_SUCCESS;
}

int main() {
    QuestGamepad game;
    game.hand(0,true,false,true,.1f,1.f,.7f,.8f);
    assert(game.mask==((1<<2)|(1<<4)|(1<<8)));
    assert(game.x[0]==0 && game.y[0]==-1 && game.trigger[0]==.7f);
    game.hand(1,false,true,false,-1,-1,.02f,0);
    assert(game.mask==((1<<1)|(1<<2)|(1<<4)|(1<<8)));
    assert(game.x[1]==-1 && game.y[1]==1 && game.trigger[1]==0);
    QuestGamepad other;
    other.hand(0,false,true,false,0,0,0,0);
    other.hand(1,true,false,true,0,0,1,1);
    assert(other.mask==((1<<0)|(1<<3)|(1<<5)|(1<<9)));
    assert(QuestGamepad{}.mask==0 && QuestGamepad{}.trigger[1]==0);
    QuestScreen s;
    XrPosef head{{0,0,0,1},{0,1.6f,0}};
    s.place(head);
    float x,y;
    head.position.y -= .1f;
    assert(s.hit(head,x,y) && std::abs(x-.5f)<.001f && std::abs(y-.5f)<.001f);
    head.position.x = 1.21f;
    assert(!s.hit(head,x,y));
    head.position.x = -.6f;
    assert(s.hit(head,x,y) && std::abs(x-.25f)<.001f);
    head.orientation = {0,1,0,0};
    assert(!s.hit(head,x,y));
    head.orientation = {0,.7071068f,0,.7071068f};
    s.place(head);
    assert(s.hit(head,x,y) && std::abs(x-.5f)<.001f);
    std::vector<int> events;
    auto send = [&](int a,float,float){ events.push_back(a); };
    for (float strength : {.2f,.81f,.7f,.5f,.3f,.9f}) s.move(1,x,y,strength,send);
    s.release(send); s.release(send);
    assert((events == std::vector<int>{1,0,1,1,2,0,2}));
    assert(s.owner == -1 && !s.pressed);
    events.clear();
    int wheel = 0;
    auto input = [&](int i,float v,float trigger,float grip,bool optical,float axis=0.f){
        s.interact(i,.5f,v,trigger,grip,optical,axis,1234567,[&](int a,float u,float){
            events.push_back(a);
            if(a==5) wheel += int(u);
        });
    };
    input(1,.5f,0,1,true);
    input(0,.3f,1,0,true);
    input(1,.5f,0,0,true);
    assert((events == std::vector<int>{1,3,4}));
    events.clear();
    input(1,.5f,0,1,true);
    input(1,.38f,0,1,true);
    input(1,.38f,0,0,true);
    assert((events == std::vector<int>{1,5}) && wheel==2);
    events.clear();
    input(0,.5f,0,.9f,false);
    s.release(send);
    assert((events == std::vector<int>{1,3,4}) && !s.locked());
    events.clear();
    input(1,.5f,0,0,false,1);
    input(1,.5f,0,0,false,1);
    assert((events == std::vector<int>{1,5,1}) && wheel==1);
    QuestHands hands;
    XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
    float trigger=0, grip=0;
    auto read = [&]{ return hands.sample(0,XR_NULL_HANDLE,1,loc,trigger,grip); };
    assert(!read());
    hands.trackers[0] = (XrHandTrackerEXT)1;
    hands.locate = sample;
    assert(read() && trigger == .89f && grip == .23f);
    systemGesture = true;
    assert(!read());
    systemGesture = false;
    tracked = false;
    assert(!read());
}
