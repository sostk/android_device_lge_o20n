#!/usr/bin/env python3
"""preload-list.py <start.gz.pkl> <ext4 system.img> <seconds> <list> <sort>: from a recorded start (ext4 system), which pieces of which files were needed
before <seconds>. list: for o20n-preload. sort: order of the files for mksquashfs -sort, so that they lie next to each other"""
import sys,pickle,subprocess,re
p,u,f=pickle.load(open(sys.argv[1],'rb')); img,lim,lst,srt=sys.argv[2],float(sys.argv[3]),sys.argv[4],sys.argv[5]
k=sorted((x for x in u if x[0]=='8:2' and f[x]<lim),key=lambda x:f[x]); o=''; ids=[i for _,i in k]
for a in range(0,len(ids),400): o+=subprocess.run(['debugfs','-R','ncheck '+' '.join(map(str,ids[a:a+400])),img],capture_output=True,text=True).stdout
nm={int(a):b.replace('//','/') for a,b in re.findall(r'^(\d+)\t(.*)$',o,re.M)}
L=open(lst,'w'); S=open(srt,'w'); tot=0; n=0
for j,x in enumerate(k):
    path=nm.get(x[1])
    if not path or path=='/' : continue
    blk=sorted({pg//32 for pg in u[x]}); runs=[]          # whole 128 KB blocks, that is what gets unpacked anyway
    for b in blk:
        if runs and b<=runs[-1][1]+1: runs[-1][1]=b
        else: runs.append([b,b])
    S.write(f'sq/sys{path} {32000-j}\n'); n+=1
    for a,b in runs: L.write(f'{a*128} {(b-a+1)*128} {path}\n'); tot+=(b-a+1)*128
print(n,'files,',tot//1024,'MB')
