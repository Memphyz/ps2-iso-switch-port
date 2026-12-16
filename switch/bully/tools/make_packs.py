"""Builds data_2..4.zip (+ .idx) with what the OBBs have and the 1.4.311 packs supplied do not.
Entries are stored and lower case, as in the original packs. idx: u32 count, then per entry
u32 data offset, u32 size, u16 name length, name."""
import zipfile,struct,os
o='ISOS/Bully Anniversary Edition 2022/com.rockstargames.bully/'; out='build/bully/sd/assets/'
have=set()
for n in(0,1): have|={i.filename.lower() for i in zipfile.ZipFile(out+f'data_{n}.zip').infolist()}
todo={}
for k in('main','patch'):                       # the patch wins
    z=zipfile.ZipFile(o+f'{k}.11.com.rockstargames.bully.obb')
    for i in z.infolist():
        n=i.filename.lower()
        if not i.is_dir() and n not in have and '/movies/' not in n: todo[n]=(z,i)
names=sorted(todo); total=sum(todo[n][1].file_size for n in names)
part,acc,groups=2,0,{2:[],3:[],4:[]}
for n in names:
    if acc>total/3 and part<4: part+=1; acc=0
    groups[part].append(n); acc+=todo[n][1].file_size
def write_idx(path):
    z=zipfile.ZipFile(path); b=[struct.pack('<I',len(z.infolist()))]
    with open(path,'rb') as f:
        for i in z.infolist():
            assert i.compress_type==0
            f.seek(i.header_offset+26); a,e=struct.unpack('<HH',f.read(4)); nm=i.filename.encode()
            b.append(struct.pack('<IIH',i.header_offset+30+a+e,i.file_size,len(nm))+nm)
    return b''.join(b)
for n in(0,1): print('idx format check data_%d'%n, write_idx(out+f'data_{n}.zip')==open(out+f'data_{n}.zip.idx','rb').read())
for p,g in groups.items():
    f=out+f'data_{p}.zip'
    with zipfile.ZipFile(f,'w',zipfile.ZIP_STORED) as z:
        for n in g:
            src,i=todo[n]; zi=zipfile.ZipInfo(n,(2026,1,1,0,0,0)); z.writestr(zi,src.read(i))   # read() checks the CRC
    open(f+'.idx','wb').write(write_idx(f)); print(p,len(g),os.path.getsize(f)/1e6,'MB',g[0],g[-1])
