import re,sys
src=open(sys.argv[1]).read()
def table(name,dims):
    i=src.index(name+dims+' = {'); j=src.index('};',i)
    body=re.sub(r'//[^\n]*','',src[i+len(name+dims):j]); return [int(x) for x in re.findall(r'\b\d+\b',body)]
P=table('g_aPartitionTable','[3][64][16]'); F=table('g_aFixUp','[3][64][3]')
def fmt(vals,per):
    rows=[', '.join(str(v) for v in vals[k:k+per]) for k in range(0,len(vals),per)]
    return ',\n'.join('        '+r for r in rows)
out=[]
out.append('    // BC7 partition tables (2 and 3 subsets), copied from DirectXTex BC6HBC7.cpp (MIT licence, (c) Microsoft Corp.),\n    // same values as the BC7 format specification. Index = shape * 16 + pixel.')
out.append('    private static readonly byte[] s_partition2 =\n    {\n'+fmt(P[64*16:128*16],16)+'\n    };')
out.append('    private static readonly byte[] s_partition3 =\n    {\n'+fmt(P[128*16:192*16],16)+'\n    };')
fx2=[F[(64+s)*3+1] for s in range(64)]
fx3=[v for s in range(64) for v in (F[(128+s)*3+1],F[(128+s)*3+2])]
out.append('    // Anchor pixel of subset 1 (2 subsets), index = shape.\n    private static readonly byte[] s_anchor2 =\n    {\n'+fmt(fx2,16)+'\n    };')
out.append('    // Anchor pixels of subsets 1 and 2 (3 subsets), index = shape * 2 + (subset - 1).\n    private static readonly byte[] s_anchor3 =\n    {\n'+fmt(fx3,16)+'\n    };')
open('tables.cs.part','w').write('\n\n'.join(out)+'\n')
