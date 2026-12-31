"""jointkit.py <gapcheck.json> <walls.json> <kit folder> <list.json>: closes the open places between the blocks of Port Meridian's quay wall. Floors and parapets two joints to a model, piers one model for each 400 m square.

Every joint gets a floor that meets the two blocks exactly (no face lies in another's plane; a rim 4 cm lower reaches under its neighbours), the parapet where both
blocks have one, and on the water side a pier of cast concrete over the seam. A floor model stays under 128 triangles, one Nanite cluster: larger, scattered ones
were thinned out in the shadow maps, and a strip of false shadow lay across the promenade (films city29j1, stages 567 and 568). Metres; x north, y west. Run in the folder that holds Tools."""
import sys,json;sys.path.insert(0,'.')
from pathlib import Path
import numpy as np
from Tools.sites.city_gen_v2.districts import edgeworks
from Tools.sites.city_gen_v2.urban_blocks import kit
G,W=(json.load(open(p)) for p in sys.argv[1:3]);folder,lst=Path(sys.argv[3]),sys.argv[4];FOLDER='/Game/Art/Modular/EdgeYards';folder.mkdir(parents=True,exist_ok=True)
have={x[0] if isinstance(x,(tuple,list)) else x:x for x in kit.studio().mesh.materials};SLOT=['MI_PBR_LimestoneClad','MI_PBR_StainedConcrete','MI_PBR_CopperBrass'];miss=[s for s in SLOT if s not in have]
if miss:sys.exit('NO SUCH PAINT '+str(miss)+str(sorted(have)))
STONE,WALL,BRASS=range(3)
def turn(p):                                                                                  # counter-clockwise from above
    q=np.array([v[:2] for v in p]);a=np.sum(q[:,0]*np.roll(q[:,1],-1)-q[:,1]*np.roll(q[:,0],-1));return p if a>0 else p[::-1]
cells={}
for g in G:
    if g[14]>.02 or g[17]>.2:cells.setdefault((int((g[8]+g[11])/2//400),int((g[9]+g[12])/2//400)),[]).append(g)
parts=[];rows=[];n=[0]*4
jobs=[]
for c,items in sorted(cells.items()):
    items=sorted(items,key=lambda g:(g[6],g[7]));fl=[g for g in items if g[14]>.02];jobs.append(('pier',items))
    while fl:
        g=fl.pop(0);near=sorted(fl,key=lambda h:np.hypot(h[8]-g[8],h[9]-g[9]))[:1];two=[g]
        if near and np.hypot(near[0][8]-g[8],near[0][9]-g[9])<130:two.append(near[0]);fl.remove(near[0])
        jobs.append(('floor',two))
no={'pier':0,'floor':0}
for what,items in jobs:
    m=kit.studio();m.mesh.materials=[have[s] for s in SLOT];O=np.round(np.mean([[(g[8]+g[11])/2,(g[9]+g[12])/2] for g in items],0),1);zo=round(float(np.mean([g[10] for g in items])),1)
    for g in items:
        a,b=np.array(g[8:10])-O,np.array(g[11:13])-O;za,zb=g[10]-zo,g[13]-zo;w=g[0];ends=[]
        for e in (g[6],g[7]):
            q=W[e//2];p0,p1=np.array(q['p0'][:2],float),np.array(q['p1'][:2],float);d=(p1-p0)/np.hypot(*(p1-p0));k=np.array(q['inward_n'][:2],float);ends.append((k/np.hypot(*k),-d if e%2 else d,q))          # inland; along the block, away from the joint
        (na,da,qa),(nb,db,qb)=ends;at=lambda s,o=0.:[(*(a+da*o+na*s),za),(*(b+db*o+nb*s),zb)]
        up=lambda p,h:[(x,y,z+h) for x,y,z in p]
        if what=='floor':                                                                         # the floor
            f=turn(at(-.4)+at(3.2)[::-1]);r=turn(at(-.36,.3)+at(3.55,.3)[::-1]);m.loft([up(f,-.06),f],STONE,solid=True);m.loft([up(r,-.9),up(r,-.04)],STONE,solid=True);n[0]+=1
            if g[18]:
                h=turn(at(-.28)+at(.28)[::-1]);m.loft([up(h,-.02),up(h,.73)],STONE,solid=True);t=turn(at(-.12)+at(.12)[::-1]);m.loft([up(t,.72),up(t,.746)],BRASS);n[1]+=1
        if what=='floor':continue
        wide=w>.5;o,s0,s1=(.45,-.38,-.62) if wide else (.24,-.38,-.5);low=-17. if min(g[10],g[13])>12 else -10.6      # the pier over the seam
        def ring(front,h):
            A=(na,da,a,za);B=(nb,db,b,zb);p=lambda q,o_,s:(*(q[2]+q[1]*o_+q[0]*s),q[3]+h)
            return turn([p(A,o,-.1),p(A,o,s0),p(A,o-(.1 if wide else .05),front),p(B,o-(.1 if wide else .05),front),p(B,o,s0),p(B,o,-.1)])
        lv=[(low,s1)]
        if wide:
            for z in np.arange(low+3.2,-1.,3.2):lv+=[(z-.03,s1),(z-.018,s1+.035),(z+.018,s1+.035),(z+.03,s1)]
        lv+=[(-.36 if wide else -.2,s1),(-.16 if wide else -.1,s0-.03)];m.loft([ring(s,z) for z,s in lv],WALL,solid=True);n[2]+=1;n[3]+=wide
    r=kit.export(m,f'ew07_quay{what}_{no[what]:02d}',folder);no[what]+=1;r['path']=f"{FOLDER}/SM_{r['id']}.SM_{r['id']}";parts.append(r);rows.append([len(parts)-1,0,round(float(O[0]),3),round(float(O[1]),3),zo,0.])
json.dump({'schema':'meridian_quayjoints_v1','folder':FOLDER,'parts':parts},open(folder/'meridian_quayjoints.json','w'),indent=1)
json.dump({'schema':'meridian_mends_v1','required':[],'layout':'1a1939f8c2bc2b97999d57c8b97a4f706d7acc67','blocks':[p['path'] for p in parts],'block_part_ids':[p['id'] for p in parts],'instances':rows,'lights':[]},open(lst,'w'),separators=(',',':'))
print('floors',n[0],'parapets',n[1],'piers',n[2],'of them wide',n[3],';',len(parts),'models',sum(p['triangles'] for p in parts),'triangles',sum(p['collision_triangles'] for p in parts),'solid')
