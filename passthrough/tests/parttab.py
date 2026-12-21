import re,sys
src=open(sys.argv[1]).read()
i=src.index('g_aPartitionTable[3][64][16] = {'); j=src.index('};',i)
body=re.sub(r'//[^\n]*','',src[i+len('g_aPartitionTable[3][64][16]'):j]); nums=[int(x) for x in re.findall(r'\b\d+\b',body)]
T=[[nums[(p*64+s)*16:(p*64+s)*16+16] for s in range(64)] for p in range(3)]
def flip(sh): return [sh[(3-(k//4))*4+(k%4)] for k in range(16)]
def canon(sh):
    m={};out=[]
    for v in sh:
        if v not in m:m[v]=len(m)
        out.append(m[v])
    return tuple(out)
for p,name,n in [(1,'2-subset',64),(2,'3-subset',64)]:
    canon_set={canon(T[p][s]):s for s in range(n)}
    ok=[s for s in range(n) if canon(flip(T[p][s])) in canon_set]
    ok32=[s for s in range(32) if canon(flip(T[p][s])) in {canon(T[p][t]):t for t in range(32)}]
    print(name,'flip-closed shapes',len(ok),'/',n, 'missing',[s for s in range(n) if s not in ok])
    if p==1: print(' BC6H (first 32):',len(ok32),'/32 missing',[s for s in range(32) if s not in ok32])
