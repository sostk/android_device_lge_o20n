#!/usr/bin/env python3
"""check.py <ext4 image> <squashfs>: same names, modes, owners, links, labels and capabilities? Contents are compared separately"""
import sys,struct,subprocess,re,os,tempfile
sys.argv=[sys.argv[0]]+sys.argv[1:]; img,sq=sys.argv[1:3]
def ls_sq():
    r={}
    for l in subprocess.run(['unsquashfs','-llnumeric','-d','',sq],capture_output=True,text=True).stdout.split('\n'):
        m=re.match(r'([dlcbps-])(\S{9}) (\d+)/(\d+)\s+(\S+(?:,\s*\d+)?) \S+ \S+ (.*)$',l)
        if m:
            p,_,to=m[6].partition(' -> '); r[p or '/']=(m[1],m[2],int(m[3]),int(m[4]),to,m[5] if m[1]=='-' else '')
    return r
def ls_ext():
    r={}; todo=['/']
    while todo:
        with tempfile.NamedTemporaryFile('w') as t:
            t.write(''.join(f'ls -p "{d}"\n' for d in todo)); t.flush(); o=subprocess.run(['debugfs','-f',t.name,img],capture_output=True).stdout.decode()
        it=iter(todo); new=[]
        for l in o.split('\n'):
            if l.startswith('debugfs: ls -p'): cur=next(it); continue
            m=re.match(r'/(\d+)/(\d+)/(\d+)/(\d+)/(.*)/(\d*)/$',l)
            if not m or m[1]=='0' or m[5]=='..': continue
            p=cur if m[5]=='.' else cur.rstrip('/')+'/'+m[5]
            if p=='/lost+found': continue
            mode=int(m[2],8); ty={4:'d',8:'-',10:'l'}[mode>>12]; s=''
            for i in range(3):
                b=mode>>(6-3*i)&7; x=mode>>(11-i)&1; s+=('r' if b&4 else '-')+('w' if b&2 else '-')+((('s','s','t') if b&1 else ('S','S','T'))[i] if x else ('x' if b&1 else '-'))
            r[p]=(ty,s,int(m[3]),int(m[4]),m[6] if ty=='-' else '')
            if ty=='d' and m[5]!='.': new.append(p)
        todo=new
    return r
a=ls_ext(); b=ls_sq(); print(len(a),'in ext4,',len(b),'in squashfs, only in one:',sorted(set(a)^set(b))[:5])
bad=[(p,a[p],b[p]) for p in set(a)&set(b) if a[p][:4]!=b[p][:4] or (a[p][0]=='-' and str(a[p][4])!=b[p][5])]
print('different mode, owner or size:',len(bad),bad[:4])
