"""treadkit.py <folder>: stone treads for the high steps beside the hole slabs, and the kerb stones that close the slot at plan -972/1525. Metres.

Treads: origin at the middle of the riser's line at the top of the tread; y = 0 the riser, -y towards the lower floor. No face lies above another: the dark strip near the nose is let in.
Stones: given in plan metres (x north, y west); their tops meet the paving beside them, their edges are cut back 1 cm, their bodies end inside the walls."""
import sys,json,numpy as np;sys.path.insert(0,'.')
from pathlib import Path
from Tools.sites.city_gen_v2.districts import edgeworks
from Tools.sites.city_gen_v2.districts.edgeworks import CONCRETE,CHALK,SLATE
from Tools.sites.city_gen_v2.urban_blocks import kit
F=Path(sys.argv[1]);F.mkdir(parents=True,exist_ok=True);FOLDER='/Game/Art/Modular/EdgeYards';parts=[];rows=[]
D,B,IN=.36,.5,.1                                                                     # how deep one steps; how far the body goes down; how far it reaches into the riser
def area(q):return sum(a[0]*b[1]-b[0]*a[1] for a,b in zip(q,q[1:]+q[:1]))
def loft(m,x0,x1,q,mat,solid=False):
    q=q if area(q)>0 else q[::-1];m.loft([[(x,y,z) for y,z in q] for x in(x0,x1)],mat,solid=solid)
def done(m,n):r=kit.export(m,n,F);r['path']=f"{FOLDER}/SM_{r['id']}.SM_{r['id']}";parts.append(r)
for L in(.5,.75,1.,1.5,2.,3.,4.):
    m=kit.studio();a,b=-L/2,L/2
    loft(m,a,b,[(-D+.02,-.05),(-D+.02,-B),(IN,-B),(IN,-.05)],CONCRETE,True)           # body
    loft(m,a,b,[(-D+.03,0.),(-D+.03,-.05),(-D,-.05),(-D,-.012),(-D+.012,0.)],CONCRETE,True) # nose
    loft(m,a,b,[(-D+.075,0.),(-D+.075,-.05),(-D+.03,-.05),(-D+.03,0.)],SLATE,True)     # strip that shows the edge
    loft(m,a,b,[(IN,0.),(IN,-.05),(-D+.075,-.05),(-D+.075,0.)],CONCRETE,True)          # tread; (all four together are what one walks on)
    done(m,'ew12_tread_%03d'%round(L*100))
def grow(P,e):                                                                        # every side of a convex polygon (counter-clockwise) moved outwards by e[i]
    n=len(P);L=[]
    for i in range(n):
        a,b=np.array(P[i][:2]),np.array(P[(i+1)%n][:2]);d=(b-a)/np.linalg.norm(b-a);o=np.array([d[1],-d[0]]);L.append((a+o*e[i],d))
    out=[]
    for i in range(n):
        (p,d),(q,g)=L[i-1],L[i];t=np.linalg.solve(np.array([d,-g]).T,q-p);out.append(p+d*t[0])
    return out
def stone(name,P,inner=()):                                                           # P: corners (x,y,top) counter-clockwise from above; inner: sides that meet the next stone
    A=np.array([[p[0],p[1],1] for p in P]);h=np.linalg.lstsq(A,np.array([p[2] for p in P]),rcond=None)[0];c=np.mean([p[:2] for p in P],0);z=float(h@[*c,1]);o=[0. if i in inner else .015 for i in range(len(P))]
    top=lambda q,dz:[(float(x-c[0]),float(y-c[1]),float(h@[x,y,1]-z+dz)) for x,y in q];r=[top(grow(P,o),-.55),top(grow(P,o),-.03),top(grow(P,[-.01]*len(P)),0.)]
    m=kit.studio();m.loft(r[:2],CHALK,solid=True);m.loft(r[1:],CHALK,solid=True);done(m,name);rows.append([name,round(float(c[0]),4),round(float(c[1]),4),round(z,4),0.])
stone('ew12_stone_1',[(-972.29,1527.085,48.075),(-971.785,1526.965,48.088),(-971.34,1528.52,48.071),(-971.885,1528.73,48.06)])
xr=lambda y:-973.18+(y-1522.5)*.3077;xl=lambda y:-973.44+(y-1522.5)*.2485-.09;zr=lambda y:48.140+(1522.5-y)*.0113;Y=[1518.3,1519.75,1521.2,1522.72]
for i in range(3):
    a,b=Y[i],Y[i+1];stone(f'ew12_stone_{i+2}',[(xl(a),a,zr(a)-.008),(xr(a),a,zr(a)),(xr(b),b,zr(b)),(xl(b),b,zr(b)-.008)],inner=[k for k,t in((0,i>0),(2,i<2)) if t])
json.dump({'schema':'meridian_quayjoints_v1','folder':FOLDER,'parts':parts},open(F/'meridian_captreads.json','w'),indent=1);json.dump(rows,open(F.parent/'stones.json','w'))
for p in parts:print(p['id'],p['triangles'],p['bounds_min'],p['bounds_max'],p.get('collision_triangles'))
