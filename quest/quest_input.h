#pragma once
#include <openxr/openxr.h>
#include <algorithm>
#include <cmath>

struct QuestHands {
    bool ext = false, aim = false;
    XrHandTrackerEXT trackers[2]{};
    PFN_xrDestroyHandTrackerEXT destroy = nullptr;
    PFN_xrLocateHandJointsEXT locate = nullptr;
    bool optical[2]{};

    void init(XrInstance instance, XrSession session) {
        if (!ext || !aim) return;
        PFN_xrCreateHandTrackerEXT create = nullptr;
        auto get = [&](const char *name, auto &fn) {
            return XR_SUCCEEDED(xrGetInstanceProcAddr(instance, name, reinterpret_cast<PFN_xrVoidFunction *>(&fn))) && fn;
        };
        if (!get("xrCreateHandTrackerEXT", create) || !get("xrDestroyHandTrackerEXT", destroy) ||
            !get("xrLocateHandJointsEXT", locate)) return;
        for (int i = 0; i < 2; ++i) {
            XrHandTrackerCreateInfoEXT info{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
            info.hand = i ? XR_HAND_RIGHT_EXT : XR_HAND_LEFT_EXT;
            info.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
            if (XR_FAILED(create(session, &info, &trackers[i]))) trackers[i] = XR_NULL_HANDLE;
        }
    }

    bool sample(int i, XrSpace space, XrTime time, XrSpaceLocation &pose, float &trigger, float &grip) {
        if (!trackers[i]) return false;
        XrHandJointsLocateInfoEXT info{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
        info.baseSpace = space;
        info.time = time;
        XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT]{};
        XrHandTrackingAimStateFB ray{XR_TYPE_HAND_TRACKING_AIM_STATE_FB};
        XrHandJointLocationsEXT result{XR_TYPE_HAND_JOINT_LOCATIONS_EXT};
        result.next = &ray;
        result.jointCount = XR_HAND_JOINT_COUNT_EXT;
        result.jointLocations = joints;
        if (XR_FAILED(locate(trackers[i], &info, &result)) || !result.isActive ||
            !(ray.status & XR_HAND_TRACKING_AIM_VALID_BIT_FB) ||
            (ray.status & XR_HAND_TRACKING_AIM_SYSTEM_GESTURE_BIT_FB)) return false;
        constexpr auto tracked = XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
        auto flags = joints[XR_HAND_JOINT_PALM_EXT].locationFlags;
        if ((flags & tracked) != tracked) return false;
        pose.pose = ray.aimPose;
        pose.locationFlags = flags;
        trigger = ray.pinchStrengthIndex;
        grip = ray.pinchStrengthMiddle;
        return true;
    }

    void close() {
        for (auto &tracker : trackers) {
            if (tracker) destroy(tracker);
            tracker = XR_NULL_HANDLE;
        }
    }
};

struct QuestScreen {
    XrPosef pose{};
    bool placed = false;
    static constexpr float width = 2.4f, height = 1.35f;
    float x = 0, y = 0;
    int owner = -1;
    bool pressed = false;
    XrTime exitStart = 0;

    static XrVector3f forward(XrQuaternionf q) {
        return {-2*(q.x*q.z+q.w*q.y), 2*(q.w*q.x-q.y*q.z), 2*(q.x*q.x+q.y*q.y)-1};
    }

    void place(XrPosef head) {
        auto f = forward(head.orientation);
        if (std::hypot(f.x, f.z) < .1f) return;
        float yaw = std::atan2(-f.x, -f.z);
        pose.orientation = {0, std::sin(yaw/2), 0, std::cos(yaw/2)};
        f = forward(pose.orientation);
        pose.position = {head.position.x + f.x*1.65f, head.position.y - .1f, head.position.z + f.z*1.65f};
        placed = true;
    }

    bool hit(XrPosef ray, float &u, float &v) const {
        auto f = forward(pose.orientation), d = forward(ray.orientation);
        auto p = ray.position;
        p.x -= pose.position.x; p.y -= pose.position.y; p.z -= pose.position.z;
        float dot = d.x*f.x + d.z*f.z;
        if (dot < .05f) return false;
        float t = -(p.x*f.x + p.z*f.z)/dot;
        if (t <= 0) return false;
        u = .5f + ((p.z+t*d.z)*f.x - (p.x+t*d.x)*f.z)/width;
        v = .5f - (p.y+t*d.y)/height;
        return u >= 0 && u <= 1 && v >= 0 && v <= 1;
    }

    bool secondary = false, scrolled = false, gripDown = false, backDown = false;
    float anchor = 0;
    XrTime nextWheel = 0;
    bool locked() const { return pressed || secondary || gripDown; }

    template<class Send> void interact(int i, float u, float v, float primary, float alternate,
                                      bool optical, float stick, XrTime time, Send send) {
        if (locked() && owner != i) return;
        if (secondary) {
            if (alternate < .45f) {
                if (!scrolled) { send(3, x, y); send(4, x, y); }
                secondary = false;
            } else {
                int ticks = int((anchor-v)/.055f);
                if (ticks) {
                    scrolled = true;
                    anchor -= ticks*.055f;
                    send(5, float(std::clamp(ticks,-3,3)), 0);
                }
            }
            return;
        }
        if (!pressed && !gripDown && alternate >= .8f && primary < .8f && optical) {
            move(i,u,v,0,send);
            secondary = true;
            scrolled = false;
            anchor = v;
            return;
        }
        move(i,u,v,gripDown ? 0.f : primary,send);
        bool grip = !optical && !pressed && alternate >= (gripDown ? .45f : .8f);
        if (grip != gripDown) send(grip ? 3 : 4, x, y);
        gripDown = grip;
        if (std::abs(stick) < .35f) nextWheel = 0;
        else if (time >= nextWheel) {
            send(5, stick > 0 ? -1.f : 1.f, 0);
            nextWheel = time + XrTime(220000000 - 150000000*std::abs(stick));
        }
    }

    template<class Send> void release(Send send) {
        if (gripDown) send(4, x, y);
        gripDown = secondary = false;
        nextWheel = 0;
        if (pressed) send(2, x, y);
        owner = -1;
        pressed = false;
    }

    template<class Send> void move(int i, float u, float v, float strength, Send send) {
        float alpha = owner != i ? 1.f : .35f;
        if (pressed && std::abs(u-x)<.005f && std::abs(v-y)<.009f) {
            u = x; v = y;
        }
        x += (u-x)*alpha;
        y += (v-y)*alpha;
        owner = i;
        bool down = strength >= (pressed ? .45f : .8f);
        send(down == pressed ? 1 : down ? 0 : 2, x, y);
        pressed = down;
    }
};

struct QuestGamepad {
    int mask = 0;
    float x[2]{}, y[2]{}, trigger[2]{};

    static float axis(float value) {
        float magnitude = std::clamp((std::abs(value)-.15f)/.85f,0.f,1.f);
        return std::copysign(magnitude,value);
    }

    void hand(int i, bool primary, bool secondary, bool stick, float horizontal, float vertical,
              float pull, float squeeze) {
        if (primary) mask |= 1 << (i ? 0 : 2);
        if (secondary) mask |= 1 << (i ? 1 : 3);
        if (squeeze >= .55f) mask |= 1 << (4+i);
        if (stick) mask |= 1 << (8+i);
        x[i] = axis(horizontal);
        y[i] = -axis(vertical);
        trigger[i] = pull < .04f ? 0.f : std::min(pull,1.f);
    }
};
