from UnityPy.helpers.TypeTreeGenerator import TypeTreeGenerator
import UnityPy,sys,hashlib
from pathlib import Path
if len(sys.argv)!=3 or not __debug__:
 raise SystemExit("usage: python hdr_profile.py GAME_DIR NEW_ASSET_FILE (requires assertions)")
root=sys.argv[1]
data_dirs=[p for p in Path(root).glob("*_Data") if p.is_dir()]
if len(data_dirs)!=1:
 raise SystemExit("Expected one Unity *_Data directory in GAME_DIR")
src=data_dirs[0]/"globalgamemanagers.assets"
dest=Path(sys.argv[2])
with src.open("rb") as f:
 if hashlib.file_digest(f,"sha256").hexdigest()!="a0de7efeb22f8a59a603ec5be1d465fe165994e69ab6692f4d8530aaa17b044d":
  raise SystemExit("Different Unity build, refusing to apply fixed asset IDs")

t=TypeTreeGenerator('2022.3.62f2')
t.load_local_game(root)
e=UnityPy.load(str(src))
e.typetree_generator=t
for i in [4554,4555,4553]:
 o=e.file.objects[i]
 print(i,o.byte_size,o.byte_start)
 d=o.read_typetree()
 print(d.get('m_Name'),len(d))

 orig=o.get_raw_data()
 o.save_typetree(d)
 assert o.data==orig
 r=d['m_RenderPipelineSettings']
 for k in ['supportShadowMask','supportSSR','supportSSRTransparent','supportSSAO','supportSSGI','supportSubsurfaceScattering','supportVolumetrics','supportVolumetricClouds','supportWater','supportDistortion','supportTransparentBackface','supportTransparentDepthPrepass','supportTransparentDepthPostpass','supportDecals','supportMotionVectors','supportDataDrivenLensFlare','supportRayTracing']:
  assert k in r
  r[k]=0
 r['dynamicResolutionSettings'].update(enabled=0,forceResolution=0,forcedPercentage=100.)
 s=r['hdShadowInitParams']
 s['maxShadowRequests']=4
 for kind in ['Directional','Punctual','Area']:
  s['max'+kind+'ShadowMapResolution']=256
  a=s['shadowResolution'+kind]['m_Values']
  a[:]=[min(n,256) for n in a]
 for kind in ['Punctual','Area']:
  s[kind.lower()+'LightShadowAtlas']['shadowAtlasResolution']=512
  s['cached'+kind+'LightShadowAtlas']=512
 o.save_typetree(d)
 assert len(o.data)==len(orig)
 if i==4554:
  import shutil
  with src.open('rb') as a, dest.open('xb') as b: shutil.copyfileobj(a,b)
 with open(str(dest),'r+b') as f:
  f.seek(o.byte_start)
  assert f.read(len(orig))==orig
  f.seek(o.byte_start);f.write(o.data)
f=UnityPy.load(str(dest))
f.typetree_generator=t
for i in [4554,4555,4553]:
 assert f.file.objects[i].read_typetree()['m_RenderPipelineSettings']['dynamicResolutionSettings']['enabled']==0
