import sys,os,hashlib,tarfile
src,out=sys.argv[1],os.path.abspath(sys.argv[2])
want=('opt/devkitpro/portlibs/switch/','opt/devkitpro/libnx/')
for d in sys.argv[3:]:
    p=os.path.join(src,d+'.tgz')
    h=hashlib.sha256()
    with open(p,'rb') as f:
        for c in iter(lambda:f.read(1<<20),b''): h.update(c)
    assert h.hexdigest()==d,'hash mismatch '+d
    n=0
    with tarfile.open(p,'r:gz') as t:
        ms=[m for m in t.getmembers() if m.name.startswith(want)]
        for m in ms:
            base=os.path.basename(m.name)
            if base.startswith('.wh.'):
                print('whiteout',m.name); q=os.path.join(out,os.path.dirname(m.name),base[4:])
                if os.path.isfile(q): os.remove(q)
                continue
            try: t.extract(m,out,filter='data'); n+=1
            except Exception as e: print('skip',m.name,m.type,e)
    print(d[:12],'ok',n)
