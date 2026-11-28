"""Four-mode exact restoration and removed proprietary-option checks."""
import os,subprocess,tempfile,pathlib,random
ROOT=pathlib.Path(__file__).resolve().parent
EXE=ROOT/('qswift.exe' if os.name=='nt' else 'qswift')
samples=[b'',b'x',b'hello world\n'*500,bytes(range(256))*30,random.Random(2026).randbytes(32768),b'{"id":"1234567890abcdef1234567890abcdef","event":"api"}\n'*100]
with tempfile.TemporaryDirectory() as directory:
 p=pathlib.Path(directory)
 for mode in ['qlz','flash','turbo','maximus']:
  for i,data in enumerate(samples):
   a,b,c=p/'input',p/'packed',p/'restored';a.write_bytes(data)
   subprocess.run([str(EXE),'-e',str(a),'-o',str(b),'--mode',mode],check=True,stdout=subprocess.DEVNULL)
   subprocess.run([str(EXE),'-d',str(b),'-o',str(c)],check=True,stdout=subprocess.DEVNULL)
   assert c.read_bytes()==data,(mode,i)
 for opt in ['--train','--profile','--name','--dict-kb']:
  r=subprocess.run([str(EXE),opt,'anything'],capture_output=True)
  assert r.returncode!=0,opt
 print('24 exact four-mode round-trips; 4 proprietary options rejected.')
