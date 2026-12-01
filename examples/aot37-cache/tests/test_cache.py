import sys,tempfile,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from validated_cache import Identity,PairCache,ROLES,sha
from layer_trace import trace

def ident(s):return Identity('a'*64,'firmware','b'*64,'c'*64,s,(32,64,256),('ON','OFF'),('d'*64,)*4,'fp16')
def payload(s):return {k:s.encode() for k in ROLES}
class CacheTest(unittest.TestCase):
 def setUp(self):self.t=tempfile.TemporaryDirectory();self.cache=PairCache(Path(self.t.name)/'cache',8);self.a=ident('A');self.b=ident('B');self.c=ident('C');self.q=lambda i,d:d==payload(i.layer)
 def tearDown(self):self.t.cleanup()
 def test_key(self):self.assertNotEqual(self.a.key,self.b.key);self.assertEqual(self.a.key,ident('A').key)
 def test_invalid_identity(self):
  with self.assertRaises(ValueError):Identity('x','f','b'*64,'c'*64,'L',(1,2,3),('ON','OFF'),('d'*64,)*4,'p')
 def test_admit_lease(self):
  self.cache.put(self.a,payload('A'),self.q)
  with self.cache.lease(self.a,self.q) as d:self.assertEqual(d,payload('A'))
 def test_reject(self):
  with self.assertRaises(ValueError):self.cache.put(self.a,payload('B'),self.q)
  self.assertFalse(self.cache.inventory())
 def test_pinned(self):
  self.cache.put(self.a,payload('A'),self.q);self.cache.put(self.b,payload('B'),self.q)
  with self.cache.lease(self.a,self.q):
   with self.cache.lease(self.b,self.q):
    with self.assertRaisesRegex(ValueError,'pinned'):self.cache.put(self.c,payload('C'),self.q)
   self.cache.put(self.c,payload('C'),self.q);self.assertEqual(set(self.cache.inventory()),{self.a.key,self.c.key})
 def test_exception_release(self):
  self.cache.put(self.a,payload('A'),self.q)
  with self.assertRaises(RuntimeError):
   with self.cache.lease(self.a,self.q):raise RuntimeError('test')
  self.assertFalse(self.cache.pins)
 def test_digest(self):
  self.cache.put(self.a,payload('A'),self.q);(self.cache.root/self.a.key/'up.dla').write_bytes(b'B')
  with self.assertRaisesRegex(ValueError,'digest'):
   with self.cache.lease(self.a,self.q):pass
 def test_restart_and_policy(self):
  self.cache.put(self.a,payload('A'),self.q);c=PairCache(self.cache.root,8)
  with self.assertRaisesRegex(ValueError,'requalification'):
   with c.lease(self.a,lambda i,d:False):pass
  with c.lease(self.a,self.q):pass
 def test_oversize(self):
  with self.assertRaisesRegex(ValueError,'exceeds'):self.cache.put(self.a,payload('ABC'),lambda i,d:True)
 def test_unexpected(self):
  (self.cache.root/'unknown').write_text('data')
  with self.assertRaisesRegex(ValueError,'unexpected'):self.cache.put(self.a,payload('A'),self.q)
  self.assertTrue((self.cache.root/'unknown').exists())
 def test_conflict(self):
  self.cache.put(self.a,payload('A'),self.q)
  with self.assertRaisesRegex(ValueError,'conflict'):self.cache.put(self.a,payload('B'),lambda i,d:True)
 def test_trace(self):
  l=[{'key':str(i),'bytes':4} for i in range(5)]
  self.assertEqual(trace(l,8,3,'LRU')['total_hits'],0);self.assertEqual(trace(l,8,3,'RETAIN_FIXED')['total_hits'],4);self.assertEqual(trace(l,20,3,'LRU')['total_hits'],10)
 def test_trace_invalid(self):
  with self.assertRaises(ValueError):trace([{'key':'x','bytes':0}],8,1,'LRU')
if __name__=='__main__':unittest.main()
