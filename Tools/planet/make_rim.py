# make_rim.py: the city's final edge files (plate.npy) as one small file for the land: make_rim.py <meridian_edge.rim> <folder of the edge files>
# little endian: "RIM1"; int32 cells, boxes, road points; double step; cells: int16 row, int16 column (0 = the site's middle), float floor over the site's plane, float distance;
# boxes: float east, north, half along, half across, cos, sin, kind (2: a small landing place); road pieces: float e0, n0, e1, n1, half width.
import json, math, struct, sys
import numpy as np
D=sys.argv[2].rstrip('/')+'/' # the folder with plate.npy
p=np.load(D+'plate.npy').astype('f8'); h,d=p[0].copy(),p[1].copy(); c=1080
# One cell inwards under the floor, or the land would fall back to its old height in the last metres before it and leave a ditch along the edge.
have=np.isfinite(h); near=np.where(have&(d<9.),h,np.nan); best=np.full(h.shape,-np.inf)
for j in (-1,0,1):
    for i in (-1,0,1): best=np.fmax(best,-np.where(np.isnan(np.roll(near,(j,i),(0,1))),np.inf,np.roll(near,(j,i),(0,1))))
inner=~have&np.isfinite(best); h[inner]=-best[inner]; d[inner]=0.
keep=np.isfinite(h)&(d<24.); r,q=np.nonzero(keep)
# (Paving and plots the city clears itself, 25 December. Its four small landing places outside want no wood round them: metres north, west.)
boxes=[((-w,n,0.,62.,50.),2) for n,w in ((-1,3480),(3673,1985),(4153,2629),(385,4085))]; pieces=[]
with open(sys.argv[1],'wb') as f:
    f.write(b'RIM1'+struct.pack('<iiid',len(r),len(boxes),len(pieces),5.))
    f.write(np.rec.fromarrays([(r-c).astype('<i2'),(q-c).astype('<i2'),h[keep].astype('<f4'),d[keep].astype('<f4')]).tobytes())
    for b,k in boxes: a=math.radians(b[2]); f.write(struct.pack('<7f',b[0],b[1],b[3],b[4],math.cos(a),math.sin(a),k))
    for s in pieces: f.write(struct.pack('<5f',*s))
print(len(r),'cells (',int(inner.sum()),'under the floor ),',len(boxes),'landing places')
