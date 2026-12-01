"""Single-owner, in-process cache for already reference-bound GEGLU pairs.
No raw addresses are synthesized. Disk contents are not trusted as authorization.
Capacity is serialized payload bytes, not runtime or physical memory.
"""
from contextlib import contextmanager
from dataclasses import dataclass, asdict
import hashlib,json,os,shutil,tempfile,threading
from pathlib import Path

ROLES=('up.dla','down.dla','up-bias.f16le','down-bias.f16le')
def sha(b):return hashlib.sha256(b).hexdigest()
def canonical(x):return json.dumps(x,sort_keys=True,separators=(',',':'),ensure_ascii=True).encode()
def require(c,m):
    if not c:raise ValueError(m)
def issha(s):return isinstance(s,str) and len(s)==64 and all(c in '0123456789abcdef' for c in s)
@dataclass(frozen=True)
class Identity:
    adapter:str; firmware:str; compiler:str; checkpoint_header:str; layer:str; geometry:tuple; early:tuple; tensor_hashes:tuple; precision:str
    def __post_init__(self):
        require(all(issha(x) for x in (self.adapter,self.compiler,self.checkpoint_header,*self.tensor_hashes)) and len(self.tensor_hashes)==4,'identity digest')
        require(type(self.geometry)==tuple and len(self.geometry)==3 and all(type(x)==int and x>0 for x in self.geometry),'geometry')
        require(type(self.early)==tuple and len(self.early)==2 and all(x in ('ON','OFF') for x in self.early),'policy')
        require(all(isinstance(x,str) and x for x in (self.firmware,self.layer,self.precision)),'identity strings')
    @property
    def key(self):return sha(canonical(asdict(self)))

class PairCache:
    """Trusted local owner only; no cross-process concurrent use.
    A caller supplies an independent qualification callback on admission AND lease.
    Callback must return True only on strict reference equality for this identity.
    No implicit execution permission, no model or device mutation.
    """
    def __init__(self,root,budget):
        require(type(budget)==int and budget>0,'budget');self.root=Path(root);self.root.mkdir(parents=True,exist_ok=True)
        self.budget=budget;self.mu=threading.RLock();self.pins=set();self.order={};self.clock=0
    def _read(self,key,identity=None,verify=True):
        d=self.root/key;require(issha(key) and d.is_dir() and not d.is_symlink(),'entry');require({p.name for p in d.iterdir()}==set(ROLES)|{'manifest.json'},'entry scope')
        require(all(p.is_file() and not p.is_symlink() for p in d.iterdir()),'entry files')
        m=json.loads((d/'manifest.json').read_bytes());require(set(m)=={'identity','payload','bytes'} and sha(canonical(m['identity']))==key,'manifest identity')
        if identity is not None:require(canonical(m['identity'])==canonical(asdict(identity)),'identity mismatch')
        require(set(m['payload'])==set(ROLES),'payload scope');n=0;data={}
        for name in ROLES:
            r=m['payload'][name];p=d/name;require(set(r)=={'bytes','sha256'} and type(r['bytes'])==int and r['bytes']>0 and p.stat().st_size==r['bytes'] and issha(r['sha256']),'payload extent')
            n+=r['bytes'];require(n<=self.budget,'entry budget')
            if verify:
                b=p.read_bytes();require(len(b)==r['bytes'] and sha(b)==r['sha256'],'payload digest');data[name]=b
        require(m['bytes']==n,'total extent');return data,n
    def _inventory(self):
        found={}
        for p in self.root.iterdir():
            # Refuse unexpected entries rather than deleting unknown data.
            require(issha(p.name),'unexpected cache entry')
            _,n=self._read(p.name,verify=False);found[p.name]=n
        return found
    def _touch(self,k):self.clock+=1;self.order[k]=self.clock
    def put(self,identity,data,qualify):
        with self.mu:
            require(set(data)==set(ROLES) and all(type(v)==bytes and v for v in data.values()),'payload');n=sum(map(len,data.values()));require(n<=self.budget,'pair exceeds budget')
            require(qualify(identity,data) is True,'independent qualification rejected');key=identity.key;found=self._inventory()
            if key in found:
                old,_=self._read(key,identity);require(old==data,'existing identity payload conflict');self._touch(key);return key
            excess=sum(found.values())+n-self.budget;victims=[]
            for k in sorted(found,key=lambda k:(self.order.get(k,0),k)):
                if excess<=0:break
                if k not in self.pins:victims.append(k);excess-=found[k]
            require(excess<=0,'pinned capacity unavailable')
            tmp=Path(tempfile.mkdtemp(prefix='pair-',dir=self.root.parent))
            try:
                for name,b in data.items():
                    with (tmp/name).open('xb') as f:f.write(b);f.flush();os.fsync(f.fileno())
                m={'identity':asdict(identity),'payload':{k:{'bytes':len(b),'sha256':sha(b)} for k,b in data.items()},'bytes':n}
                with (tmp/'manifest.json').open('xb') as f:f.write(canonical(m));f.flush();os.fsync(f.fileno())
                # All evictions preplanned. No pinned entry may be deleted.
                for k in victims:shutil.rmtree(self.root/k);self.order.pop(k,None)
                os.replace(tmp,self.root/key);self._touch(key)
                return key
            finally:
                if tmp.exists():shutil.rmtree(tmp)
    @contextmanager
    def lease(self,identity,qualify):
        k=identity.key
        with self.mu:
            require(k not in self.pins,'duplicate lease');data,_=self._read(k,identity);require(qualify(identity,data) is True,'lease requalification rejected');self.pins.add(k);self._touch(k)
        try:yield data
        finally:
            with self.mu:self.pins.remove(k)
    def inventory(self):
        with self.mu:return self._inventory()
