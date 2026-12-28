#!/usr/bin/env python3
"""Generate the deterministic PSX asset pack as SBMESH JSON (stdlib only)."""
import argparse,json,math,os,tempfile
ROOT=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_SPEC=os.path.join(ROOT,"level_assets","blender","asset_library.spec.json")
DEFAULT_OUTPUT=os.path.join(ROOT,"level_assets","blender","asset_library.sbmesh.json")
MATERIALS={"stained_concrete","dirty_tile","painted_metal","rust","dark_wood","ceiling_panel","grime","faded_enamel","warning_yellow","sterile_linen","rubber","monitor_glass","wilted_foliage","paper"}
def add(a,b): return [a[i]+b[i] for i in range(3)]
def sub(a,b): return [a[i]-b[i] for i in range(3)]
def mul(a,s): return [v*s for v in a]
def dot(a,b): return sum(a[i]*b[i] for i in range(3))
def cross(a,b): return [a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]]
def norm(a):
 l=math.sqrt(dot(a,a))
 if l<1e-12: raise ValueError("degenerate primitive")
 return mul(a,1/l)
def clean(v,d=5):
 r=round(float(v),d)
 return 0.0 if r==0.0 else r
def uv(p,n):
 axis=max(range(3),key=lambda i:abs(n[i]))
 return [p[2],p[1]] if axis==0 else ([p[0],p[2]] if axis==1 else [p[0],p[1]])
def tri(out,a,b,c,mat,desired=None):
 n=cross(sub(b,a),sub(c,a))
 if math.sqrt(dot(n,n))<1e-10: return
 if desired is not None and dot(n,desired)<0: b,c=c,b; n=mul(n,-1)
 n=norm(n); pts=[a,b,c]
 out.append({"material":mat,"normal":[clean(x,6) for x in n],"uvs":[[clean(x) for x in uv(p,n)] for p in pts],"vertices":[[clean(x) for x in p] for p in pts]})
def quad(out,p,mat,n):
 tri(out,p[0],p[1],p[2],mat,n); tri(out,p[0],p[2],p[3],mat,n)
def box(out,c,s,mat):
 x,y,z=c; sx,sy,sz=[v*.5 for v in s]; x0,x1=x-sx,x+sx; y0,y1=y-sy,y+sy; z0,z1=z-sz,z+sz
 faces=[([[x1,y0,z0],[x1,y1,z0],[x1,y1,z1],[x1,y0,z1]],[1,0,0]),([[x0,y0,z1],[x0,y1,z1],[x0,y1,z0],[x0,y0,z0]],[-1,0,0]),([[x0,y1,z0],[x0,y1,z1],[x1,y1,z1],[x1,y1,z0]],[0,1,0]),([[x0,y0,z1],[x0,y0,z0],[x1,y0,z0],[x1,y0,z1]],[0,-1,0]),([[x0,y0,z1],[x1,y0,z1],[x1,y1,z1],[x0,y1,z1]],[0,0,1]),([[x1,y0,z0],[x0,y0,z0],[x0,y1,z0],[x1,y1,z0]],[0,0,-1])]
 for p,n in faces: quad(out,p,mat,n)
def frustum(out,c,rb,rt,h,mat,sides):
 x,y,z=c; lo=[]; hi=[]
 for i in range(sides):
  a=2*math.pi*i/sides; lo.append([x+rb*math.cos(a),y,z+rb*math.sin(a)]); hi.append([x+rt*math.cos(a),y+h,z+rt*math.sin(a)])
 for i in range(sides):
  j=(i+1)%sides; a=2*math.pi*(i+.5)/sides
  quad(out,[lo[i],hi[i],hi[j],lo[j]],mat,[math.cos(a),0,math.sin(a)])
  tri(out,[x,y+h,z],hi[j],hi[i],mat,[0,1,0]); tri(out,[x,y,z],lo[i],lo[j],mat,[0,-1,0])
def cylinder(out,c,r,h,mat,sides): frustum(out,c,r,r,h,mat,sides)
def cone(out,c,r,h,mat,sides):
 x,y,z=c; ring=[[x+r*math.cos(2*math.pi*i/sides),y,z+r*math.sin(2*math.pi*i/sides)] for i in range(sides)]; apex=[x,y+h,z]
 for i in range(sides):
  j=(i+1)%sides; a=2*math.pi*(i+.5)/sides
  tri(out,ring[i],apex,ring[j],mat,[math.cos(a),r/h,math.sin(a)]); tri(out,[x,y,z],ring[i],ring[j],mat,[0,-1,0])
