"""Conditional serialized cache trace, never wall-time or runtime-residency prediction."""
import argparse,json
from collections import OrderedDict
from pathlib import Path

def check(b,m):
    if not b:raise ValueError(m)
def trace(layers,budget,passes,policy):
    check(type(budget)==int and budget>=0 and type(passes)==int and passes>0,'budget/passes');check(policy in ('LRU','RETAIN_FIXED'),'policy')
    check(len({x['key'] for x in layers})==len(layers) and all(type(x['bytes'])==int and x['bytes']>0 for x in layers),'layer extent/identity')
    retained=set();used=0
    # Fixed admission ranks by bytes descending, only minimizes missing payload
    # bytes under these two known size classes heuristically, not runtime latency.
    if policy=='RETAIN_FIXED':
        for x in sorted(layers,key=lambda v:(-v['bytes'],v['key'])):
            if used+x['bytes']<=budget:retained.add(x['key']);used+=x['bytes']
    cache=OrderedDict();used=0;peak=0;rows=[]
    for p in range(passes):
        hit=miss=read=0
        for x in layers:
            k,n=x['key'],x['bytes']
            if k in cache:hit+=1;cache.move_to_end(k);continue
            miss+=1;read+=n
            if n>budget or (policy=='RETAIN_FIXED' and k not in retained):continue
            while used+n>budget:
                _,v=cache.popitem(last=False);used-=v
            cache[k]=n;used+=n;peak=max(peak,used);check(used<=budget,'capacity')
        rows.append(dict(pass_index=p,hits=hit,misses=miss,missing_serialized_bytes=read))
    return {'policy':policy,'budget_bytes':budget,'peak_serialized_bytes':peak,'passes':rows,'total_hits':sum(x['hits'] for x in rows),'total_misses':sum(x['misses'] for x in rows),'retained_count':len(retained)}
def main():
 p=argparse.ArgumentParser();p.add_argument('expected',type=Path);p.add_argument('replay',type=Path);p.add_argument('--out',type=Path,required=True);a=p.parse_args();e=json.loads(a.expected.read_text());r=json.loads(a.replay.read_text());rows=[]
 for l in e['layers']:
  check((l['m'],l['c']) in ((4096,640),(1024,1280)),'unobserved geometry');group='GH' if l['c']==640 else 'GL';rows.append({'key':l['prefix'],'bytes':r[group]['serialized_bytes'],'group':group})
 total=sum(x['bytes'] for x in rows);p=30;d={'layer_count':len(rows),'source':e['source'],'estimated_all_pairs_serialized_bytes':total,'qualification':'same-size assumption from two measured pairs; expected 70 layer order repeated 30 times for illustrative sequential 2 CFG branches × 15 steps; all other layer candidates unqualified; cache miss bytes are logical payload, not measured I/O or compilation latency; no runtime or SRAM residency claim','scenarios':[trace(rows,b,p,pol) for b in (256*1024**2,512*1024**2,total) for pol in ('LRU','RETAIN_FIXED')]};a.out.write_text(json.dumps(d,indent=2));print(total,[(x['budget_bytes'],x['policy'],x['total_hits'],x['total_misses']) for x in d['scenarios']])
if __name__=='__main__':main()
