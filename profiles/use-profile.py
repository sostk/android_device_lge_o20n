#!/usr/bin/env python3
"""use-profile.py <recorded.prof> <apk> <out.prof or out.txt> [package path whose code is taken completely] [text list to add]: every method that ran while recording is marked hot, because the compiler only takes hot ones"""
import subprocess,sys,os,re,tempfile
P=''+os.environ.get("ANDROID_BUILD_TOP",".")+'/out/host/linux-x86/bin/profman'; rec,apk,out=sys.argv[1:4]; loc=os.path.basename(apk)
r=subprocess.run([P,'--dump-classes-and-methods','--profile-file='+rec,'--apk='+apk,'--dex-location='+loc],capture_output=True,text=True)
t=r.stdout.splitlines(); m=[]; c=[]
for l in t:
    k=re.match(r'^([HSP]*)(L\S+->\S+)$',l)
    if k: m.append('HSP'+k[2] if 'S' in k[1] else 'HP'+k[2])
    elif re.match(r'^L\S+;$',l): c.append(l)
if len(sys.argv)>5: m+=[l for l in open(sys.argv[5]).read().split('\n') if '->' in l and l not in set(m)]; c+=[l for l in open(sys.argv[5]).read().split('\n') if l.startswith('L') and '->' not in l and l not in set(c)]
if not m: sys.exit('nothing in '+rec+' for '+loc+': '+r.stderr[-300:])
if len(sys.argv)>4 and sys.argv[4]:
    D=''+os.environ.get("ANDROID_BUILD_TOP",".")+'/out/host/linux-x86/bin/dexdump'; D=D if os.path.exists(D) else ''+os.environ.get("ANDROID_BUILD_TOP",".")+'/prebuilts/sdk/tools/linux/bin/dexdump'
    k=re.findall(r"Class descriptor  : '(L"+sys.argv[4]+r"[^']*;)'",subprocess.run([D,apk],capture_output=True,text=True,errors='replace').stdout); m+=['HSP'+x+'->*' for x in k]; print(len(k),'classes taken completely')
if out.endswith('.txt'):
    open(out,'w').write('\n'.join(sorted(set(m))+sorted(set(c)))+'\n'); print(loc,len(set(m)),'lines',os.path.getsize(out)>>10,'KB'); sys.exit()
with tempfile.NamedTemporaryFile('w',suffix='.txt') as f:
    f.write('\n'.join(m+c)+'\n'); f.flush(); open(out,'wb').close()
    q=subprocess.run([P,'--create-profile-from='+f.name,'--apk='+apk,'--dex-location='+loc,'--reference-profile-file='+out,'--output-profile-type=app'],capture_output=True,text=True)
print(loc,len(m),'methods',len(c),'classes',os.path.getsize(out),'bytes',q.returncode,q.stderr[-200:])
