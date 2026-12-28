#!/usr/bin/env python3
"""squash.py <unpacked system: debugfs -R "rdump / folder" system.img> <ext4 image> <out.sqfs> <mksquashfs options...>: the same system, compressed.
Files come from that folder; owner, mode, SELinux label and capabilities are read from the finished ext4 image."""
import sys,subprocess,re,os,tempfile,base64
src,img,out,*opt=sys.argv[1:]
def dbg(cmds):
    with tempfile.NamedTemporaryFile('w',suffix='.dbg') as t:
        t.write('\n'.join(cmds)+'\n'); t.flush()
        return subprocess.run(['debugfs','-f',t.name,img],capture_output=True).stdout.decode('latin1')
q=lambda p:'"'+p.replace('"','\\"')+'"'
paths={}; todo=['/']                    # path -> (type, mode, uid, gid)
while todo:
    o=dbg(['ls -p '+q(d) for d in todo]); cur=None; new=[]; it=iter(todo)
    for l in o.split('\n'):
        if l.startswith('debugfs: ls -p '): cur=next(it); continue
        m=re.match(r'/(\d+)/(\d+)/(\d+)/(\d+)/(.*)/(\d*)/$',l)
        if not m or m[1]=='0': continue
        mode=int(m[2],8); name=m[5]
        if name=='..' : continue
        p=cur if name=='.' else cur.rstrip('/')+'/'+name
        if p=='/lost+found': continue
        paths[p]=(mode>>12,mode&0o7777,int(m[3]),int(m[4]))
        if name!='.' and mode>>12==4: new.append(p)
    todo=new
names=list(paths); o=dbg([c for p in names for c in ('ea_get -x '+q(p)+' security.selinux','ea_get -x '+q(p)+' security.capability')])
lab={}; cap={}; cur=None
for l in o.split('\n'):
    m=re.match(r'debugfs: ea_get -x "(.*)" security\.(\w+)$',l)
    if m: cur=(m[1],m[2]); continue
    m=re.match(r'security\.(\w+) \((\d+)\) = ((?:[0-9a-f]{2} ?)+)',l)
    if m and cur: (lab if m[1]=='selinux' else cap)[cur[0]]=bytes.fromhex(m[3])[:int(m[2])]
print(len(paths),'files,',len(lab),'labels,',len(cap),'capabilities')
no=[p for p in names if p not in lab]
if no: sys.exit('no label: '+' '.join(no[:5]))
have={'/'}|{'/'+os.path.relpath(os.path.join(d,x),src) for d,ds,fs in os.walk(src) for x in ds+fs}
diff=set(paths)^have
print('only in one of image and folder:',len(diff),sorted(diff)[:8])
with tempfile.NamedTemporaryFile('w',suffix='.pf') as t:
    esc=lambda p:q(p.replace('\\','\\\\')) if p!='/' else '/'
    for p in names:
        ty,mode,u,g=paths[p]
        if p not in have:
            if ty==4: t.write(f'{esc(p)} d {mode:o} {u} {g}\n')
            else: sys.exit('missing in the folder: '+p)
        elif p=='/': opt+=['-root-mode',f'{mode:o}','-root-uid',str(u),'-root-gid',str(g)]
        elif ty!=10: t.write(f'{esc(p)} m {mode:o} {u} {g}\n')
        t.write(f'{esc(p)} x security.selinux=0s{base64.b64encode(lab[p]).decode()}\n')
        if p in cap: t.write(f'{esc(p)} x security.capability=0s{base64.b64encode(cap[p]).decode()}\n')
    t.flush(); 
    if os.environ.get('KEEP'): subprocess.run(['cp',t.name,os.environ['KEEP']])
    ex=[p.lstrip('/') for p in have-set(paths)]
    r=subprocess.run(['mksquashfs',src,out,'-pf',t.name,'-noappend','-no-progress','-exports',*opt]+(['-e',*ex] if ex else []),capture_output=True,text=True)
    print(r.stdout[-900:],r.stderr[-900:]); sys.exit(r.returncode)
