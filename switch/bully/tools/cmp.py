import zipfile,collections
o='ISOS/Bully Anniversary Edition 2022/com.rockstargames.bully/'
M,P=[zipfile.ZipFile(o+f'{k}.11.com.rockstargames.bully.obb') for k in('main','patch')]
D=[zipfile.ZipFile(f'build/bully/sd/assets/data_{n}.zip') for n in(0,1)]
old={}
for z in(M,P):
    for i in z.infolist():
        if not i.is_dir(): old[i.filename.lower()]=(z,i)
ext=lambda n:n.rsplit('.',1)[-1]
print('old total',len(old),collections.Counter(ext(n) for n in old).most_common(14))
new={i.filename.lower():(z,i) for z in D for i in z.infolist() if not i.is_dir()}
for k,z in enumerate(D):
    c=collections.Counter(); ex=[]
    for i in z.infolist():
        n=i.filename.lower()
        if n not in old: c['absent in OBB']+=1; ex.append(('absent',n)); continue
        j=old[n][1]; s='identical' if j.CRC==i.CRC else 'same size, differs' if j.file_size==i.file_size else 'size differs'
        c[s]+=1
        if s!='identical': ex.append((s,n,j.file_size,i.file_size))
    print('data_%d'%k,dict(c)); print(*ex[:25],sep='\n')
miss=[n for n in old if n not in new]
print('in OBB, not in data_0/1:',len(miss),sum(old[n][1].file_size for n in miss)/1e6,'MB',collections.Counter(n.split('/')[0] for n in miss),collections.Counter(ext(n) for n in miss).most_common(12))
pn={x.filename.lower() for x in P.infolist()}; print('overridden by patch',sum(i.filename.lower() in pn for i in M.infolist()))
for e in('tex','msh'):
    print(e,[old[n][0].open(old[n][1]).read(24).hex() for n in miss if n.endswith('.'+e)][:3],[new[n][0].open(new[n][1]).read(24).hex() for n in new if n.endswith('.'+e)][:3])
for n in(0,1):
    b=open(f'build/bully/sd/assets/data_{n}.zip.idx','rb').read(); print(n,len(b),b[:200])
print('compress',collections.Counter(i.compress_type for z in(M,P,*D) for i in z.infolist()))