def tube(out,start,end,r,mat,sides):
 axis=norm(sub(end,start)); helper=[0,1,0] if abs(axis[1])<.9 else [1,0,0]; u=norm(cross(axis,helper)); v=norm(cross(axis,u)); lo=[]; hi=[]
 for i in range(sides):
  a=2*math.pi*i/sides; off=add(mul(u,math.cos(a)*r),mul(v,math.sin(a)*r)); lo.append(add(start,off)); hi.append(add(end,off))
 for i in range(sides):
  j=(i+1)%sides; a=2*math.pi*(i+.5)/sides; radial=add(mul(u,math.cos(a)),mul(v,math.sin(a)))
  quad(out,[lo[i],lo[j],hi[j],hi[i]],mat,radial); tri(out,start,lo[j],lo[i],mat,mul(axis,-1)); tri(out,end,hi[i],hi[j],mat,axis)
def octa(out,c,radii,mat):
 x,y,z=c; rx,ry,rz=radii; top=[x,y+ry,z]; bottom=[x,y-ry,z]; ring=[[x+rx,y,z],[x,y,z+rz],[x-rx,y,z],[x,y,z-rz]]
 for i in range(4):
  j=(i+1)%4
  for pts in ([top,ring[i],ring[j]],[bottom,ring[j],ring[i]]):
   center=[sum(p[k] for p in pts)/3 for k in range(3)]; tri(out,*pts,mat,sub(center,c))
def build(spec):
 if spec.get("version")!=1 or spec.get("coordinate_system")!="signal-below-y-up": raise ValueError("invalid spec version/coordinates")
 objects=[]; names=set()
 for model in spec.get("objects",[]):
  name=model.get("name")
  if not isinstance(name,str) or not name.startswith("SB_") or name in names: raise ValueError("object names must be unique and start SB_")
  names.add(name); tris=[]
  for p in model.get("primitives",[]):
   kind,mat=p.get("type"),p.get("material")
   if mat not in MATERIALS: raise ValueError("{} unknown material {}".format(name,mat))
   if kind=="box": box(tris,p["center"],p["size"],mat)
   elif kind=="cylinder": cylinder(tris,p["center"],p["radius"],p["height"],mat,p.get("sides",8))
   elif kind=="frustum": frustum(tris,p["center"],p["radius_bottom"],p["radius_top"],p["height"],mat,p.get("sides",8))
   elif kind=="cone": cone(tris,p["center"],p["radius"],p["height"],mat,p.get("sides",7))
   elif kind=="tube": tube(tris,p["start"],p["end"],p["radius"],mat,p.get("sides",6))
   elif kind=="octa": octa(tris,p["center"],p["radii"],mat)
   else: raise ValueError("{} unknown primitive {}".format(name,kind))
  if not tris: raise ValueError("{} is empty".format(name))
  objects.append({"name":name,"triangles":tris})
 if not objects: raise ValueError("no asset objects")
 return {"coordinate_system":"signal-below-y-up","format":"SBMESH","objects":objects,"version":1}
def main():
 ap=argparse.ArgumentParser(description=__doc__); ap.add_argument("--spec",default=DEFAULT_SPEC); ap.add_argument("--output",default=DEFAULT_OUTPUT); ap.add_argument("--self-test",action="store_true"); args=ap.parse_args()
 with open(args.spec,encoding="utf-8") as f: spec=json.load(f)
 payload=build(spec)
 if args.self_test:
  for obj in payload["objects"]:
   for t in obj["triangles"]:
    assert len(t["vertices"])==len(t["uvs"])==3 and abs(math.sqrt(dot(t["normal"],t["normal"]))-1)<1e-5
    a,b,c=t["vertices"]; n=cross(sub(b,a),sub(c,a)); assert dot(n,n)>1e-14
  print("asset library self-test: {} models, {} triangles: OK".format(len(payload["objects"]),sum(len(o["triangles"]) for o in payload["objects"]))); return 0
 out=os.path.abspath(args.output); os.makedirs(os.path.dirname(out),exist_ok=True); fd,tmp=tempfile.mkstemp(prefix=".asset-library-",suffix=".tmp",dir=os.path.dirname(out))
 try:
  with os.fdopen(fd,"w",encoding="utf-8",newline="\n") as f: json.dump(payload,f,indent=2,sort_keys=True); f.write("\n")
  os.replace(tmp,out)
 finally:
  if os.path.exists(tmp): os.unlink(tmp)
 print("generated {} models / {} triangles -> {}".format(len(payload["objects"]),sum(len(o["triangles"]) for o in payload["objects"]),out)); return 0
if __name__=="__main__": raise SystemExit(main())
