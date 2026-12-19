// Request a dedicated transfer image from DXVK. The optional Linux Vulkan
// layer identifies its padded extent and completes the handshake on creation.
// The GPU event and Android acknowledgment protect each in-flight slot.
static bool gpuSubmit(QuestMailbox *box, ID3D11Device *dev, ID3D11DeviceContext *ctx,
                      ID3D11Texture2D *texture, D3D11_TEXTURE2D_DESC desc, EVREye eye,
                      const VRTextureBounds_t *bounds) {
    static ComPtr<ID3D11Texture2D> target;
    static bool disabled = false, skipping = false;
    static DWORD started = 0;
    static unsigned index = 0;
    static uint64_t id = 0;
    if (disabled)
        return false;
    auto read = [&] { return __atomic_load_n(&box->reserved, __ATOMIC_ACQUIRE); };
    auto put = [&](unsigned s) { __atomic_store_n(&box->reserved, s, __ATOMIC_RELEASE); };
    if (!target) {
        if (eye != Eye_Left)
            return false;
        note("GPU source samples", desc.SampleDesc.Count);
        if (bounds) {
            note("GPU vMin x1000", int(1000 * bounds->vMin));
            note("GPU vMax x1000", int(1000 * bounds->vMax));
        }
        if (desc.Width != QuestEye || desc.Height != QuestEye || desc.SampleDesc.Count != 1 ||
            (desc.Format != DXGI_FORMAT_R8G8B8A8_TYPELESS && desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM &&
             desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) ||
            (bounds && (bounds->uMin != 0 || bounds->uMax != 1 || bounds->vMin != 0 || bounds->vMax != 1))) {
            disabled = true;
            note("GPU unsupported source");
            return false;
        }
        auto d = desc;
        d.Width = 2 * QuestEye;
        d.Height = QuestEye + 3;
        d.ArraySize = d.MipLevels = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags = d.CPUAccessFlags = 0;
        put(0x51520001);
        HRESULT result = dev->CreateTexture2D(&d, nullptr, &target);
        note("GPU layer response", read());
        if (FAILED(result) || read() != 0x51520002) {
            disabled = true;
            put(0);
            target.Reset();
            return false;
        }
    }
    if (eye == Eye_Left) {
        auto state = read();
        skipping = __atomic_load_n(&questSlot(box, index).owned, __ATOMIC_ACQUIRE) != 0;
        if (skipping && GetTickCount() - started < 1200)
            return true;
        if (skipping || state != 0x51520002) {
            note("GPU unavailable, fallback", state);
            disabled = true;
            put(0);
            return false;
        }
        std::lock_guard<std::mutex> poseGuard(poseLock);
        if (renderPose.active)
            tracking = renderPose;
        if (!tracking.active) {
            skipping = true;
            return true;
        }
        DroidDeckXrFrameHeader h{
            DROIDDECK_XR_FRAME_MAGIC,     1, QuestEye * 2, QuestEye, ++id, tracking.sampled_ns, QuestBytes,
            DROIDDECK_XR_COLOR_SRGB_RGBA8};
        for (int i = 0; i < 2; i++) {
            auto m = matrix(tracking.eyes[i].pose);
            auto p = projection(i, .05f, 1000.f);
            memcpy(h.eye_pose[i], m.m, sizeof m.m);
            memcpy(h.projection[i], p.m, sizeof p.m);
        }
        questSlot(box, index).header = h;
        started = GetTickCount();
        __atomic_store_n(&questSlot(box, index).owned, 1u, __ATOMIC_RELEASE);
    } else if (skipping)
        return true;
    ctx->CopySubresourceRegion(target.Get(), 0, eye == Eye_Right ? QuestEye : 0, index + 1, 0, texture,
                               D3D11CalcSubresource(0, desc.ArraySize > 1 ? (UINT)eye : 0, desc.MipLevels),
                               nullptr);
    if (eye == Eye_Right) {
        ctx->Flush();
        index = (index + 1) % QuestSlotCount;
        if (id % 120 == 1)
            note("GPU sent", int(id));
    }
    return true;
}
