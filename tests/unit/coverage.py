# Which lines and functions of src/ ran, file by file, from the folders of gcov's files given (merged).
#   coverage.py <folder>...
import sys,os,json,gzip,subprocess,collections,glob,tempfile
lines=collections.defaultdict(dict); funcs=collections.defaultdict(dict)
for d in map(os.path.abspath, sys.argv[1:]):
    for f in glob.glob(d+'/*.gcda'):
        t=tempfile.mkdtemp()
        subprocess.run(['gcov','--json-format','-o',d,f],cwd=t,capture_output=True)
        for j in glob.glob(t+'/*.json.gz'):
            for x in json.load(gzip.open(j))['files']:
                n=x['file']
                if '/src/' not in '/'+n or n.startswith('/usr'): continue
                n=os.path.basename(n)
                if not n.endswith('.c') or n.startswith('test_') or n=='platform_linux.c': continue
                for l in x['lines']: lines[n][l['line_number']]=lines[n].get(l['line_number'],0)+l['count']
                for g in x['functions']: funcs[n][g['name']]=funcs[n].get(g['name'],0)+g['execution_count']
tl=tc=fl=fc=0
for n in sorted(lines,key=lambda n:sum(1 for v in lines[n].values() if v)/len(lines[n])):
    L=lines[n];c=sum(1 for v in L.values() if v);F=funcs[n];g=sum(1 for v in F.values() if v)
    tl+=len(L);tc+=c;fl+=len(F);fc+=g
    print(f"{n:16} lines {c:4}/{len(L):4} {100*c/len(L):5.1f}%  funcs {g:3}/{len(F):3}  never run: {' '.join(k for k,v in F.items() if not v)}")
print(f"total lines {tc}/{tl} {100*tc/tl:.1f}%  functions {fc}/{fl} {100*fc/fl:.1f}%")
if 'MISS' in os.environ: json.dump({n:sorted(k for k,v in lines[n].items() if not v) for n in lines},open(os.environ['MISS'],'w'))
