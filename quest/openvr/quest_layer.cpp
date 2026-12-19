// Optional Linux Vulkan layer for the OpenVR bridge. The app creates one
// private 1280x643 transfer target. Only that image participates in capture.
#define VK_NO_PROTOTYPES
#include "mailbox.h"
#include "xr_gpu_channel.h"
#include <array>
#include <cstdio>
#include <map>
#include <memory>
#include <vulkan/vk_layer.h>

namespace {
void trace(const char *msg) {
    const char *path = getenv("PPQT_XR_LOG");
    if (path)
        if (FILE *f = fopen(path, "a")) {
            fprintf(f, "%d %s\n", getpid(), msg);
            fclose(f);
        }
}
PFN_vkGetInstanceProcAddr nextInstance;
PFN_GetPhysicalDeviceProcAddr nextPhysical;
PFN_vkVoidFunction VKAPI_CALL physical(VkInstance in, const char *name) {
    return nextPhysical ? nextPhysical(in, name) : nextInstance(in, name);
}
VkInstance instance;
std::mutex lock;
template <class T> void *key(T h) { return *reinterpret_cast<void **>(h); }
struct Device {
    VkDevice dev{};
    PFN_vkGetDeviceProcAddr next{};
    VkImage marker{};
    struct Slot {
        VkBuffer buffer{};
        VkDeviceMemory memory{};
        VkEvent done{};
        std::atomic<bool> pending{false};
        int eyes = 0;
    } slots[QuestSlotCount];
    static_assert(QuestSlotCount == XR_GPU_SLOTS);
    QuestMailbox *box{};
    XrGpuSender sender;
    std::thread worker;
    std::atomic<bool> stop{false};
    bool enabled = false;
#define FN(n) reinterpret_cast<PFN_vk##n>(next(dev, "vk" #n))
    void state(unsigned s) { __atomic_store_n(&box->reserved, s, __ATOMIC_RELEASE); }
    void closePool() {
        stop = true;
        if (worker.joinable())
            worker.join();
        if (box) {
            state(0);
            munmap(box, sizeof(*box));
            box = nullptr;
        }
        sender.Close();
        for (auto &slot : slots) {
            auto &[buffer, memory, done, pending, eyes] = slot;
            if (done)
                FN(DestroyEvent)(dev, done, nullptr);
            if (buffer)
                FN(DestroyBuffer)(dev, buffer, nullptr);
            if (memory)
                FN(FreeMemory)(dev, memory, nullptr);
            done = {};
            buffer = {};
            memory = {};
            marker = {};
            eyes = 0;
            pending = false;
        }
    }
    bool openPool() {
        int fd = open("/run/droiddeck/ppqt-stereo", O_RDWR | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0)
            return false;
        struct stat st{};
        bool ok = !fstat(fd, &st) && st.st_size == sizeof(QuestMailbox);
        void *p =
            ok ? mmap(nullptr, sizeof(QuestMailbox), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
        close(fd);
        if (p == MAP_FAILED)
            return false;
        box = static_cast<QuestMailbox *>(p);
        if (__atomic_load_n(&box->reserved, __ATOMIC_ACQUIRE) != 0x51520001) {
            munmap(box, sizeof(*box));
            box = nullptr;
            return false;
        }
        if (!enabled)
            return false;
        XrGpuPoolInfo info;
        std::array<int, XR_GPU_SLOTS> fds{};
        if (!sender.Connect("/run/droiddeck/" DROIDDECK_XR_GPU_SOCKET, QuestEye * 2, QuestEye, info, fds))
            return false;
        bool imported = true;
        for (unsigned i = 0; i < fds.size(); ++i) {
            if (imported)
                imported = import(slots[i], fds[i], info.sizes[i]);
            if (fds[i] >= 0)
                ::close(fds[i]);
            __atomic_store_n(&questSlot(box, i).owned, 0u, __ATOMIC_RELEASE);
        }
        if (!imported)
            return false;
        stop = false;
        worker = std::thread([this] {
            unsigned i = 0;
            while (!stop) {
                Slot &slot = slots[i];
                if (!slot.pending || FN(GetEventStatus)(dev, slot.done) != VK_EVENT_SET) {
                    usleep(600);
                    continue;
                }
                auto &meta = questSlot(box, i);
                DroidDeckXrFrameHeader h = meta.header;
                auto ready = xr_frame_now();
                if (h.frame_id % 36 == 1) {
                    char report[128];
                    snprintf(report, sizeof report, "frame=%llu poseToGPUms=%lld",
                             (unsigned long long)h.frame_id, (long long)((ready - h.captured_ns) / 1000000));
                    trace(report);
                }
                h.captured_ns = ready;
                if (!sender.Send(h, i) || FN(ResetEvent)(dev, slot.done) != VK_SUCCESS) {
                    state(0);
                    break;
                }
                slot.pending = false;
                __atomic_store_n(&meta.owned, 0u, __ATOMIC_RELEASE);
                i = (i + 1) % QuestSlotCount;
            }
        });
        trace("imported");
        state(0x51520002);
        return true;
    }
    bool import(Slot &slot, int &fd, uint64_t size) {
        auto &[buffer, memory, done, pending, eyes] = slot;
        auto props = FN(GetMemoryFdPropertiesKHR);
        if (!props)
            return false;
        VkExternalMemoryBufferCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO};
        ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        b.pNext = &ext;
        b.size = QuestBytes;
        b.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if (FN(CreateBuffer)(dev, &b, nullptr, &buffer))
            return false;
        VkMemoryRequirements req{};
        FN(GetBufferMemoryRequirements)(dev, buffer, &req);
        VkMemoryFdPropertiesKHR fp{VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
        if (req.size > size || props(dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, fd, &fp))
            return false;
        unsigned types = fp.memoryTypeBits & req.memoryTypeBits;
        if (!types)
            return false;
        VkImportMemoryFdInfoKHR imp{VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR};
        imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        imp.fd = fd;
        VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        a.pNext = &imp;
        a.allocationSize = size;
        a.memoryTypeIndex = __builtin_ctz(types);
        if (FN(AllocateMemory)(dev, &a, nullptr, &memory))
            return false;
        fd = -1;
        if (FN(BindBufferMemory)(dev, buffer, memory, 0))
            return false;
        VkEventCreateInfo e{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
        return FN(CreateEvent)(dev, &e, nullptr, &done) == VK_SUCCESS;
    }
    template <class Region>
    void copy(VkCommandBuffer cmd, VkImage src, VkImageLayout layout, const Region &r) {
        if (!box || r.dstOffset.y < 1 || r.dstOffset.y > int(QuestSlotCount))
            return;
        unsigned index = r.dstOffset.y - 1;
        auto &[buffer, memory, done, pending, eyes] = slots[index];
        if (pending || __atomic_load_n(&box->reserved, __ATOMIC_ACQUIRE) != 0x51520002 ||
            !__atomic_load_n(&questSlot(box, index).owned, __ATOMIC_ACQUIRE) || r.extent.width != QuestEye ||
            r.extent.height != QuestEye || r.srcSubresource.layerCount != 1 ||
            (r.dstOffset.x != 0 && r.dstOffset.x != QuestEye))
            return;
        VkBufferMemoryBarrier b{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        b.buffer = buffer;
        b.size = VK_WHOLE_SIZE;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_FOREIGN_EXT;
        b.dstQueueFamilyIndex = family;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        if (!eyes)
            FN(CmdPipelineBarrier)(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                                   0, nullptr, 1, &b, 0, nullptr);
        VkBufferImageCopy c{};
        c.bufferOffset = r.dstOffset.x * 4;
        c.bufferRowLength = QuestEye * 2;
        c.imageSubresource = r.srcSubresource;
        c.imageOffset = r.srcOffset;
        c.imageExtent = r.extent;
        FN(CmdCopyImageToBuffer)(cmd, src, layout, buffer, 1, &c);
        eyes |= r.dstOffset.x ? 2 : 1;
        if (eyes == 3) {
            eyes = 0;
            std::swap(b.srcQueueFamilyIndex, b.dstQueueFamilyIndex);
            std::swap(b.srcAccessMask, b.dstAccessMask);
            FN(CmdPipelineBarrier)(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                   0, 0, nullptr, 1, &b, 0, nullptr);
            FN(CmdSetEvent)(cmd, done, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
            pending = true;
        }
    }
    unsigned family = 0;
};
std::map<void *, std::unique_ptr<Device>> devices;
PFN_vkVoidFunction VKAPI_CALL gdpa(VkDevice, const char *);
PFN_vkVoidFunction VKAPI_CALL gipa(VkInstance, const char *);
VkResult VKAPI_CALL makeInstance(const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *a,
                                 VkInstance *out) {
    auto l = (VkLayerInstanceCreateInfo *)ci->pNext;
    while (l &&
           (l->sType != VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO || l->function != VK_LAYER_LINK_INFO))
        l = (VkLayerInstanceCreateInfo *)l->pNext;
    if (!l)
        return VK_ERROR_INITIALIZATION_FAILED;
    trace("instance");
    nextPhysical = l->u.pLayerInfo->pfnNextGetPhysicalDeviceProcAddr;
    nextInstance = l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    auto res = ((PFN_vkCreateInstance)nextInstance(nullptr, "vkCreateInstance"))(ci, a, out);
    if (!res)
        instance = *out;
    return res;
}
VkResult VKAPI_CALL makeDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci,
                               const VkAllocationCallbacks *a, VkDevice *out) {
    auto l = (VkLayerDeviceCreateInfo *)ci->pNext;
    while (l &&
           (l->sType != VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO || l->function != VK_LAYER_LINK_INFO))
        l = (VkLayerDeviceCreateInfo *)l->pNext;
    if (!l)
        return VK_ERROR_INITIALIZATION_FAILED;
    auto next = l->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    auto get = l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    auto create = (PFN_vkCreateDevice)get(instance, "vkCreateDevice");
    std::vector<const char *> names(ci->ppEnabledExtensionNames,
                                    ci->ppEnabledExtensionNames + ci->enabledExtensionCount);
    auto enumerate =
        (PFN_vkEnumerateDeviceExtensionProperties)get(instance, "vkEnumerateDeviceExtensionProperties");
    uint32_t count = 0;
    enumerate(pd, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> ex(count);
    enumerate(pd, nullptr, &count, ex.data());
    bool enabled = true;
    for (auto name :
         {"VK_EXT_external_memory_dma_buf", "VK_KHR_external_memory_fd", "VK_EXT_queue_family_foreign"}) {
        bool known = false, available = false;
        for (auto n : names)
            known |= !strcmp(name, n);
        for (auto &e : ex)
            available |= !strcmp(name, e.extensionName);
        if (!known && available)
            names.push_back(name);
        enabled &= known || available;
    }
    VkDeviceCreateInfo c = *ci;
    c.ppEnabledExtensionNames = names.data();
    c.enabledExtensionCount = names.size();
    trace(enabled ? "device external" : "device missing extensions");
    auto result = create(pd, enabled ? &c : ci, a, out);
    if (!result) {
        auto d = std::make_unique<Device>();
        d->dev = *out;
        d->next = next;
        d->enabled = enabled;
        d->family = ci->pQueueCreateInfos[0].queueFamilyIndex;
        std::lock_guard<std::mutex> g(lock);
        devices[key(*out)] = std::move(d);
    }
    return result;
}
void VKAPI_CALL destroy(VkDevice dev, const VkAllocationCallbacks *a) {
    std::unique_ptr<Device> d;
    {
        std::lock_guard<std::mutex> g(lock);
        d = std::move(devices.at(key(dev)));
        devices.erase(key(dev));
    }
    auto next = d->next;
    d->closePool();
    FN(DestroyDevice)(dev, a);
}
VkResult VKAPI_CALL image(VkDevice dev, const VkImageCreateInfo *ci, const VkAllocationCallbacks *a,
                          VkImage *out) {
    std::lock_guard<std::mutex> g(lock);
    auto &d = *devices.at(key(dev));
    auto next = d.next;
    auto result = FN(CreateImage)(dev, ci, a, out);
    if (!result && !d.marker && ci->extent.width == QuestEye * 2 && ci->extent.height == QuestEye + 3) {
        trace("marker");
        if (d.openPool())
            d.marker = *out;
        else
            d.closePool();
    }
    return result;
}
void VKAPI_CALL drop(VkDevice dev, VkImage img, const VkAllocationCallbacks *a) {
    std::lock_guard<std::mutex> g(lock);
    auto &d = *devices.at(key(dev));
    auto next = d.next;
    if (d.marker && img == d.marker)
        d.closePool();
    FN(DestroyImage)(dev, img, a);
}
void VKAPI_CALL copy1(VkCommandBuffer cmd, VkImage s, VkImageLayout sl, VkImage dst, VkImageLayout dl,
                      uint32_t n, const VkImageCopy *r) {
    std::lock_guard<std::mutex> g(lock);
    auto &d = *devices.at(key(cmd));
    auto next = d.next;
    auto dev = d.dev;
    if (dst != d.marker)
        FN(CmdCopyImage)(cmd, s, sl, dst, dl, n, r);
    if (dst == d.marker)
        for (unsigned i = 0; i < n; i++)
            d.copy(cmd, s, sl, r[i]);
}
template <bool khr> void VKAPI_CALL copy2(VkCommandBuffer cmd, const VkCopyImageInfo2 *info) {
    std::lock_guard<std::mutex> g(lock);
    auto &d = *devices.at(key(cmd));
    auto next = d.next;
    auto dev = d.dev;
    if (info->dstImage != d.marker)
        (khr ? FN(CmdCopyImage2KHR) : FN(CmdCopyImage2))(cmd, info);
    if (info->dstImage == d.marker)
        for (unsigned i = 0; i < info->regionCount; i++)
            d.copy(cmd, info->srcImage, info->srcImageLayout, info->pRegions[i]);
}
#define HOOK(n, f)                                                                                           \
    if (!strcmp(name, "vk" #n))                                                                              \
    return (PFN_vkVoidFunction)f
PFN_vkVoidFunction hooks(const char *name) {
    HOOK(GetDeviceProcAddr, gdpa);
    HOOK(DestroyDevice, destroy);
    HOOK(CreateImage, image);
    HOOK(DestroyImage, drop);
    HOOK(CmdCopyImage, copy1);
    HOOK(CmdCopyImage2, copy2<false>);
    HOOK(CmdCopyImage2KHR, copy2<true>);
    return nullptr;
}
PFN_vkVoidFunction VKAPI_CALL gdpa(VkDevice dev, const char *name) {
    std::lock_guard<std::mutex> g(lock);
    auto f = devices.at(key(dev))->next(dev, name);
    auto h = hooks(name);
    return f && h ? h : f;
}
PFN_vkVoidFunction VKAPI_CALL gipa(VkInstance in, const char *name) {
    HOOK(GetInstanceProcAddr, gipa);
    HOOK(CreateInstance, makeInstance);
    HOOK(CreateDevice, makeDevice);
    auto h = hooks(name);
    return h ? h : nextInstance ? nextInstance(in, name) : nullptr;
}
} // namespace
extern "C" __attribute__((visibility("default"))) VkResult
vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *p) {
    trace("negotiate");
    if (p->loaderLayerInterfaceVersion < 2)
        return VK_ERROR_INITIALIZATION_FAILED;
    p->loaderLayerInterfaceVersion = 2;
    p->pfnGetPhysicalDeviceProcAddr = physical;
    p->pfnGetInstanceProcAddr = gipa;
    p->pfnGetDeviceProcAddr = gdpa;
    return VK_SUCCESS;
}
