#!/usr/bin/env python3
"""Surfaces that flicker between the pieces of a station, and the few millimetres by which those pieces must stand apart.

    keep_apart.py count <place.json> <models> [<rows.json>]        what flickers as the plan stands, cell by cell
    keep_apart.py apart <place.json> <models> <table.json>         offsets for whole pieces, for Tools/world/orbital_decks/apart.json

<models> is a folder of SM_<part>.glb, exported from the game's own assets: the sources of many kinds are coarser than what is in the game, and
what is found in them is not what flickers there. For `apart` build the plan without its table first, the offsets start from where the plan
puts a piece. What flickers inside one piece is the model's own affair (ships_v7/apart.py). Needs numpy and numba."""
import collections,json,math,sys,time
from pathlib import Path
import numpy as np
ROOT=Path(__file__).resolve().parents[2]; sys.path[:0]=[str(ROOT),str(ROOT/"Tools/blender/ships_v7")]
import apart
from wyvern_refit_mesh import Glb
from Tools.qa import flicker
WANT,MOST=.002,.014      # metres: one step, and the farthest a piece may go

PROPS=('mk','od01_desk','od01_tea','od01_post','od01_stop','od01_directory','od01_sign','od01_direction','od01_map','od01_orrery','od01_ward','od01_exchange','od01_insulation')
def prop(k): return k.startswith(PROPS)      # (furniture comes up out of the floor; whatever has a floor of its own goes down behind the other)
def mesh(path):
    d=Glb(Path(path)); T=[];M=[]
    for node,prim,m in apart._placed(d):
        v=np.array(d.read(prim['attributes']["POSITION"]),float)@m[:3,:3].T+m[:3,3]; v=np.c_[v[:,0],-v[:,2],v[:,1]]
        t=v[apart.faces_of(d,prim,m)]; T.append(t); M+=[d.doc["materials"][prim["material"]]["name"] if "material" in prim else '?']*len(t)
    return np.concatenate(T),M
def rot(yaw,pitch,roll):
    a,b,c=(math.radians(x) for x in (yaw,pitch,roll)); z=np.array([[math.cos(a),-math.sin(a),0],[math.sin(a),math.cos(a),0],[0,0,1]]); y=np.array([[math.cos(b),0,math.sin(b)],[0,1,0],[-math.sin(b),0,math.cos(b)]]); x=np.array([[1,0,0],[0,math.cos(c),-math.sin(c)],[0,math.sin(c),math.cos(c)]])
    return z@y@x
def measure(items,cell=40.,gap=flicker.GAP,tell=print):
    """items: (name, triangles (N,3,3) in place, paint names). Returns rows (area, mm, a, paint a, b, paint b, place, count, own)."""
    paints={}; mats=[np.array([paints.setdefault(p,len(paints)) for p in m]) for _,_,m in items]; pn=list(paints)
    lo=[t.min(1) for _,t,_ in items]; hi=[t.max(1) for _,t,_ in items]; LO=np.array([a.min(0) for a in lo]); HI=np.array([a.max(0) for a in hi])
    G=collections.defaultdict(lambda:[0.,0.,0,0.,None]); c0=np.floor(LO.min(0)/cell).astype(int); c1=np.floor(HI.max(0)/cell).astype(int); big=0
    for c in np.ndindex(*(c1-c0+1)):
        a=(np.array(c)+c0)*cell; b=a+cell; near=np.flatnonzero(((LO<b+.25)&(HI>a-.25)).all(1))
        if not len(near): continue
        T=[];P=[];M=[]
        for i in near:
            k=((lo[i]<b+.25)&(hi[i]>a-.25)).all(1)
            if k.any(): T.append(items[i][1][k]); P.append(np.full(k.sum(),i)); M.append(mats[i][k])
        if not T: continue
        T=np.concatenate(T); P=np.concatenate(P); M=np.concatenate(M); big=max(big,len(T)); h=flicker.find(T,P,M,gap=gap)
        inside=((h['at']>=a)&(h['at']<b)).all(1)
        for q in np.flatnonzero(inside):
            i,j=h['a'][q],h['b'][q]; x,y=sorted(((int(P[i]),int(M[i])),(int(P[j]),int(M[j])))); g=G[(x,y)]; w=h['area'][q]; g[0]+=w; g[1]+=w*abs(h['gap'][q]); g[2]+=1
            if w>g[3]: g[3]=w; g[4]=h['at'][q].round(3).tolist()
    tell('largest cell',big,'triangles')
    return sorted(((g[0],g[1]/g[0]*1000,items[x[0]][0],pn[x[1]],items[y[0]][0],pn[y[1]],g[4],g[2],x[0]==y[0]) for (x,y),g in G.items()),key=lambda r:-r[0])
def pieces(site,models):
    """Every piece in its place: name, triangles, paints; and which row of the plan it is."""
    ids=site['block_part_ids']; seen={}; out=[]; rows=[]; none=collections.Counter()
    for n,i in enumerate(site['instances']):
        p=ids[i[0]]; f=Path(models)/f'SM_{p}.glb'
        if not f.exists(): none[p]+=1; continue
        if p not in seen: seen[p]=mesh(f)
        t,m=seen[p]; x,y,z,yaw,pitch,roll,s=i[2:9]; out.append((p,(t.reshape(-1,3)*s@rot(yaw,pitch,roll).T+(x,y,z)).reshape(-1,3,3),m)); rows.append(n)
    if none: print('no model for',dict(none))
    return out,rows
