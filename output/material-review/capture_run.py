import json,subprocess
from pathlib import Path
root=Path(__file__).resolve().parent
runtime=root/'runtime'
project=runtime/'Assets/Game/Project.json'
data=json.loads(project.read_text())
prior=project.read_bytes()
try:
 for version,scene in [('before','arena-02'),('after','arena-02-polished')]:
  data['entry']=scene;project.write_text(json.dumps(data,indent=2)+'\n')
  for focus,args in [('start',[]),('centre',['centre'])]:
   with (root/f'engine-{version}-{focus}.log').open('w') as log:
    subprocess.run([str(root/'capture'),str(root/f'engine-{version}-{focus}.ppm'),*args],cwd=runtime,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=90)
finally:project.write_bytes(prior)
print('Engine captures complete')
