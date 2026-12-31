import struct,glob,os,json,sys
root=sys.argv[1]; out=sys.argv[2]
def vpp(path):
    with open(path,'rb') as f:
        m,v,n,s=struct.unpack('<4I',f.read(16))
        assert m==0x51890ACE
        f.seek(2048); d=f.read(n*64)
        off=2048+((n*64+2047)//2048)*2048
        for i in range(n):
            name=d[i*64:i*64+60].split(b'\0')[0].decode('latin1')
            size=struct.unpack_from('<I',d,i*64+60)[0]
            if name.lower().endswith('.rfl'):
                f.seek(off); yield name[:-4].lower(),f.read(size)
            off+=(size+2047)//2048*2048
def rs(b,p):
    n=struct.unpack_from('<H',b,p)[0]; return b[p+2:p+2+n].decode('latin1'),p+2+n
levels={}
for p in sorted(glob.glob(root+'/*.vpp')):
    for name,b in vpp(p):
        sig,ver=struct.unpack_from('<II',b,0); assert sig==0xD4BADA55
        nsec=struct.unpack_from('<I',b,20)[0]
        pos=28; _,pos=rs(b,pos); _,pos=rs(b,pos)
        lights=[]; types=[]
        for _i in range(nsec):
            if pos+8>len(b): break
            t,sz=struct.unpack_from('<II',b,pos); pos+=8; types.append(t)
            if t==0x300:
                q=pos; n=struct.unpack_from('<I',b,q)[0]; q+=4
                for k in range(n):
                    uid=struct.unpack_from('<I',b,q)[0]; q+=4
                    cls,q=rs(b,q)
                    x,y,z=struct.unpack_from('<3f',b,q); q+=12
                    o=struct.unpack_from('<9f',b,q); q+=36
                    scr,q=rs(b,q)
                    q+=1
                    prof,col=struct.unpack_from('<II',b,q); q+=8
                    pr=list(struct.unpack_from('<4f',b,q)); q+=16
                    pr.append(struct.unpack_from('<i',b,q)[0]); q+=4
                    pr+=list(struct.unpack_from('<7f',b,q)); q+=28
                    typ=(prof&0xF0)>>4; mode=(prof&0xF00)>>8
                    inten=pr[9] if mode in(1,3) else pr[6] if mode in(2,4) else 1.0
                    lights.append(dict(uid=uid,script=scr,pos=[x*100,-z*100,y*100],
                        fwd=[o[0],-o[2],o[1]],type={1:'point',2:'spot',3:'tube'}.get(typ,str(typ)),
                        mode=mode,enabled=bool(prof&8),world=bool(prof&1),profile=prof,
                        rgb=[col&255,(col>>8)&255,(col>>16)&255],range_m=pr[0],inner=pr[1],outer=pr[1]+pr[2],
                        tube_m=pr[5] if typ==3 else 0,intensity=inten,curve=pr[4],params=pr))
                assert q==pos+sz,(name,q-pos,sz)
            pos+=sz
        levels[name]=dict(vpp=os.path.basename(p),version=ver,lights=lights,sections=sorted(set(types)))
json.dump(levels,open(out,'w'))
print(len(levels),sum(len(v['lights']) for v in levels.values()))