def count(d,models,out):
    r=[x for x in measure(pieces(d,models)[0]) if x[0]>1e-4]; own=sum(x[0] for x in r if x[8])
    print('%s: %.2f m2, of it %.2f within one piece and %.2f between neighbours'%(d['name'],sum(x[0] for x in r),own,sum(x[0] for x in r)-own))
    for x in r[:40]: print('%8.3f m2 %.2f mm %s [%s] | %s [%s] at %s'%x[:7])
    if out: Path(out).write_text(json.dumps(r))
def stand_apart(d,models,path):
    t0=time.time(); it,n_of=pieces(d,models)
    paints={}; mats=[np.array([paints.setdefault(p,len(paints)) for p in m]) for _,_,m in it]; N=len(it)
    lo=[t.min(1) for _,t,_ in it]; hi=[t.max(1) for _,t,_ in it]; LO=np.array([a.min(0) for a in lo]); HI=np.array([a.max(0) for a in hi]); size=np.prod(np.maximum(HI-LO,.05),1)
    # glass goes with its frame
    key={}; root=np.arange(N)
    for k,n in enumerate(n_of): key.setdefault((it[k][0].removesuffix('_glass'),)+tuple(d['instances'][n][2:9]),[]).append(k)
    for v in key.values():
        for k in v: root[k]=v[0]; size[k]=max(size[q] for q in v)
    off=np.zeros((N,3)); cell=40.; c0=np.floor(LO.min(0)/cell).astype(int); c1=np.floor(HI.max(0)/cell).astype(int); cells=[np.array(c)+c0 for c in np.ndindex(*(c1-c0+1))]; got={}; moved=np.ones(N,bool); best=None
    for turn in range(14):
        for q,c in enumerate(cells):
            a=c*cell; b=a+cell; near=np.flatnonzero(((LO<b+.3)&(HI>a-.3)).all(1))
            if not len(near) or not moved[near].any(): continue
            T=[];P=[];M=[]
            for i in near:
                k=((lo[i]<b+.3)&(hi[i]>a-.3)).all(1)
                if k.any(): T.append(it[i][1][k]+off[i]); P.append(np.full(k.sum(),i)); M.append(mats[i][k])
            G=collections.defaultdict(lambda:[0.,0.,np.zeros(3)])
            if T:
                T=np.concatenate(T);P=np.concatenate(P);M=np.concatenate(M); h=flicker.find(T,P,M); k=((h['at']>=a)&(h['at']<b)).all(1)&(root[P[h['a']]]!=root[P[h['b']]]); A,B,g,w,at=(h[x][k] for x in('a','b','gap','area','at'))
                n=np.cross(T[A,1]-T[A,0],T[A,2]-T[A,0]); n/=np.maximum(np.linalg.norm(n,axis=1),1e-12)[:,None]
                for x,y,gg,ww,nn,pp in zip(root[P[A]],root[P[B]],g,w,n,at):
                    if x>y: x,y,gg,nn=y,x,gg,nn     # (gap: how far b lies over a along the face; the other way round it is the same with the sign turned)
                    e=G[(int(x),int(y))+tuple(int(v) for v in np.round(nn*4))]; e[0]+=ww; e[2]+=nn*ww
            got[q]=dict(G)
        S=collections.defaultdict(lambda:[0.,np.zeros(3)])
        for G in got.values():
            for k,e in G.items(): s=S[k]; s[0]+=e[0]; s[1]=s[1]+e[2]
        tot=sum(s[0] for s in S.values()); print(f'round {turn}: {tot:.3f} m2 between neighbours in {len(S)} meetings, {int((np.abs(off)>0).any(1).sum())} pieces shifted, farthest {np.abs(off).max()*1000:.1f} mm, {time.time()-t0:.0f} s',flush=True)
        if best is None or tot<best[0]: best=(tot,off.copy(),S)
        if tot<.02: break
        go=np.zeros((N,3)); moved[:]=False
        for k,(w,nn) in sorted(S.items(),key=lambda x:-x[1][0]):
            if w<2e-4: continue
            x,y=k[:2]; n=nn/np.linalg.norm(nn); who=x if (size[x],x)<(size[y],y) else y; oth=y if who==x else x
            if (go[who]@n)*1000>.5 or (go[who]@n)*1000<-.5: continue          # it is on its way already
            if abs(go[oth]@n)>5e-4: continue                              # the other one goes
            was=off[who]@n; sign=(1. if prop(it[who][0]) else -1.) if abs(was)<5e-4 else np.sign(was); step=WANT
            if abs(was+sign*step)>MOST: sign=-sign; step*=1.6             # (stuck between two: back past where it came from)
            go[who]+=n*sign*step
        for k in range(N):
            r=root[k]
            if go[r].any(): off[k]=off[k]+go[r]; moved[k]=True
        if not moved.any(): break
    tot,off,S=best; out={}
    for k,n in enumerate(n_of):
        if np.abs(off[k]).max()>2e-4: i=d['instances'][n]; out.setdefault(it[k][0],[]).append([*i[2:5],*(round(float(v),4) for v in off[k])])
    print('best %.3f m2, %d pieces of %d kinds'%(tot,sum(map(len,out.values())),len(out)))
    table=json.loads(Path(path).read_text()) if Path(path).exists() else {}; table[d['name']]=out
    Path(path).write_text('{\n'+',\n'.join(f' {json.dumps(k)}: {{\n'+',\n'.join(f'  {json.dumps(p)}: {json.dumps(q)}' for p,q in v.items())+'\n }' for k,v in table.items())+'\n}\n')
if __name__=='__main__':
    what,plan,models,*out=sys.argv[1:]; {'count':count,'apart':stand_apart}[what](json.loads(Path(plan).read_text()),models,out[0] if out else None)
