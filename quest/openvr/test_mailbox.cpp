#include "mailbox.h"
#include "xr_frame_math.h"
#include <cassert>
int main(){
    QuestMailbox box{};
    for(unsigned i=0;i<QuestSlotCount;++i)questSlot(&box,i).header.frame_id=i+1;
    for(unsigned i=0;i<QuestSlotCount;++i)assert(questSlot(&box,i).header.frame_id==i+1);
    assert(!box.seq && !box.header.frame_id);
    auto& h=box.header;
    h={DROIDDECK_XR_FRAME_MAGIC,1,1280,640,1,1,QuestBytes,DROIDDECK_XR_COLOR_SRGB_RGBA8};
    for(int i=0;i<2;++i){
        for(int j=0;j<3;++j)h.eye_pose[i][j][j]=1;
        h.eye_pose[i][0][3]=i?.032f:-.032f;
        h.projection[i][0][0]=h.projection[i][1][1]=1;
        h.projection[i][3][2]=-1;
    }
    assert(xr_frame_valid(h));
    auto l=xr_frame_view(h,0),r=xr_frame_view(h,1);
    assert(l.position[0]<0 && r.position[0]>0 && l.fov[2]>0 && r.fov[3]<0);
    h.width=1279;assert(!xr_frame_valid(h));
}
