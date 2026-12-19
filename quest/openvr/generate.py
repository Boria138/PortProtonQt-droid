"""Generate typed C++ overrides and C# FnTable adapters from the pinned OpenVR SDK."""
import re
from pathlib import Path
src = Path("openvr.h").read_text()
src = re.sub(r'/\*.*?\*/|//[^\n]*', '', src, flags=re.S)
src = re.sub(r'\bVR_[A-Z_]+\s*\([^()]*\)', '', src)
code = Path(__file__).with_name("methods.txt").read_text().splitlines()
impl = dict(line.split(' ', 1) for line in code if line.strip() and not line.startswith('#'))
lookup = []
for interface in ('IVRSystem','IVRCompositor','IVRChaperone','IVROverlay','IVROverlayView','IVRInput','IVRRenderModels','IVRSettings','IVRApplications','IVRHeadsetView','IVRScreenshots'):
    block = re.search(r'class\s+'+interface+r'\s*\{(.*?)\n\s*\};', src, re.S)[1]
    methods = re.findall(r'virtual\s+([^;]*?)\s*=\s*0\s*;',block,re.S)
    assert len(methods)==block.count('virtual'), interface
    print('struct Proxy'+interface+' final : public '+interface+' {')
    entries = []
    native = []
    for line in methods:
        ret, name, args = re.fullmatch(r'(.+?)(\w+)\s*\((.*)\)', ' '.join(line.split())).groups()
        ret = ret.strip()
        args = re.sub(r'\s*=\s*[^,]+','',args).strip()
        names = [re.search(r'(\w+)$',x.strip())[1] for x in args.split(',')] if args and args != 'void' else []
        body = impl.pop(name, None)
        if body is None:
            body = {'void':'', 'EVRInputError':'return VRInputError_InvalidHandle;',
                    'EVROverlayError':'return VROverlayError_UnknownOverlay;',
                    'EVRRenderModelError':'return VRRenderModelError_NotSupported;',
                    'EVRCompositorError':'return VRCompositorError_RequestFailed;'}.get(ret,'return {};')
        if interface in ("IVRSystem","IVRCompositor","IVRHeadsetView"):
            body = f'static std::once_flag first;std::call_once(first,[]{{note("{name}");}});' + body
        for n in reversed(range(len(names))):
            body = body.replace('$'+str(n),names[n])
        print(f'{ret} {name}({args}) override {{ {body} }}')
        print(f'static {ret} flat{name}({args}) {{ return instance().{name}({",".join(names)}); }}')
        # MSVC passes this before the hidden aggregate result. MinGW reverses
        # them. Keep the C ABI for FnTable, adapt the native method slots.
        if ret.split("::")[-1] in ("HmdMatrix44_t","HmdMatrix34_t","HiddenAreaMesh_t","HmdColor_t"):
            print(f'static {ret}* win{name}(void*, {ret}* out{", " if args else ""}{args}) {{ *out=flat{name}({",".join(names)});return out; }}')
        else:
            print(f'static {ret} win{name}(void*{", "+args if names else ""}) {{return flat{name}({",".join(names)});}}')
        native.append('(void*)&win'+name)
        entries.append('(void*)&flat'+name)
    print(f'static Proxy{interface}& instance() {{ static Proxy{interface} obj; return obj; }}')
    print('static void* winObject(){ static void* methods[]={'+','.join(native)+'};static void** object=methods;return &object;}')
    print('static void* table(){ static void* funcs[]={'+','.join(entries)+'};return funcs;} };')
    lookup.append(f'if(!strcmp(name,{interface}_Version))return flat ? Proxy{interface}::table() : Proxy{interface}::winObject();')
print('static void* lookup(const char* name){ if(!name)return nullptr; bool flat=!strncmp(name,"FnTable:",8); if(flat) name+=8;')
print(*lookup,sep='\n')
print('return nullptr;}')
assert not impl,impl
