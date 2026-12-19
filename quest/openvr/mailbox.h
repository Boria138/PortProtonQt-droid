#pragma once
#include "xr_frame.h"

// One producer, one OpenXR consumer. The sequence is odd while writing.
// The consumer copies before validating, so no renderer holds a shared pointer.
constexpr unsigned QuestEye = 640;
constexpr unsigned QuestBytes = 2 * QuestEye * QuestEye * 4;
struct QuestMailbox {
    uint32_t seq, reserved;
    DroidDeckXrFrameHeader header;
    unsigned char rgba[QuestBytes];
};
static_assert(sizeof(QuestMailbox) == 272 + QuestBytes);

// When the GPU transport owns the mailbox, only metadata crosses the CPU.
// The Android consumer still uses seq exclusively for CPU fallback.
struct alignas(8) QuestGpuSlot {
    uint32_t owned, padding;
    DroidDeckXrFrameHeader header;
};
constexpr unsigned QuestSlotCount = 3;
inline QuestGpuSlot &questSlot(QuestMailbox *box, unsigned i) {
    return reinterpret_cast<QuestGpuSlot *>(box->rgba)[i];
}
static_assert(sizeof(QuestGpuSlot) == 272 && sizeof(QuestGpuSlot) * QuestSlotCount < QuestBytes);
